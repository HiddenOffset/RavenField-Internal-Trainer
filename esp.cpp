#include "pch.h"
#include "esp.h"
#include "game.h"
#include "gamestate.h"
#include "mono.h"
#include "mem.h"
#include "log.h"
#include "imgui.h"
#include <algorithm>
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

    // Aim assist (values from the external trainer). The FOV radius is the menu's slider (gameState.aimFov).
    constexpr float kAimSmoothing = 1.0f;     // 1 = move the whole difference each step
    constexpr float kAimDeadzone = 1.0f;      // pixels; stops jitter on target
    constexpr int   kAimKey = VK_LMENU;       // hold Left Alt

    struct Vector3 { float x, y, z; };

    struct Dot
    {
        float x, y;      // Unity screen space: pixels, y up from the bottom
        bool  visible;   // per the game's line-of-sight table (only computed with Visible targets only)
        uintptr_t actor = 0;
        uintptr_t head = 0;
        Vector3 world{};
    };

    // Size of the image the game renders (Unity's Screen.width/height). WorldToScreenPoint answers in
    // these pixels. Windowed it equals the window; in fullscreen at a non-native resolution Unity
    // renders at this size and stretches it to the monitor, while our overlay draws at the monitor's
    // real resolution, so dots have to be mapped from one to the other.
    struct ScreenSize { float width = 0.0f, height = 0.0f; };

    std::mutex g_mutex;
    std::vector<Dot> g_dots;      // last snapshot, used by the render thread
    ULONGLONG g_collectedAt = 0;  // when it was taken; old snapshots (tick paused) aren't used
    ScreenSize g_screen;          // last known game render size (0 = unknown)

    struct Snapshot
    {
        std::vector<Dot> dots;
        ScreenSize screen;
    };

    // Unity screen space -> overlay pixels. Unity fits the render into the window keeping its aspect
    // ratio, centered (black bars if the aspect differs), so the same scale and offset apply here.
    struct ScreenMap
    {
        float scale = 1.0f, offsetX = 0.0f, offsetY = 0.0f, gameWidth = 0.0f, gameHeight = 0.0f;

        ScreenMap(const ScreenSize& game, const ImVec2& display)
        {
            const bool known = game.width > 0.0f && game.height > 0.0f;
            gameWidth = known ? game.width : display.x;
            gameHeight = known ? game.height : display.y;
            if (gameWidth <= 0.0f || gameHeight <= 0.0f)
                return;

            scale = (std::min)(display.x / gameWidth, display.y / gameHeight);
            offsetX = (display.x - gameWidth * scale) * 0.5f;
            offsetY = (display.y - gameHeight * scale) * 0.5f;
        }

        // Unity's y runs up from the bottom; the overlay's runs down from the top.
        ImVec2 ToOverlay(const Dot& dot) const
        {
            return ImVec2(offsetX + dot.x * scale, offsetY + (gameHeight - dot.y) * scale);
        }
    };

    // The main thread's own copy of the last Collect, for silent aim (no lock needed).
    std::vector<Dot> g_mainDots;
    ScreenSize g_mainScreen;
    ULONGLONG g_mainCollectedAt = 0;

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

    // A copy of the snapshot (no dots if it's stale).
    Snapshot Fresh()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        Snapshot snapshot;
        snapshot.screen = g_screen;
        if (GetTickCount64() - g_collectedAt <= kMaxSnapshotAgeMs)
            snapshot.dots = g_dots;
        return snapshot;
    }

    int StaticInt(void* method)
    {
        void* result = nullptr;
        int value = 0;
        if (!method || !mono::Invoke(method, nullptr, nullptr, &result) || !mono::ReadResult(result, value))
            return 0;
        return value;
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

        // The game's render size, every tick: it changes when you switch resolution or fullscreen.
        ScreenSize screen;
        screen.width = static_cast<float>(StaticInt(unity.screenGetWidth));
        screen.height = static_cast<float>(StaticInt(unity.screenGetHeight));

        // Dots are needed for the ESP, aim assist and silent aim.
        const bool wanted = gameState.esp || gameState.aimAssist || gameState.silentAim;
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
                dots.push_back({ screen.x, screen.y, visible, actor, head, world });
            }
        }
        PruneGrace(now);

        g_mainDots = dots;
        g_mainCollectedAt = now;
        if (screen.width > 0.0f && screen.height > 0.0f)
            g_mainScreen = screen;

        std::lock_guard<std::mutex> lock(g_mutex);
        g_dots.swap(dots);
        g_collectedAt = now;
        if (screen.width > 0.0f && screen.height > 0.0f)
            g_screen = screen;
    }

    bool PickTarget(Target& out)
    {
        if (GetTickCount64() - g_mainCollectedAt > kMaxSnapshotAgeMs || g_mainScreen.width <= 0.0f)
            return false;

        const float centerX = g_mainScreen.width * 0.5f;
        const float centerY = g_mainScreen.height * 0.5f;
        const bool visibleOnly = gameState.visibleOnly;
        const float fov = gameState.aimFov;

        const Dot* best = nullptr;
        float bestDistance = fov * fov;
        for (const Dot& dot : g_mainDots)
        {
            if (visibleOnly && !dot.visible)
                continue;
            const float dx = dot.x - centerX;
            const float dy = dot.y - centerY;
            const float distance = dx * dx + dy * dy;
            if (distance <= bestDistance)
            {
                bestDistance = distance;
                best = &dot;
            }
        }
        if (!best)
            return false;

        out.actor = best->actor;
        out.head = best->head;
        out.x = best->world.x;
        out.y = best->world.y;
        out.z = best->world.z;
        return true;
    }

    float UiScale()
    {
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        ScreenSize screen;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            screen = g_screen;
        }
        if (screen.width <= 0.0f || screen.height <= 0.0f || display.x <= 0.0f || display.y <= 0.0f)
            return 1.0f;
        const float scale = (std::min)(display.x / screen.width, display.y / screen.height);
        return (std::max)(1.0f, (std::min)(scale, 4.0f));
    }

    void Draw()
    {
        const bool showFov = gameState.showFov;
        if (!gameState.esp && !showFov)
            return;

        const bool colorByVisibility = gameState.visibleOnly;
        ImDrawList* draw = ImGui::GetBackgroundDrawList();

        const Snapshot snapshot = Fresh();
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const ScreenMap map(snapshot.screen, display);
        const float radius = 4.0f * map.scale;   // same apparent size as windowed

        // The aim FOV around the crosshair (the game's screen center), in game pixels mapped to the
        // overlay like the dots, so it shows exactly which heads aim assist can pick.
        if (showFov)
        {
            const ImVec2 center = map.ToOverlay({ map.gameWidth * 0.5f, map.gameHeight * 0.5f, false });
            const float fov = gameState.aimFov * map.scale;
            draw->AddCircle(center, fov, IM_COL32(0, 0, 0, 140), 0, 3.0f * map.scale);
            draw->AddCircle(center, fov, IM_COL32(255, 255, 255, 200), 0, 1.5f * map.scale);
        }

        if (!gameState.esp)
            return;

        // Log the mapping whenever either size changes (e.g. switching windowed <-> fullscreen).
        static float loggedGameW = -1, loggedGameH = -1, loggedDisplayW = -1, loggedDisplayH = -1;
        if (snapshot.screen.width != loggedGameW || snapshot.screen.height != loggedGameH
            || display.x != loggedDisplayW || display.y != loggedDisplayH)
        {
            loggedGameW = snapshot.screen.width;
            loggedGameH = snapshot.screen.height;
            loggedDisplayW = display.x;
            loggedDisplayH = display.y;
            logger::Info("ESP mapping: game renders %.0fx%.0f, overlay %.0fx%.0f -> scale %.3f, offset %.1f,%.1f",
                         loggedGameW, loggedGameH, loggedDisplayW, loggedDisplayH, map.scale, map.offsetX, map.offsetY);
        }

        for (const Dot& dot : snapshot.dots)
        {
            const ImVec2 center = map.ToOverlay(dot);
            const ImU32 color = (colorByVisibility && dot.visible) ? IM_COL32(40, 230, 70, 230)
                                                                   : IM_COL32(255, 40, 40, 230);
            draw->AddCircleFilled(center, radius, color);
            draw->AddCircle(center, radius, IM_COL32(0, 0, 0, 200), 0, 1.5f * map.scale);
        }
    }

    void Aim()
    {
        if (!gameState.aimAssist || gameState.menuOpen || !(GetAsyncKeyState(kAimKey) & 0x8000) || !GameIsForeground())
            return;

        // Aim works in the game's own render pixels (not the overlay's), so the FOV radius and the
        // mouse movement behave the same windowed and in scaled fullscreen.
        const Snapshot snapshot = Fresh();
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const bool known = snapshot.screen.width > 0.0f && snapshot.screen.height > 0.0f;
        const float width = known ? snapshot.screen.width : display.x;
        const float height = known ? snapshot.screen.height : display.y;
        const float centerX = width * 0.5f;
        const float centerY = height * 0.5f;
        const bool visibleOnly = gameState.visibleOnly;

        // Nearest head to the crosshair inside the aim radius (skipping hidden ones if asked).
        bool found = false;
        const float fov = gameState.aimFov;
        float bestDx = 0.0f, bestDy = 0.0f, bestDistance = fov * fov;
        for (const Dot& dot : snapshot.dots)
        {
            if (visibleOnly && !dot.visible)
                continue;
            const float dx = dot.x - centerX;
            const float dy = (height - dot.y) - centerY;   // to top-down screen space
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
