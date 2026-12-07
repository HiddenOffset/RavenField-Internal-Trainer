#include "pch.h"
#include "features.h"
#include "gamestate.h"
#include "game.h"
#include "mem.h"
#include "log.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <unordered_map>

namespace
{
    // A value we force on one object while a feature is on. The original is saved the first frame,
    // and written back when the feature turns off or on unload. If the object changes (a different
    // player Actor), the old original is dropped rather than written onto the wrong object.
    template <typename T>
    struct Held
    {
        bool      active = false;
        uintptr_t owner = 0;
        uint32_t  offset = 0;
        T         original{};

        void Apply(bool want, uintptr_t object, uint32_t fieldOffset, const T& value)
        {
            if (!object)
                return;   // no player this frame: keep state until we see one again

            if (active && owner != object)
                active = false;   // different object now; its original isn't ours to restore

            if (want)
            {
                if (!active)
                {
                    if (!mem::SafeRead(object + fieldOffset, original))
                        return;
                    owner = object;
                    offset = fieldOffset;
                    active = true;
                }
                mem::SafeWrite(object + fieldOffset, value);
            }
            else if (active)
            {
                mem::SafeWrite(object + offset, original);
                active = false;
            }
        }

        // Unload: restore only onto the object we took the original from. True if it wrote.
        bool Release(uintptr_t object)
        {
            const bool restored = active && object && owner == object && mem::SafeWrite(object + offset, original);
            active = false;
            return restored;
        }
    };

    // Floats forced on several objects at once (each of the player's weapons). Originals are kept
    // per object. Restore only writes to objects still reachable from the player's weapons: one we
    // can no longer reach may have been freed, and writing there could corrupt whatever reuses it.
    template <size_t N>
    struct ObjectFloats
    {
        std::array<uint32_t, N> offsets{};
        std::unordered_map<uintptr_t, std::array<float, N>> saved;

        void Apply(uintptr_t object, float value)
        {
            if (!object)
                return;
            if (saved.find(object) == saved.end())
            {
                std::array<float, N> original{};
                for (size_t i = 0; i < N; ++i)
                    if (!mem::SafeRead(object + offsets[i], original[i]))
                        return;
                saved.emplace(object, original);
            }
            for (size_t i = 0; i < N; ++i)
                mem::SafeWrite(object + offsets[i], value);
        }

        // Returns how many objects were restored.
        size_t Restore(const std::vector<uintptr_t>& reachable)
        {
            size_t restored = 0;
            for (uintptr_t object : reachable)
            {
                auto it = saved.find(object);
                if (it == saved.end())
                    continue;
                for (size_t i = 0; i < N; ++i)
                    mem::SafeWrite(object + offsets[i], it->second[i]);
                ++restored;
            }
            saved.clear();
            return restored;
        }
    };

    ObjectFloats<3> g_noBob;      // on Weapon: walk / sprint / prone bob
    ObjectFloats<4> g_noRecoil;   // on Weapon.Configuration: kickback / randomKick / snap / rattle
    ObjectFloats<6> g_swayLimits; // on PlayerFpParent.rotationSpring: min.xyz / max.xyz

    Held<bool>  g_godMode;
    Held<bool>  g_ignorePlayer;
    Held<float> g_maxBalance;
    Held<float> g_speed;
    Held<bool>  g_unlockCursor;     // on FpsActorController, while the menu is open
    Held<bool>  g_allowMouseLook;

    // Set by RestoreAll: ticks that still run before the hooks are removed must not re-apply.
    std::atomic<bool> g_stopped{ false };

    constexpr float kNoFallBalance = 9999.0f;

    template <typename T>
    T Read(uintptr_t address, T fallback = T{})
    {
        T value = fallback;
        mem::SafeRead(address, value);
        return value;
    }

    // The player's weapons (the weapons array plus the active one, which can be a sub-weapon).
    std::vector<uintptr_t> PlayerWeapons(const game::Offsets& f, uintptr_t actor)
    {
        std::vector<uintptr_t> weapons;
        if (!actor)
            return weapons;

        const uintptr_t array = Read<uintptr_t>(actor + f.actorWeapons);
        const uint64_t length = array ? Read<uint64_t>(array + game::kArrayLength) : 0;
        for (uint64_t i = 0; i < length && i < 32; ++i)
        {
            if (const uintptr_t weapon = Read<uintptr_t>(array + game::kArrayData + i * sizeof(uintptr_t)))
                weapons.push_back(weapon);
        }

        const uintptr_t active = Read<uintptr_t>(actor + f.actorActiveWeapon);
        if (active && std::find(weapons.begin(), weapons.end(), active) == weapons.end())
            weapons.push_back(active);
        return weapons;
    }

    std::vector<uintptr_t> Configurations(const game::Offsets& f, const std::vector<uintptr_t>& weapons)
    {
        std::vector<uintptr_t> configs;
        for (uintptr_t weapon : weapons)
            if (const uintptr_t config = Read<uintptr_t>(weapon + f.weaponConfiguration))
                configs.push_back(config);
        return configs;
    }

    void SetPerWeaponOffsets(const game::Offsets& f)
    {
        g_noBob.offsets = { f.weaponWalkBob, f.weaponSprintBob, f.weaponProneBob };
        g_noRecoil.offsets = { f.configKickback, f.configRandomKick, f.configSnapMagnitude, f.configRattleMagnitude };
        g_swayLimits.offsets = { f.springMin, f.springMin + 4, f.springMin + 8,
                                 f.springMax, f.springMax + 4, f.springMax + 8 };
    }

    // Centered aim, part of No weapon bob (as in the external's last version): the hip-fire pitch
    // tilt literal in LateUpdate, and look sway pinned by zeroing the rotation spring's limits.
    // Spring.Update clamps its position to these limits every update.
    void ApplyCenteredAim(const game::Offsets& f, uintptr_t fpParent)
    {
        game::CodePatches& patches = game::Patches();
        const uintptr_t spring = Read<uintptr_t>(fpParent + f.fpParentRotationSpring);

        if (gameState.noBob)
        {
            if (patches.hipPitchFound)
                patches.hipPitch.Apply();
            g_swayLimits.Apply(spring, 0.0f);
        }
        else
        {
            patches.hipPitch.Revert();
            if (!g_swayLimits.saved.empty())
                g_swayLimits.Restore({ spring });
        }
    }

    // No damage flinch: both ReceivedDamage thresholds, or neither.
    void ApplyDamageFlinch()
    {
        game::CodePatches& patches = game::Patches();
        if (gameState.noDamageFlinch && patches.flinchFound)
        {
            if (!patches.flinchBalance.Apply() || !patches.flinchDamage.Apply())
            {
                patches.flinchBalance.Revert();
                patches.flinchDamage.Revert();
            }
        }
        else
        {
            patches.flinchBalance.Revert();
            patches.flinchDamage.Revert();
        }
    }

    // No bob / no recoil: forced on the active weapon each frame, restored on all held weapons
    // when switched off.
    void ApplyPerWeapon(const game::Offsets& f, uintptr_t actor)
    {
        const uintptr_t weapon = Read<uintptr_t>(actor + f.actorActiveWeapon);
        const uintptr_t config = weapon ? Read<uintptr_t>(weapon + f.weaponConfiguration) : 0;

        if (gameState.noBob)
            g_noBob.Apply(weapon, 0.0f);
        else if (!g_noBob.saved.empty())
            g_noBob.Restore(PlayerWeapons(f, actor));

        if (gameState.noRecoil)
            g_noRecoil.Apply(config, 0.0f);
        else if (!g_noRecoil.saved.empty())
            g_noRecoil.Restore(Configurations(f, PlayerWeapons(f, actor)));
    }

    void ApplyNoFall(const game::Offsets& f, uintptr_t actor)
    {
        const bool want = gameState.noFall;
        const bool wasActive = g_maxBalance.active;
        g_maxBalance.Apply(want, actor, f.actorMaxBalance, kNoFallBalance);

        if (want)
            mem::SafeWrite(actor + f.actorBalance, kNoFallBalance);
        else if (wasActive)
            mem::SafeWrite(actor + f.actorBalance, g_maxBalance.original);   // back to full, not 9999
    }

    void ApplyWeapon(const game::Offsets& f, uintptr_t actor)
    {
        const uintptr_t weapon = Read<uintptr_t>(actor + f.actorActiveWeapon);
        if (!weapon)
            return;
        const uintptr_t config = Read<uintptr_t>(weapon + f.weaponConfiguration);

        // Keep the magazine full (its configured size, so the HUD stays sensible).
        if (gameState.infiniteAmmo && config)
        {
            const int magazine = Read<int>(config + f.configAmmo);
            if (magazine > 0 && Read<int>(weapon + f.weaponAmmo) < magazine)
                mem::SafeWrite(weapon + f.weaponAmmo, magazine);
        }

        // Keep the reserve at the weapon's starting amount.
        if (gameState.infiniteReserve && config)
        {
            const int reserve = Read<int>(config + f.configSpareAmmo);
            if (reserve > 0 && Read<int>(weapon + f.weaponSpareAmmo) < reserve)
                mem::SafeWrite(weapon + f.weaponSpareAmmo, reserve);
        }

        // Spread that builds up while firing (the old internal's "spread" field).
        if (gameState.noSpread)
            mem::SafeWrite(weapon + f.weaponFollowupSpread, 0.0f);

        if (gameState.noOverheat)
            mem::SafeWrite(weapon + f.weaponHeat, 0.0f);
    }

    // Frees the cursor and stops mouse-look while the menu is open, using the overrides the game
    // provides for Ravenscript mod UIs.
    void ApplyMenuCursor(const game::Offsets& f, uintptr_t controller)
    {
        const bool menuOpen = gameState.menuOpen;
        g_unlockCursor.Apply(menuOpen, controller, f.fpsUnlockCursor, true);
        g_allowMouseLook.Apply(menuOpen, controller, f.fpsAllowMouseLook, false);
    }
}

namespace features
{
    void Tick(void* fpParent)
    {
        const game::Offsets& f = game::Fields();
        if (!f.ok || !fpParent || g_stopped.load(std::memory_order_acquire))
            return;

        const uintptr_t actor = Read<uintptr_t>(reinterpret_cast<uintptr_t>(fpParent) + f.fpParentActor);
        if (!actor)
            return;

        // The player's controller is the FpsActorController.
        const uintptr_t controller = Read<uintptr_t>(actor + f.actorController);
        ApplyMenuCursor(f, controller);

        g_godMode.Apply(gameState.godMode, actor, f.actorIsInvulnerable, true);
        g_ignorePlayer.Apply(gameState.ignorePlayer, actor, f.actorIsIgnored, true);

        const float speed = gameState.speed;
        g_speed.Apply(speed > 1.001f, actor, f.actorSpeedMultiplier, speed);

        ApplyNoFall(f, actor);

        SetPerWeaponOffsets(f);
        ApplyDamageFlinch();
        ApplyCenteredAim(f, reinterpret_cast<uintptr_t>(fpParent));
        if (!Read<bool>(actor + f.actorDead))
        {
            ApplyWeapon(f, actor);
            ApplyPerWeapon(f, actor);
        }
    }

    void RestoreAll()
    {
        g_stopped.store(true, std::memory_order_release);

        // Code patches don't depend on the player (or on field lookups): always put them back.
        game::CodePatches& patches = game::Patches();
        const bool flinchBalance = patches.flinchBalance.Revert();
        const bool flinchDamage = patches.flinchDamage.Revert();
        if (flinchBalance || flinchDamage)
            logger::Info("restored: No damage flinch thresholds back to 5.0 (%s%s)",
                         flinchBalance ? "balance" : "", flinchDamage ? (flinchBalance ? ", damage" : "damage") : "");
        if (patches.hipPitch.Revert())
            logger::Info("restored: hip-fire pitch target back to 0.1");

        const game::Offsets& f = game::Fields();
        if (!f.ok)
            return;

        const uintptr_t actor = game::PlayerActor();
        const uintptr_t controller = actor ? Read<uintptr_t>(actor + f.actorController) : 0;
        if (!actor && (g_godMode.active || g_ignorePlayer.active || g_speed.active || g_maxBalance.active))
            logger::Warn("no player (not in a match); player values can't be restored and are left as-is");

        if (g_godMode.Release(actor))
            logger::Info("restored: god mode (isInvulnerable)");
        if (g_ignorePlayer.Release(actor))
            logger::Info("restored: ignore player (isIgnored)");
        if (g_speed.Release(actor))
            logger::Info("restored: speed multiplier");

        if (g_maxBalance.active && g_maxBalance.owner == actor)
            mem::SafeWrite(actor + f.actorBalance, g_maxBalance.original);
        if (g_maxBalance.Release(actor))
            logger::Info("restored: no fall (max balance)");

        if (g_unlockCursor.Release(controller) | g_allowMouseLook.Release(controller))
            logger::Info("restored: cursor lock / mouse look");

        SetPerWeaponOffsets(f);
        const std::vector<uintptr_t> weapons = PlayerWeapons(f, actor);
        if (const size_t count = g_noBob.Restore(weapons))
            logger::Info("restored: weapon bob on %zu weapon(s)", count);
        if (const size_t count = g_noRecoil.Restore(Configurations(f, weapons)))
            logger::Info("restored: recoil on %zu weapon(s)", count);

        const uintptr_t fpParent = controller ? Read<uintptr_t>(controller + f.fpsFpParent) : 0;
        const uintptr_t spring = fpParent ? Read<uintptr_t>(fpParent + f.fpParentRotationSpring) : 0;
        if (g_swayLimits.Restore({ spring }))
            logger::Info("restored: look sway limits");
    }
}
