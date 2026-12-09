#include "pch.h"
#include "silentaim.h"
#include "game.h"
#include "gamestate.h"
#include "esp.h"
#include "tracers.h"
#include "hooks.h"
#include "mono.h"
#include "mem.h"
#include "log.h"
#include <atomic>
#include <cmath>

namespace
{
    struct Vector3 { float x, y, z; };

    Vector3 operator+(Vector3 a, Vector3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
    Vector3 operator-(Vector3 a, Vector3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
    Vector3 operator*(Vector3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
    float Length(Vector3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

    // Native signature, confirmed by the probe build: Mono on x64 Windows passes each Vector3 as a
    // pointer to a copy. rcx = this, rdx = &direction, r8 = &muzzlePosition, r9 = hasUser.
    using SpawnProjectile_t = void* (*)(void* self, void* direction, void* muzzle, uint64_t hasUser);
    SpawnProjectile_t g_original = nullptr;

    std::atomic<bool> g_installed{ false };
    std::atomic<bool> g_faulted{ false };

    constexpr int   kLeadIterations = 3;      // flight time <-> aim point converge in a few steps
    constexpr float kMinProjectileSpeed = 1.0f;

    bool g_loggedFirst = false;               // main thread only

    // The weapon's spread values, zeroed around one redirected bullet and put back right after.
    struct SpreadSave
    {
        bool      active = false;
        uintptr_t config = 0;
        uintptr_t weapon = 0;
        float     baseSpread = 0.0f;
        float     followupSpread = 0.0f;
    };

    bool ReadVector(void* method, void* object, Vector3& out)
    {
        void* result = nullptr;
        return method && mono::Invoke(method, object, nullptr, &result) && mono::ReadResult(result, out);
    }

    // Decides whether this bullet is the player's and has a target; if so writes the new direction.
    // Runs on the main thread, inside the game's own SpawnProjectile call.
    bool Redirect(void* self, void* muzzleArg, Vector3& direction, SpreadSave& spread)
    {
        const game::SilentAimInfo& info = game::SilentAim();
        const game::Offsets& f = game::Fields();
        const uintptr_t weapon = reinterpret_cast<uintptr_t>(self);

        uintptr_t user = 0;
        const uintptr_t player = game::PlayerActor();
        if (!player || !mem::SafeRead(weapon + info.weaponUser, user) || user != player)
            return false;   // bots' bullets are never touched

        esp::Target target;
        if (!esp::PickTarget(target))
            return false;   // nobody inside the FOV circle: the shot goes where you aim

        Vector3 muzzle{};
        if (!mem::SafeRead(reinterpret_cast<uintptr_t>(muzzleArg), muzzle))
            return false;

        // Where the head is right now (we're on the main thread), falling back to the last Collect.
        Vector3 head{ target.x, target.y, target.z };
        Vector3 fresh{};
        if (ReadVector(game::Unity().transformGetPosition, reinterpret_cast<void*>(target.head), fresh))
            head = fresh;

        // Bullet drop and target movement: the bullet flies at direction * speed and gains
        // projectileGravity every second, so aim where the head will be, raised by the drop.
        float speed = 0.0f;
        Vector3 gravity{}, velocity{};
        mem::SafeRead(weapon + info.weaponProjectileSpeed, speed);
        mem::SafeRead(weapon + info.weaponProjectileGravity, gravity);
        if (info.actorVelocity)
            ReadVector(info.actorVelocity, reinterpret_cast<void*>(target.actor), velocity);

        Vector3 aim = head;
        if (speed > kMinProjectileSpeed)
        {
            for (int i = 0; i < kLeadIterations; ++i)
            {
                const float t = Length(aim - muzzle) / speed;
                aim = head + velocity * t - gravity * (0.5f * t * t);
            }
        }

        const Vector3 toAim = aim - muzzle;
        const float distance = Length(toAim);
        if (distance <= 0.001f)
            return false;
        direction = toAim * (1.0f / distance);

        // The game adds random spread after this; zero it for this one bullet so it lands on the head.
        uintptr_t config = 0;
        if (mem::SafeRead(weapon + f.weaponConfiguration, config) && config
            && mem::SafeRead(config + info.configSpread, spread.baseSpread)
            && mem::SafeRead(weapon + f.weaponFollowupSpread, spread.followupSpread))
        {
            spread.config = config;
            spread.weapon = weapon;
            spread.active = true;
            mem::SafeWrite(config + info.configSpread, 0.0f);
            mem::SafeWrite(weapon + f.weaponFollowupSpread, 0.0f);
        }

        if (!g_loggedFirst)
        {
            g_loggedFirst = true;
            logger::Info("silent aim: first shot redirected (%.1f m, speed %.0f, lead velocity %.1f m/s)",
                         distance, speed, Length(velocity));
        }
        return true;
    }

    void RestoreSpread(const SpreadSave& spread)
    {
        const game::SilentAimInfo& info = game::SilentAim();
        mem::SafeWrite(spread.config + info.configSpread, spread.baseSpread);
        mem::SafeWrite(spread.weapon + game::Fields().weaponFollowupSpread, spread.followupSpread);
    }

    // No C++ objects in these two, so __try is allowed.
    bool GuardedRedirect(void* self, void* muzzle, Vector3& direction, SpreadSave& spread, bool& redirected)
    {
        __try { redirected = Redirect(self, muzzle, direction, spread); return true; }
        __except (EXCEPTION_EXECUTE_HANDLER) { redirected = false; return false; }
    }

    bool GuardedRestoreSpread(const SpreadSave& spread)
    {
        __try { RestoreSpread(spread); return true; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    void* HookedSpawnProjectile(void* self, void* direction, void* muzzle, uint64_t hasUser)
    {
        hooks::CallGuard guard;

        // Our own copy: the game's direction (used again for its other pellets and effects) is left alone.
        Vector3 redirectedDirection{};
        SpreadSave spread;
        bool redirected = false;

        if (gameState.silentAim && !g_faulted.load(std::memory_order_acquire)
            && !GuardedRedirect(self, muzzle, redirectedDirection, spread, redirected))
        {
            g_faulted.store(true, std::memory_order_release);
            logger::Error("silent aim faulted; it's off until re-inject (shots are unaffected)");
        }

        void* projectile = g_original(self, redirected ? &redirectedDirection : direction, muzzle, hasUser);

        if (spread.active && !GuardedRestoreSpread(spread))
            logger::Error("silent aim: couldn't put the weapon's spread back");

        tracers::OnSpawn(self, muzzle, projectile);   // guarded inside; only acts on the player's bullets

        return projectile;
    }
}

namespace silentaim
{
    bool InstallHook()
    {
        const game::SilentAimInfo& info = game::SilentAim();
        if (!info.found)
            return false;

        const bool ok = hooks::Create("Weapon.SpawnProjectile", info.spawnProjectile,
                                      reinterpret_cast<void*>(&HookedSpawnProjectile),
                                      reinterpret_cast<void**>(&g_original));
        g_installed.store(ok, std::memory_order_release);
        return ok;
    }

    bool Installed() { return g_installed.load(std::memory_order_acquire); }

    bool Faulted() { return g_faulted.load(std::memory_order_acquire); }
}
