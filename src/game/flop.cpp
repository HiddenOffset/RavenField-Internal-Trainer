#include "pch.h"
#include "flop.h"
#include "game.h"
#include "gamestate.h"
#include "mono.h"
#include "mem.h"
#include "log.h"
#include <atomic>
#include <random>

namespace
{
    struct Vector3 { float x, y, z; };

    constexpr int kMaxActors = 1024;   // only rejects a garbage list size

    // The push KnockOver gets: mostly up, a little sideways in a random direction, so they go flying
    // in different directions instead of all falling the same way.
    constexpr float kUpForce = 4.0f;
    constexpr float kSideForce = 2.0f;

    std::atomic<int>  g_flopped{ 0 };
    std::atomic<int>  g_unseated{ 0 };
    std::atomic<int>  g_failed{ 0 };
    std::atomic<bool> g_done{ false };

    std::mt19937 g_rng{ std::random_device{}() };   // main thread only

    template <typename T>
    T Read(uintptr_t address, T fallback = T{})
    {
        T value = fallback;
        mem::SafeRead(address, value);
        return value;
    }

    bool Seated(const game::FlopInfo& info, uintptr_t actor)
    {
        return info.actorSeat && Read<uintptr_t>(actor + info.actorSeat) != 0;
    }

    // Out of the vehicle seat. True if the actor is on foot afterwards.
    bool LeaveSeat(const game::FlopInfo& info, uintptr_t actor)
    {
        void* self = reinterpret_cast<void*>(actor);
        if (info.leaveSeat)
        {
            // LeaveSeat(bool forcedByFallingOver): true, which is exactly what this is. The argument
            // sits in a zeroed 8-byte slot so a wider parameter than expected still reads sane bytes.
            alignas(8) uint8_t forced[8]{ 1 };
            void* params[] = { forced };
            mono::Invoke(info.leaveSeat, self, params);
        }
        if (Seated(info, actor) && info.exitVehicle)
            mono::Invoke(info.exitVehicle, self, nullptr);
        return !Seated(info, actor);
    }

    bool KnockOver(const game::FlopInfo& info, uintptr_t actor)
    {
        void* self = reinterpret_cast<void*>(actor);
        if (info.knockOver)
        {
            std::uniform_real_distribution<float> side(-kSideForce, kSideForce);
            Vector3 force{ side(g_rng), kUpForce, side(g_rng) };
            void* params[] = { &force };
            if (mono::Invoke(info.knockOver, self, params))
                return true;
        }
        return info.fallOver && mono::Invoke(info.fallOver, self, nullptr);
    }

    void FlopAll(uintptr_t player)
    {
        const game::Offsets& f = game::Fields();
        const game::FlopInfo& info = game::Flop();
        const uintptr_t manager = game::ActorManagerInstance();
        if (!f.ok || !info.found || !player || !manager)
            return;

        const uintptr_t list = Read<uintptr_t>(manager + f.actorManagerActors);
        const uintptr_t items = list ? Read<uintptr_t>(list + game::kListItems) : 0;
        const int size = list ? Read<int>(list + game::kListSize) : 0;
        const uint64_t capacity = items ? Read<uint64_t>(items + game::kArrayLength) : 0;
        const int playerTeam = Read<int>(player + f.actorTeam);

        // Collect first: leaving a seat or falling over can change the game's actor list mid-loop.
        std::vector<uintptr_t> enemies;
        for (int i = 0; i < size && i < kMaxActors && static_cast<uint64_t>(i) < capacity; ++i)
        {
            const uintptr_t actor = Read<uintptr_t>(items + game::kArrayData + i * sizeof(uintptr_t));
            if (!actor || actor == player)
                continue;
            if (Read<int>(actor + f.actorTeam) == playerTeam || Read<bool>(actor + f.actorDead))
                continue;
            enemies.push_back(actor);
        }

        int flopped = 0, unseated = 0, failed = 0;
        for (uintptr_t actor : enemies)
        {
            if (Seated(info, actor))
            {
                if (!LeaveSeat(info, actor))
                {
                    ++failed;   // still in the seat: knocking over a seated actor isn't something the game does
                    continue;
                }
                ++unseated;
            }
            else
            {
                // Already ragdolled: leave them be rather than restarting their fall.
                const uintptr_t raggy = Read<uintptr_t>(actor + f.actorRagdoll);
                if (raggy && Read<int>(raggy + f.raggyState) != 0)
                    continue;
            }

            if (KnockOver(info, actor))
                ++flopped;
            else
                ++failed;
        }

        g_flopped = flopped;
        g_unseated = unseated;
        g_failed = failed;
        g_done = true;
        logger::Info("flop: %d enemies knocked over (%d pulled out of vehicles), %d failed", flopped, unseated, failed);
    }
}

namespace flop
{
    void Tick(uintptr_t player)
    {
        if (gameState.flopRequested.exchange(false))
            FlopAll(player);
    }

    Result LastResult()
    {
        Result r;
        r.flopped = g_flopped;
        r.unseated = g_unseated;
        r.failed = g_failed;
        r.done = g_done;
        return r;
    }
}
