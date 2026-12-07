#include "pch.h"
#include "esp.h"
#include "game.h"
#include "gamestate.h"
#include "mono.h"
#include "mem.h"
#include "imgui.h"
#include <cmath>
#include <mutex>
#include <unordered_map>

namespace
{
    // Index 3 of both animatedBones and ragdollBones is the head (validated in the external trainer).
    constexpr uint64_t kHeadBone = 3;
    constexpr int kMaxActors = 512;

    constexpr ULONGLONG kMaxSnapshotAgeMs = 200;

    // Visible targets only (values from the external trainer).
    constexpr ULONGLONG kVisibilityGraceMs = 150;    // edge-of-cover flicker still counts as visible
    constexpr ULONGLONG kGraceForgetMs = 2000;       // drop grace entries for actors not seen this long
    constexpr uint32_t  kMaxTableDimension = 1024;   // live table is 64x64; this only rejects garbage

    // Aim assist (values from the external trainer).
    constexpr float kAimFovRadius = 150.0f;   // pixels from the crosshair
    constexpr float kAimSmoothing = 1.0f;     // 1 = move the whole difference each step
    constexpr float kAimDeadzone = 1.0f;      // pixels; stops jitter on target
    constexpr int   kAimKey = VK_LMENU;       // hold Left Alt

    struct Vector3 { float x, y, z; };

    struct Dot
    {
        float x, y;      // Unity screen space: pixels, y up from the bottom
        bool  visible;   // per the game's line-of-sight table (only computed with Visible targets only)
    };

    std::mutex g_mutex;
    std::vector<Dot> g_dots;      // last snapshot, used by the render thread
    ULONGLONG g_collectedAt = 0;  // when it was taken; old snapshots (tick paused) aren't used

    struct Grace { ULONGLONG lastVisible = 0; ULONGLONG lastSeen = 0; };
    std::unordered_map<uintptr_t, Grace> g_grace;   // main thread only

    template <typename T>
    T Read(uintptr_t address)
    {
        T value{};
        mem::SafeRead(address, value);
        return value;
    }

    // The bone set the game is rendering: the ragdoll's while knocked down / getting up.
    uintptr_t HeadTransform(const game::Offsets& f, uintptr_t actor)
    {
        const uintptr_t raggy = Read<uintptr_t>(actor + f.actorRagdoll);
        const bool ragdolled = raggy && Read<int>(raggy + f.raggyState) != 0;

        const uintptr_t bones = Read<uintptr_t>(actor + (ragdolled ? f.actorRagdollBones : f.actorAnimatedBones));
        if (!bones || Read<uint64_t>(bones + game::kArrayLength) <= kHeadBone)
            return 0;
        return Read<uintptr_t>(bones + game::kArrayData + kHeadBone * sizeof(uintptr_t));
    }

    bool WorldPosition(uintptr_t transform, Vector3& out)
    {
        void* result = nullptr;
        return mono::Invoke(game::Unity().transformGetPosition, reinterpret_cast<void*>(transform), nullptr, &result)
            && mono::ReadResult(result, out);
    }

    bool ScreenPoint(void* camera, Vector3 world, Vector3& out)
    {
        void* params[] = { &world };
        void* result = nullptr;
        return mono::Invoke(game::Unity().cameraWorldToScreen, camera, params, &result)
            && mono::ReadResult(result, out);
    }

    // ActorManager.actorsCanSeeEachOther: the game's own AI line-of-sight table. Rows are team 0
    // actors and columns team 1, both by teamActorIndex; refreshed continuously by the game.
    struct VisibilityTable
    {
        uintptr_t data = 0;
        uint32_t  rows = 0, columns = 0;
        int       localTeam = -1;
        uint32_t  localIndex = 0;

        bool Read(const game::Offsets& f, uintptr_t manager, uintptr_t player)
        {
            const uintptr_t matrix = ::Read<uintptr_t>(manager + f.actorManagerCanSee);
            const uintptr_t bounds = matrix ? ::Read<uintptr_t>(matrix + game::k2dArrayBounds) : 0;
            if (!bounds)
                return false;

            rows = ::Read<uint32_t>(bounds + 0x0);
            columns = ::Read<uint32_t>(bounds + 0x8);
            localTeam = ::Read<int>(player + f.actorTeam);
            const int index = ::Read<int>(player + f.actorTeamActorIndex);
            if (rows > kMaxTableDimension || columns > kMaxTableDimension || (localTeam != 0 && localTeam != 1) || index < 0)
                return false;

            localIndex = static_cast<uint32_t>(index);
            if (localIndex >= (localTeam == 0 ? rows : columns))
                return false;

            data = matrix + game::k2dArrayData;
            return true;
        }

        // False when blocked or unreadable.
        bool CanSee(const game::Offsets& f, uintptr_t enemy, int enemyTeam) const
        {
            if (!data || enemyTeam != (localTeam == 0 ? 1 : 0))
                return false;
            const int enemyIndex = ::Read<int>(enemy + f.actorTeamActorIndex);
            if (enemyIndex < 0)
                return false;

            const uint32_t row = localTeam == 0 ? localIndex : static_cast<uint32_t>(enemyIndex);
            const uint32_t column = localTeam == 0 ? static_cast<uint32_t>(enemyIndex) : localIndex;
            if (row >= rows || column >= columns)
                return false;

            return ::Read<uint8_t>(data + static_cast<uintptr_t>(row) * columns + column) == 1;
        }
    };

    // Visible now, or within the grace period (edge-of-cover flicker).
    bool IsVisible(const VisibilityTable& table, const game::Offsets& f, uintptr_t enemy, int team, ULONGLONG now)
    {
        Grace& grace = g_grace[enemy];
        grace.lastSeen = now;
        if (table.CanSee(f, enemy, team))
        {
            grace.lastVisible = now;
            return true;
        }
        return grace.lastVisible != 0 && now - grace.lastVisible <= kVisibilityGraceMs;
    }

    void PruneGrace(ULONGLONG now)
    {
        for (auto it = g_grace.begin(); it != g_grace.end();)
            it = (now - it->second.lastSeen > kGraceForgetMs) ? g_grace.erase(it) : std::next(it);
    }

    // A copy of the snapshot, or empty if it's stale.
    std::vector<Dot> FreshDots()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (GetTickCount64() - g_collectedAt > kMaxSnapshotAgeMs)
            return {};
        return g_dots;
    }

    bool GameIsForeground()
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        return pid == GetCurrentProcessId();
    }
}

namespace esp
{
    void Collect(uintptr_t player)
    {
        std::vector<Dot> dots;

        const game::Offsets& f = game::Fields();
        const game::UnityMethods& unity = game::Unity();
        const uintptr_t manager = game::ActorManagerInstance();
        const ULONGLONG now = GetTickCount64();

        // Dots are needed for the ESP and for aim assist.
        const bool wanted = gameState.esp || gameState.aimAssist;
        if (wanted && f.ok && player && manager && unity.cameraWorldToScreen)
        {
            void* camera = nullptr;
            mono::Invoke(unity.cameraGetMain, nullptr, nullptr, &camera);

            const bool checkVisibility = gameState.visibleOnly;
            VisibilityTable table;
            if (checkVisibility)
                table.Read(f, manager, player);   // unreadable = everyone counts as blocked

            const uintptr_t list = Read<uintptr_t>(manager + f.actorManagerActors);
            const uintptr_t items = list ? Read<uintptr_t>(list + game::kListItems) : 0;
            const int size = list ? Read<int>(list + game::kListSize) : 0;
            const uint64_t capacity = items ? Read<uint64_t>(items + game::kArrayLength) : 0;
            const int playerTeam = Read<int>(player + f.actorTeam);

            for (int i = 0; camera && i < size && i < kMaxActors && static_cast<uint64_t>(i) < capacity; ++i)
            {
                const uintptr_t actor = Read<uintptr_t>(items + game::kArrayData + i * sizeof(uintptr_t));
                if (!actor || actor == player)
                    continue;
                const int team = Read<int>(actor + f.actorTeam);
                if (team == playerTeam || Read<bool>(actor + f.actorDead))
                    continue;

                const uintptr_t head = HeadTransform(f, actor);
                Vector3 world{}, screen{};
                if (!head || !WorldPosition(head, world) || !ScreenPoint(camera, world, screen))
                    continue;
                if (screen.z <= 0.0f)
                    continue;   // behind the camera

                const bool visible = checkVisibility && IsVisible(table, f, actor, team, now);
                dots.push_back({ screen.x, screen.y, visible });
            }
        }
        PruneGrace(now);

        std::lock_guard<std::mutex> lock(g_mutex);
        g_dots.swap(dots);
        g_collectedAt = now;
    }

    void Draw()
    {
        if (!gameState.esp)
            return;

        const bool colorByVisibility = gameState.visibleOnly;
        ImDrawList* draw = ImGui::GetBackgroundDrawList();
        const float height = ImGui::GetIO().DisplaySize.y;

        for (const Dot& dot : FreshDots())
        {
            const ImVec2 center(dot.x, height - dot.y);   // Unity's y runs up from the bottom
            const ImU32 color = (colorByVisibility && dot.visible) ? IM_COL32(40, 230, 70, 230)
                                                                   : IM_COL32(255, 40, 40, 230);
            draw->AddCircleFilled(center, 4.0f, color);
            draw->AddCircle(center, 4.0f, IM_COL32(0, 0, 0, 200), 0, 1.5f);
        }
    }

    void Aim()
    {
        if (!gameState.aimAssist || gameState.menuOpen || !(GetAsyncKeyState(kAimKey) & 0x8000) || !GameIsForeground())
            return;

        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const float centerX = display.x * 0.5f;
        const float centerY = display.y * 0.5f;
        const bool visibleOnly = gameState.visibleOnly;

        // Nearest head to the crosshair inside the aim radius (skipping hidden ones if asked).
        bool found = false;
        float bestDx = 0.0f, bestDy = 0.0f, bestDistance = kAimFovRadius * kAimFovRadius;
        for (const Dot& dot : FreshDots())
        {
            if (visibleOnly && !dot.visible)
                continue;
            const float dx = dot.x - centerX;
            const float dy = (display.y - dot.y) - centerY;   // to top-down screen space
            const float distance = dx * dx + dy * dy;
            if (distance <= bestDistance)
            {
                bestDistance = distance;
                bestDx = dx;
                bestDy = dy;
                found = true;
            }
        }

        if (!found || (std::fabs(bestDx) <= kAimDeadzone && std::fabs(bestDy) <= kAimDeadzone))
            return;

        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dx = static_cast<LONG>(std::lround(bestDx / kAimSmoothing));
        input.mi.dy = static_cast<LONG>(std::lround(bestDy / kAimSmoothing));
        input.mi.dwFlags = MOUSEEVENTF_MOVE;
        if (input.mi.dx != 0 || input.mi.dy != 0)
            SendInput(1, &input, sizeof(INPUT));
    }
}
