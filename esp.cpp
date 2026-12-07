#include "pch.h"
#include "esp.h"
#include "game.h"
#include "gamestate.h"
#include "mono.h"
#include "mem.h"
#include "imgui.h"
#include <mutex>

namespace
{
    // Index 3 of both animatedBones and ragdollBones is the head (validated in the external trainer).
    constexpr uint64_t kHeadBone = 3;
    constexpr int kMaxActors = 512;

    struct Vector3 { float x, y, z; };

    struct Dot { float x, y; };   // Unity screen space: pixels, y up from the bottom

    std::mutex g_mutex;
    std::vector<Dot> g_dots;      // last snapshot, drawn by the render thread
    ULONGLONG g_collectedAt = 0;  // when it was taken; old snapshots (tick paused) aren't drawn

    constexpr ULONGLONG kMaxSnapshotAgeMs = 200;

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
}

namespace esp
{
    void Collect(uintptr_t player)
    {
        std::vector<Dot> dots;

        const game::Offsets& f = game::Fields();
        const game::UnityMethods& unity = game::Unity();
        const uintptr_t manager = game::ActorManagerInstance();

        if (gameState.esp && f.ok && player && manager && unity.cameraWorldToScreen)
        {
            void* camera = nullptr;
            mono::Invoke(unity.cameraGetMain, nullptr, nullptr, &camera);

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
                if (Read<int>(actor + f.actorTeam) == playerTeam || Read<bool>(actor + f.actorDead))
                    continue;

                const uintptr_t head = HeadTransform(f, actor);
                Vector3 world{}, screen{};
                if (!head || !WorldPosition(head, world) || !ScreenPoint(camera, world, screen))
                    continue;
                if (screen.z <= 0.0f)
                    continue;   // behind the camera

                dots.push_back({ screen.x, screen.y });
            }
        }

        std::lock_guard<std::mutex> lock(g_mutex);
        g_dots.swap(dots);
        g_collectedAt = GetTickCount64();
    }

    void Draw()
    {
        if (!gameState.esp)
            return;

        std::vector<Dot> dots;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (GetTickCount64() - g_collectedAt > kMaxSnapshotAgeMs)
                return;
            dots = g_dots;
        }

        ImDrawList* draw = ImGui::GetBackgroundDrawList();
        const float height = ImGui::GetIO().DisplaySize.y;
        for (const Dot& dot : dots)
        {
            const ImVec2 center(dot.x, height - dot.y);   // Unity's y runs up from the bottom
            draw->AddCircleFilled(center, 4.0f, IM_COL32(255, 40, 40, 230));
            draw->AddCircle(center, 4.0f, IM_COL32(0, 0, 0, 200), 0, 1.5f);
        }
    }
}
