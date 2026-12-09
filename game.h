#pragma once
#include <cstdint>
#include "jit.h"

// Ravenfield's managed classes, looked up through Mono (Phase 2).
namespace game
{
    struct SchemaStatus
    {
        bool monoReady = false;
        int  classesFound = 0;
        int  classesExpected = 0;
        int  offsetsMatched = 0;    // EA40 offsets from the external trainer that still hold a field
        int  offsetsExpected = 0;
        bool instanceFieldFound = false;
    };

    // Looks up the classes and fields, checks them against the known EA40 layout, and writes a
    // full field dump to `dumpPath`. Must run on a thread attached to Mono (mono::ThreadScope).
    // Call before the render hooks are enabled: the status is read-only afterwards.
    void ResolveSchema(const wchar_t* dumpPath);

    const SchemaStatus& Status();

    // Field offsets resolved by name (D4). `ok` is false if any of them is missing,
    // in which case nothing may read through them.
    struct Offsets
    {
        bool     ok = false;

        uint32_t actorManagerPlayer = 0;     // ActorManager.player
        uint32_t actorManagerActors = 0;     // ActorManager.actors (List<Actor>)
        uint32_t actorManagerCanSee = 0;     // ActorManager.actorsCanSeeEachOther (bool[,])
        uint32_t fpParentActor = 0;          // PlayerFpParent.actor
        uint32_t fpParentRotationSpring = 0; // PlayerFpParent.rotationSpring (Spring)
        uint32_t springMin = 0;              // Spring.min (Vector3)
        uint32_t springMax = 0;              // Spring.max (Vector3)

        uint32_t actorHealth = 0;            // Actor.health
        uint32_t actorMaxHealth = 0;         // Actor.maxHealth
        uint32_t actorDead = 0;              // Actor.dead
        uint32_t actorBalance = 0;           // Actor.balance
        uint32_t actorMaxBalance = 0;        // Actor.maxBalance
        uint32_t actorSpeedMultiplier = 0;   // Actor.speedMultiplier
        uint32_t actorIsIgnored = 0;         // Actor.isIgnored
        uint32_t actorIsInvulnerable = 0;    // Actor.isInvulnerable
        uint32_t actorActiveWeapon = 0;      // Actor.activeWeapon
        uint32_t actorController = 0;        // Actor.controller
        uint32_t actorWeapons = 0;           // Actor.weapons (Weapon[])
        uint32_t actorTeam = 0;              // Actor.team (from Hurtable)
        uint32_t actorTeamActorIndex = 0;    // Actor.teamActorIndex (row/column in the visibility table)
        uint32_t actorAnimatedBones = 0;     // Actor.animatedBones (Transform[])
        uint32_t actorRagdollBones = 0;      // Actor.ragdollBones (Transform[])
        uint32_t actorRagdoll = 0;           // Actor.ragdoll (ActiveRaggy)
        uint32_t raggyState = 0;             // ActiveRaggy.state (0 = animated)

        uint32_t weaponAmmo = 0;             // Weapon.ammo
        uint32_t weaponSpareAmmo = 0;        // Weapon.spareAmmo
        uint32_t weaponFollowupSpread = 0;   // Weapon.followupSpreadMagnitude
        uint32_t weaponHeat = 0;             // Weapon.heat
        uint32_t weaponConfiguration = 0;    // Weapon.configuration
        uint32_t weaponWalkBob = 0;          // Weapon.walkBobMultiplier
        uint32_t weaponSprintBob = 0;        // Weapon.sprintBobMultiplier
        uint32_t weaponProneBob = 0;         // Weapon.proneBobMultiplier

        uint32_t configAmmo = 0;             // Weapon.Configuration.ammo (magazine size)
        uint32_t configSpareAmmo = 0;        // Weapon.Configuration.spareAmmo
        uint32_t configKickback = 0;         // Weapon.Configuration.kickback
        uint32_t configRandomKick = 0;       // Weapon.Configuration.randomKick
        uint32_t configSnapMagnitude = 0;    // Weapon.Configuration.snapMagnitude
        uint32_t configRattleMagnitude = 0;  // Weapon.Configuration.rattleMagnitude

        uint32_t fpsFpParent = 0;            // FpsActorController.fpParent
        uint32_t fpsUnlockCursor = 0;        // FpsActorController.unlockCursorRavenscriptOverride
        uint32_t fpsAllowMouseLook = 0;      // FpsActorController.allowMouseLookRavenscriptOverride
    };
    const Offsets& Fields();

    // Native code of PlayerFpParent.LateUpdate, the main-thread tick hook target (Phase 3).
    void* PlayerFpParentLateUpdate();

    // ActorManager.player, read fresh (0 outside a match).
    uintptr_t PlayerActor();

    // Unity methods called on the main thread (null if not found).
    struct UnityMethods
    {
        void* transformGetPosition = nullptr;   // Transform.get_position()
        void* cameraGetMain = nullptr;          // static Camera.get_main()
        void* cameraWorldToScreen = nullptr;    // Camera.WorldToScreenPoint(Vector3)
        void* screenGetWidth = nullptr;         // static Screen.get_width() (the game's render size,
        void* screenGetHeight = nullptr;        // which differs from the window in scaled fullscreen)
        void* componentGetTransform = nullptr;  // Component.get_transform() (e.g. the camera's)
        void* transformGetForward = nullptr;    // Transform.get_forward()
        void* transformGetParent = nullptr;     // Transform.get_parent() (skeleton links)
        void* cameraGetFieldOfView = nullptr;   // Camera.get_fieldOfView() (vertical, degrees; ESP culling)
    };
    const UnityMethods& Unity();

    // Silent aim: Weapon.SpawnProjectile(Vector3 direction, Vector3 muzzlePosition, bool hasUser) is
    // called once per bullet with its final world-space direction, right before the bullet exists.
    // Kept apart from Offsets so a miss here only disables silent aim.
    struct SilentAimInfo
    {
        bool     found = false;
        void*    spawnProjectile = nullptr;      // native code of Weapon.SpawnProjectile
        uint32_t weaponUser = 0;                 // Weapon._user (Actor)
        uint32_t weaponProjectileSpeed = 0;      // Weapon.projectileSpeed (float)
        uint32_t weaponProjectileGravity = 0;    // Weapon.projectileGravity (Vector3, gravity x the bullet's multiplier)
        uint32_t configSpread = 0;               // Weapon.Configuration.spread (base spread)
        void*    actorVelocity = nullptr;        // Actor.Velocity() method, for leading moving targets (optional)
    };
    const SilentAimInfo& SilentAim();

    // Flop: knocks every enemy over, pulling them out of vehicle seats first. Methods are looked up by
    // name with fallbacks (logged), and kept apart from Offsets so a miss here only disables Flop.
    struct FlopInfo
    {
        bool     found = false;          // a way to ragdoll was found (needed)
        void*    knockOver = nullptr;    // Actor.KnockOver(Vector3 force), preferred: ragdoll + a push
        void*    fallOver = nullptr;     // Actor.FallOver(), plain ragdoll (fallback)
        void*    leaveSeat = nullptr;    // Actor.LeaveSeat(bool forcedByFallingOver)
        void*    exitVehicle = nullptr;  // Actor.ExitVehicle() (fallback for leaving a seat)
        uint32_t actorSeat = 0;          // Actor.seat (Seat, null when on foot); 0 = not found
    };
    const FlopInfo& Flop();

    // Whole-body bones by humanoid type (legs and feet aren't in Actor.animatedBones), for the box ESP.
    // ActiveRaggy.HumanBoneTransformAnimated / Ragdoll(HumanBodyBones) return the bone's Transform in
    // the animated or the ragdoll body. Only used if the parameter really is UnityEngine.HumanBodyBones.
    struct HumanBoneInfo
    {
        bool  found = false;
        void* animated = nullptr;   // ActiveRaggy.HumanBoneTransformAnimated(HumanBodyBones)
        void* ragdoll = nullptr;    // ActiveRaggy.HumanBoneTransformRagdoll(HumanBodyBones)
    };
    const HumanBoneInfo& HumanBones();

    // Bullet tracers. Bullets start in Weapon.SpawnProjectile (the silent aim hook, which hands each
    // new Projectile over); Projectile.Hit(Ray, RaycastHit, ref bool) runs at every impact with the
    // exact hit point. Kept apart so a miss here only disables tracers.
    struct TracerInfo
    {
        bool  found = false;
        void* projectileHit = nullptr;         // native code of Projectile.Hit
        void* isActiveAndEnabled = nullptr;    // Behaviour.get_isActiveAndEnabled(): false once a bullet is back in the pool
    };
    const TracerInfo& Tracers();

    // Float literals patched inside the game's compiled code (signatures from the external trainer).
    // Located at startup; Apply/Revert only from the main thread or during unload.
    struct CodePatches
    {
        // FpsActorController.ReceivedDamage: the two 5.0f thresholds that trigger the camera kick
        // and screen shake. Raised to FLT_MAX for No damage flinch. Both or neither.
        jit::LiteralPatch flinchBalance;
        jit::LiteralPatch flinchDamage;
        bool flinchFound = false;

        // PlayerFpParent.LateUpdate: the 0.1f hip-fire extraPitch target. Set to 0 for centered aim.
        jit::LiteralPatch hipPitch;
        bool hipPitchFound = false;
    };
    CodePatches& Patches();

    // Mono runtime layouts (stable for this Mono build).
    constexpr uint32_t kListItems = 0x10;       // List<T>._items (T[])
    constexpr uint32_t kListSize = 0x18;        // List<T>._size
    constexpr uint32_t kArrayLength = 0x18;     // T[] length
    constexpr uint32_t kArrayData = 0x20;       // T[] first element
    constexpr uint32_t k2dArrayBounds = 0x10;   // T[,] -> bounds (dim0 length +0x0, dim1 length +0x8)
    constexpr uint32_t k2dArrayData = 0x20;     // T[,] first element, row-major

    // ActorManager.instance, read fresh each call (null on the main menu / between matches).
    // Plain guarded memory read: safe from any thread.
    uintptr_t ActorManagerInstance();
}
