#include "pch.h"
#include "game.h"
#include "mono.h"
#include "mem.h"
#include "log.h"
#include <cstdio>
#include <cstring>

namespace
{
    enum ClassId
    {
        kActorManager,
        kActor,
        kFpsActorController,
        kPlayerFpParent,
        kWeapon,
        kWeaponConfiguration,
        kActiveRaggy,
        kSpring,
        kClassCount
    };

    // Ravenfield's gameplay classes live in Assembly-CSharp's global namespace.
    constexpr const char* kAssembly = "Assembly-CSharp";
    constexpr const char* kClassNames[kClassCount] = {
        "ActorManager", "Actor", "FpsActorController", "PlayerFpParent",
        "Weapon", "Weapon/Configuration", "ActiveRaggy", "Spring",
    };

    // Offsets the EA40 external trainer validated (its addresses.h). For each, Phase 2 reports which
    // field now sits there, which gives us real field names to code against from Phase 4 on.
    struct Expected
    {
        ClassId     cls;
        uint32_t    offset;
        const char* meaning;
    };

    constexpr Expected kExpected[] = {
        { kActorManager, 0x100, "List<Actor> actors" },
        { kActorManager, 0x110, "local player Actor" },
        { kActorManager, 0x150, "bool[,] visibility matrix" },
        { kActorManager, 0x170, "float[,] distance matrix" },

        { kActor, 0x018, "team" },
        { kActor, 0x020, "controller" },
        { kActor, 0x028, "ActiveRaggy ragdoll" },
        { kActor, 0x0A0, "active weapon" },
        { kActor, 0x0F8, "Transform[] animatedBones" },
        { kActor, 0x100, "Transform[] ragdollBones" },
        { kActor, 0x120, "teamActorIndex" },
        { kActor, 0x128, "health" },
        { kActor, 0x130, "balance" },
        { kActor, 0x134, "max balance" },
        { kActor, 0x138, "dead flag" },
        { kActor, 0x2A3, "ignore player (old internal)" },
        { kActor, 0x2EC, "cachedPosition" },
        { kActor, 0x360, "speed multiplier" },

        { kFpsActorController, 0x040, "fpParent" },
        { kFpsActorController, 0x120, "camera worldToLocal" },
        { kFpsActorController, 0x160, "camera localToWorld" },

        { kPlayerFpParent, 0x058, "Actor back-pointer" },
        { kPlayerFpParent, 0x068, "rotationSpring" },
        { kPlayerFpParent, 0x0F4, "ADS FOV ratio" },
        { kPlayerFpParent, 0x0FC, "aiming" },
        { kPlayerFpParent, 0x104, "normal FOV" },
        { kPlayerFpParent, 0x108, "zoom FOV" },
        { kPlayerFpParent, 0x114, "extraPitch" },

        { kWeapon, 0x040, "configuration" },
        { kWeapon, 0x138, "walk bob multiplier" },
        { kWeapon, 0x13C, "sprint bob multiplier" },
        { kWeapon, 0x140, "prone bob multiplier" },
        { kWeapon, 0x14C, "ammo" },
        { kWeapon, 0x1A0, "runtime spread" },
        { kWeapon, 0x1B4, "heat" },
        { kWeapon, 0x1F8, "reserve ammo" },

        { kWeaponConfiguration, 0x0C0, "kickback" },
        { kWeaponConfiguration, 0x0C4, "random kick" },
        { kWeaponConfiguration, 0x0C8, "spread" },
        { kWeaponConfiguration, 0x0CC, "followup spread gain" },

        { kActiveRaggy, 0x0B0, "state" },

        { kSpring, 0x030, "min limit (Vector3)" },
        { kSpring, 0x03C, "max limit (Vector3)" },
    };

    mono::Class*     g_classes[kClassCount]{};
    game::SchemaStatus g_status;

    game::Offsets g_offsets;
    void* g_lateUpdate = nullptr;

    bool ResolveOffset(ClassId cls, const char* name, uint32_t& out)
    {
        mono::Field* field = mono::FindField(g_classes[cls], name);
        if (!field || mono::FieldIsStatic(field))
        {
            logger::Error("field %s.%s not found", kClassNames[cls], name);
            return false;
        }
        out = mono::FieldOffset(field);
        return true;
    }

    void ResolveOffsets()
    {
        game::Offsets o;
        bool ok = true;
        ok &= ResolveOffset(kActorManager, "player", o.actorManagerPlayer);
        ok &= ResolveOffset(kActorManager, "actors", o.actorManagerActors);
        ok &= ResolveOffset(kActorManager, "actorsCanSeeEachOther", o.actorManagerCanSee);
        ok &= ResolveOffset(kPlayerFpParent, "actor", o.fpParentActor);
        ok &= ResolveOffset(kPlayerFpParent, "rotationSpring", o.fpParentRotationSpring);
        ok &= ResolveOffset(kSpring, "min", o.springMin);
        ok &= ResolveOffset(kSpring, "max", o.springMax);

        ok &= ResolveOffset(kActor, "health", o.actorHealth);
        ok &= ResolveOffset(kActor, "maxHealth", o.actorMaxHealth);
        ok &= ResolveOffset(kActor, "dead", o.actorDead);
        ok &= ResolveOffset(kActor, "balance", o.actorBalance);
        ok &= ResolveOffset(kActor, "maxBalance", o.actorMaxBalance);
        ok &= ResolveOffset(kActor, "speedMultiplier", o.actorSpeedMultiplier);
        ok &= ResolveOffset(kActor, "isIgnored", o.actorIsIgnored);
        ok &= ResolveOffset(kActor, "isInvulnerable", o.actorIsInvulnerable);
        ok &= ResolveOffset(kActor, "activeWeapon", o.actorActiveWeapon);
        ok &= ResolveOffset(kActor, "controller", o.actorController);
        ok &= ResolveOffset(kActor, "weapons", o.actorWeapons);
        ok &= ResolveOffset(kActor, "team", o.actorTeam);
        ok &= ResolveOffset(kActor, "teamActorIndex", o.actorTeamActorIndex);
        ok &= ResolveOffset(kActor, "animatedBones", o.actorAnimatedBones);
        ok &= ResolveOffset(kActor, "ragdollBones", o.actorRagdollBones);
        ok &= ResolveOffset(kActor, "ragdoll", o.actorRagdoll);
        ok &= ResolveOffset(kActiveRaggy, "state", o.raggyState);

        ok &= ResolveOffset(kWeapon, "ammo", o.weaponAmmo);
        ok &= ResolveOffset(kWeapon, "spareAmmo", o.weaponSpareAmmo);
        ok &= ResolveOffset(kWeapon, "followupSpreadMagnitude", o.weaponFollowupSpread);
        ok &= ResolveOffset(kWeapon, "heat", o.weaponHeat);
        ok &= ResolveOffset(kWeapon, "configuration", o.weaponConfiguration);
        ok &= ResolveOffset(kWeapon, "walkBobMultiplier", o.weaponWalkBob);
        ok &= ResolveOffset(kWeapon, "sprintBobMultiplier", o.weaponSprintBob);
        ok &= ResolveOffset(kWeapon, "proneBobMultiplier", o.weaponProneBob);

        ok &= ResolveOffset(kWeaponConfiguration, "ammo", o.configAmmo);
        ok &= ResolveOffset(kWeaponConfiguration, "spareAmmo", o.configSpareAmmo);
        ok &= ResolveOffset(kWeaponConfiguration, "kickback", o.configKickback);
        ok &= ResolveOffset(kWeaponConfiguration, "randomKick", o.configRandomKick);
        ok &= ResolveOffset(kWeaponConfiguration, "snapMagnitude", o.configSnapMagnitude);
        ok &= ResolveOffset(kWeaponConfiguration, "rattleMagnitude", o.configRattleMagnitude);

        ok &= ResolveOffset(kFpsActorController, "fpParent", o.fpsFpParent);
        ok &= ResolveOffset(kFpsActorController, "unlockCursorRavenscriptOverride", o.fpsUnlockCursor);
        ok &= ResolveOffset(kFpsActorController, "allowMouseLookRavenscriptOverride", o.fpsAllowMouseLook);
        o.ok = ok;
        g_offsets = o;
        logger::Info("field offsets by name: %s", ok ? "all resolved" : "MISSING (see above)");
    }

    void ResolveLateUpdate()
    {
        mono::Method* method = mono::FindMethod(g_classes[kPlayerFpParent], "LateUpdate", 0);
        if (!method)
        {
            logger::Error("PlayerFpParent.LateUpdate not found");
            return;
        }
        g_lateUpdate = mono::CompileMethod(method);
        if (g_lateUpdate)
            logger::Info("PlayerFpParent.LateUpdate code at %p", g_lateUpdate);
        else
            logger::Error("PlayerFpParent.LateUpdate failed to compile");
    }

    game::CodePatches g_patches;

    // Signatures validated by the external trainer on EA40 (its addresses.h).
    namespace sig
    {
        // FpsActorController.ReceivedDamage:
        //   movss xmm0,[rbp-150] (balanceDamage) / [rbp-148] (damage); cvtss2sd
        //   movss xmm1,[rip+disp32]  <- 5.0f; cvtss2sd; comisd; jp; jae; mov rax,[rsi+40]
        constexpr const char* kBalanceGate =
            "F3 0F 10 85 B0 FE FF FF F3 0F 5A C0 F3 0F 10 0D ?? ?? ?? ?? "
            "F3 0F 5A C9 66 0F 2F C8 0F 8A ?? ?? ?? ?? 0F 83 ?? ?? ?? ?? 48 8B 46 40";
        constexpr const char* kDamageGate =
            "F3 0F 10 85 B8 FE FF FF F3 0F 5A C0 F3 0F 10 0D ?? ?? ?? ?? "
            "F3 0F 5A C9 66 0F 2F C8 0F 8A ?? ?? ?? ?? 0F 83 ?? ?? ?? ?? 48 8B 46 40";
        constexpr uint32_t  kGateMovssOffset = 0x0C;
        constexpr uintptr_t kDamageAfterBalance = 0xBB;

        // PlayerFpParent.LateUpdate: extraPitch = MoveTowards(extraPitch, aiming ? 0 : 0.1f, dt)
        constexpr const char* kExtraPitchTarget =
            "F3 0F 10 86 14 01 00 00 F3 0F 5A C0 0F B6 86 FC 00 00 00 "
            "48 89 B5 ?? ?? ?? ?? F2 0F 11 85 ?? ?? ?? ?? 85 C0 "
            "0F 85 ?? ?? ?? ?? F2 0F 10 8D ?? ?? ?? ?? "
            "F3 0F 10 05 ?? ?? ?? ?? F3 0F 5A C0";
        constexpr uint32_t kPitchMovssOffset = 0x32;

        // movss xmm,[rip+disp32]: disp32 at +4, 8 bytes long. Literal pool sits after the code.
        constexpr uint32_t  kDisp32Offset = 0x04;
        constexpr uint32_t  kMovssLength = 0x08;
        constexpr uintptr_t kMaxLiteralDistance = 0x4000;

        constexpr jit::Bytes4 kFive     = { 0x00, 0x00, 0xA0, 0x40 };   // 5.0f
        constexpr jit::Bytes4 kFltMax   = { 0xFF, 0xFF, 0x7F, 0x7F };   // FLT_MAX
        constexpr jit::Bytes4 kPointOne = { 0xCD, 0xCC, 0xCC, 0x3D };   // 0.1f
        constexpr jit::Bytes4 kZero     = { 0x00, 0x00, 0x00, 0x00 };   // 0.0f
    }

    // Exactly one match of `pattern` inside the method, or 0.
    uintptr_t FindOnce(uintptr_t start, size_t size, const char* pattern, const char* what)
    {
        const std::vector<uintptr_t> matches = jit::Find(start, size, jit::Parse(pattern));
        if (matches.size() != 1)
        {
            logger::Error("%s: %zu signature matches (expected 1)", what, matches.size());
            return 0;
        }
        return matches[0];
    }

    void LocateDamageFlinch()
    {
        // Compiling it now means the patch is ready before the first hit (the external had to wait).
        mono::Method* method = mono::FindMethod(g_classes[kFpsActorController], "ReceivedDamage", -1);
        uintptr_t start = 0;
        size_t size = 0;
        if (!mono::MethodCodeRange(mono::CompileMethod(method), start, size))
        {
            logger::Error("FpsActorController.ReceivedDamage not found/compiled; No damage flinch unavailable");
            return;
        }

        const uintptr_t balance = FindOnce(start, size, sig::kBalanceGate, "damage flinch balance gate");
        const uintptr_t damage = FindOnce(start, size, sig::kDamageGate, "damage flinch damage gate");
        if (!balance || !damage || damage != balance + sig::kDamageAfterBalance)
            return;

        const auto literal = [](uintptr_t match) {
            return jit::RipLiteral(match, sig::kGateMovssOffset, sig::kDisp32Offset, sig::kMovssLength,
                                   sig::kMaxLiteralDistance);
        };
        g_patches.flinchFound = g_patches.flinchBalance.Init(literal(balance), sig::kFive, sig::kFltMax)
                             && g_patches.flinchDamage.Init(literal(damage), sig::kFive, sig::kFltMax);

        if (g_patches.flinchFound)
            logger::Info("No damage flinch: thresholds found in ReceivedDamage");
        else
            logger::Error("No damage flinch: thresholds don't hold 5.0f; refusing to patch");
    }

    void LocateHipPitch(void* lateUpdate)
    {
        uintptr_t start = 0;
        size_t size = 0;
        if (!mono::MethodCodeRange(lateUpdate, start, size))
        {
            logger::Error("PlayerFpParent.LateUpdate code range unknown; centered aim unavailable");
            return;
        }

        const uintptr_t match = FindOnce(start, size, sig::kExtraPitchTarget, "hip-fire pitch target");
        const uintptr_t literal = match ? jit::RipLiteral(match, sig::kPitchMovssOffset, sig::kDisp32Offset,
                                                          sig::kMovssLength, sig::kMaxLiteralDistance) : 0;
        g_patches.hipPitchFound = g_patches.hipPitch.Init(literal, sig::kPointOne, sig::kZero);

        if (g_patches.hipPitchFound)
            logger::Info("Centered aim: hip-fire pitch target found in LateUpdate");
        else if (match)
            logger::Error("Centered aim: pitch literal doesn't hold 0.1f; refusing to patch");
    }

    game::UnityMethods g_unity;

    void ResolveUnityMethods()
    {
        mono::Image* core = mono::LoadedImage("UnityEngine.CoreModule");
        mono::Class* transform = mono::FindClass(core, "UnityEngine", "Transform");
        mono::Class* camera = mono::FindClass(core, "UnityEngine", "Camera");
        mono::Class* screen = mono::FindClass(core, "UnityEngine", "Screen");

        g_unity.transformGetPosition = mono::FindMethod(transform, "get_position", 0);
        g_unity.cameraGetMain = mono::FindMethod(camera, "get_main", 0);
        g_unity.cameraWorldToScreen = mono::FindMethod(camera, "WorldToScreenPoint", 1);
        g_unity.screenGetWidth = mono::FindMethod(screen, "get_width", 0);
        g_unity.screenGetHeight = mono::FindMethod(screen, "get_height", 0);

        mono::Class* component = mono::FindClass(core, "UnityEngine", "Component");
        g_unity.componentGetTransform = mono::FindMethod(component, "get_transform", 0);
        g_unity.transformGetForward = mono::FindMethod(transform, "get_forward", 0);
        g_unity.transformGetParent = mono::FindMethod(transform, "get_parent", 0);
        if (!g_unity.transformGetParent)
            logger::Warn("Transform.get_parent not found; skeleton ESP unavailable");
        g_unity.cameraGetFieldOfView = mono::FindMethod(camera, "get_fieldOfView", 0);
        if (!g_unity.cameraGetFieldOfView)
            logger::Warn("Camera.fieldOfView not found; skeletons are projected even when off screen");

        const bool ok = g_unity.transformGetPosition && g_unity.cameraGetMain && g_unity.cameraWorldToScreen;
        if (ok)
            logger::Info("Unity methods resolved (Transform.position, Camera.main, WorldToScreenPoint)");
        else
            logger::Error("Unity methods missing: position %p, main %p, w2s %p; ESP unavailable",
                          g_unity.transformGetPosition, g_unity.cameraGetMain, g_unity.cameraWorldToScreen);

        if (!g_unity.screenGetWidth || !g_unity.screenGetHeight)
            logger::Warn("Screen.width/height not found; ESP assumes the game renders at window size");
    }

    game::SilentAimInfo g_silentAim;

    void ResolveSilentAim()
    {
        game::SilentAimInfo s;
        mono::Method* method = mono::FindMethod(g_classes[kWeapon], "SpawnProjectile", 3);
        s.spawnProjectile = method ? mono::CompileMethod(method) : nullptr;
        if (!s.spawnProjectile)
            logger::Error("Weapon.SpawnProjectile not found/compiled; silent aim unavailable");

        bool ok = s.spawnProjectile != nullptr;
        ok &= ResolveOffset(kWeapon, "_user", s.weaponUser);
        ok &= ResolveOffset(kWeapon, "projectileSpeed", s.weaponProjectileSpeed);
        ok &= ResolveOffset(kWeapon, "projectileGravity", s.weaponProjectileGravity);
        ok &= ResolveOffset(kWeaponConfiguration, "spread", s.configSpread);
        s.actorVelocity = mono::FindMethod(g_classes[kActor], "Velocity", 0);
        if (!s.actorVelocity)
            logger::Warn("Actor.Velocity not found; silent aim won't lead moving targets");
        s.found = ok;
        g_silentAim = s;

        if (ok)
            logger::Info("Weapon.SpawnProjectile code at %p (_user +0x%X, projectileSpeed +0x%X, projectileGravity +0x%X)",
                         s.spawnProjectile, s.weaponUser, s.weaponProjectileSpeed, s.weaponProjectileGravity);
    }

    game::FlopInfo g_flop;

    void ResolveFlop()
    {
        game::FlopInfo s;
        mono::Class* actor = g_classes[kActor];
        s.knockOver = mono::FindMethod(actor, "KnockOver", 1);
        s.fallOver = mono::FindMethod(actor, "FallOver", 0);
        s.leaveSeat = mono::FindMethod(actor, "LeaveSeat", 1);
        s.exitVehicle = mono::FindMethod(actor, "ExitVehicle", 0);

        mono::Field* seat = mono::FindField(actor, "seat");
        if (seat && !mono::FieldIsStatic(seat))
            s.actorSeat = mono::FieldOffset(seat);

        s.found = s.knockOver || s.fallOver;
        g_flop = s;

        if (!s.found)
            logger::Error("Actor.KnockOver/FallOver not found; Flop unavailable (methods are listed in the dump)");
        else
            logger::Info("Flop: KnockOver %p, FallOver %p, LeaveSeat %p, ExitVehicle %p, seat +0x%X",
                         s.knockOver, s.fallOver, s.leaveSeat, s.exitVehicle, s.actorSeat);
        if (s.found && (!s.actorSeat || (!s.leaveSeat && !s.exitVehicle)))
            logger::Warn("Flop: no way to leave a seat found; enemies in vehicles stay seated");
    }

    game::HumanBoneInfo g_humanBones;

    // One of the HumanBoneTransform* methods, only if its single parameter is HumanBodyBones.
    void* HumanBoneMethod(const char* name)
    {
        mono::Method* method = mono::FindMethod(g_classes[kActiveRaggy], name, 1);
        char type[128] = "";
        if (!method)
            logger::Warn("ActiveRaggy.%s not found", name);
        else if (!mono::ParamTypeName(method, 0, type, sizeof(type)) || strcmp(type, "UnityEngine.HumanBodyBones") != 0)
        {
            logger::Warn("ActiveRaggy.%s takes '%s', not HumanBodyBones; not used", name, type[0] ? type : "?");
            method = nullptr;
        }
        return method;
    }

    void ResolveHumanBones()
    {
        game::HumanBoneInfo s;
        s.animated = HumanBoneMethod("HumanBoneTransformAnimated");
        s.ragdoll = HumanBoneMethod("HumanBoneTransformRagdoll");
        s.found = s.animated && s.ragdoll;
        g_humanBones = s;

        if (s.found)
            logger::Info("box ESP: humanoid bone lookup found (ActiveRaggy.HumanBoneTransformAnimated/Ragdoll)");
        else
            logger::Warn("box ESP: humanoid bone lookup unavailable; boxes fit the 13 skeleton bones (no legs)");
    }

    game::TracerInfo g_tracers;

    void ResolveTracers(mono::Image* image)
    {
        game::TracerInfo s;
        mono::Class* projectile = mono::FindClass(image, "", "Projectile");
        mono::Method* hit = projectile ? mono::FindMethod(projectile, "Hit", 3) : nullptr;

        // The detour reads RaycastHit.point from the second argument, so check that's what it is.
        char ray[128] = "", raycastHit[128] = "";
        const bool typesOk = hit && mono::ParamTypeName(hit, 0, ray, sizeof(ray)) && strcmp(ray, "UnityEngine.Ray") == 0
                          && mono::ParamTypeName(hit, 1, raycastHit, sizeof(raycastHit))
                          && strcmp(raycastHit, "UnityEngine.RaycastHit") == 0;
        if (!hit)
            logger::Warn("Projectile.Hit not found; tracers end at the bullet's last position");
        else if (!typesOk)
            logger::Warn("Projectile.Hit takes (%s, %s), not (Ray, RaycastHit); not hooked", ray, raycastHit);
        s.projectileHit = typesOk ? mono::CompileMethod(hit) : nullptr;

        mono::Image* core = mono::LoadedImage("UnityEngine.CoreModule");
        mono::Class* behaviour = mono::FindClass(core, "UnityEngine", "Behaviour");
        s.isActiveAndEnabled = mono::FindMethod(behaviour, "get_isActiveAndEnabled", 0);

        s.found = s.isActiveAndEnabled && mono::HandlesAvailable() && g_unity.componentGetTransform
               && g_unity.transformGetPosition && g_unity.transformGetForward;
        g_tracers = s;

        if (s.found)
            logger::Info("tracers: Projectile.Hit %p, Behaviour.isActiveAndEnabled found", s.projectileHit);
        else
            logger::Error("tracers unavailable: isActiveAndEnabled %p, GC handles %d, Unity transform methods %d",
                          s.isActiveAndEnabled, mono::HandlesAvailable() ? 1 : 0,
                          (g_unity.componentGetTransform && g_unity.transformGetPosition && g_unity.transformGetForward) ? 1 : 0);
    }

    // ActorManager.instance lives at staticData + instanceOffset.
    uintptr_t g_actorManagerStatics = 0;
    uint32_t  g_instanceOffset = 0;

    void ResolveActorManagerInstance()
    {
        mono::Class* klass = g_classes[kActorManager];
        mono::Field* field = mono::FindField(klass, "instance");
        if (!field || !mono::FieldIsStatic(field))
        {
            logger::Error("ActorManager.instance not found");
            return;
        }

        g_actorManagerStatics = reinterpret_cast<uintptr_t>(mono::StaticData(klass));
        g_instanceOffset = mono::FieldOffset(field);
        g_status.instanceFieldFound = g_actorManagerStatics != 0;

        logger::Info("ActorManager.instance: statics %p + 0x%X", reinterpret_cast<void*>(g_actorManagerStatics), g_instanceOffset);
    }
}

namespace game
{
    void ResolveSchema(const wchar_t* dumpPath)
    {
        g_status = {};
        g_status.classesExpected = kClassCount;
        g_status.offsetsExpected = static_cast<int>(std::size(kExpected));

        mono::Image* image = mono::LoadedImage(kAssembly);
        if (!image)
        {
            logger::Error("%s is not loaded", kAssembly);
            return;
        }
        g_status.monoReady = true;

        for (int i = 0; i < kClassCount; ++i)
        {
            g_classes[i] = mono::FindClass(image, "", kClassNames[i]);
            if (g_classes[i])
                ++g_status.classesFound;
            else
                logger::Error("class %s not found", kClassNames[i]);
        }

        FILE* out = nullptr;
        if (_wfopen_s(&out, dumpPath, L"w") != 0)
        {
            out = nullptr;
            logger::Warn("couldn't write the field dump to %ls", dumpPath);
        }

        if (out)
            fprintf(out, "RavenField Internal - Mono field dump (Assembly-CSharp)\n\n"
                         "== EA40 offset check (from the external trainer) ==\n");

        for (const Expected& e : kExpected)
        {
            mono::Class* klass = g_classes[e.cls];
            mono::Field* field = klass ? mono::FieldAtOffset(klass, e.offset) : nullptr;

            char type[160] = "";
            if (field)
            {
                mono::FieldTypeName(field, type, sizeof(type));
                ++g_status.offsetsMatched;
            }

            if (out)
                fprintf(out, "%-22s +0x%-4X %-30s -> %s %s\n", kClassNames[e.cls], e.offset, e.meaning,
                        field ? mono::FieldName(field) : "NO FIELD HERE (layout changed?)", type);
        }

        if (out)
        {
            fputs("\n== Full field lists ==\n\n", out);
            for (mono::Class* klass : g_classes)
                mono::DumpClass(klass, out);
            fclose(out);
            logger::Info("field dump written to %ls", dumpPath);
        }

        logger::Info("schema: %d/%d classes, %d/%d EA40 offsets still hold a field",
                     g_status.classesFound, g_status.classesExpected,
                     g_status.offsetsMatched, g_status.offsetsExpected);

        if (g_classes[kActorManager])
            ResolveActorManagerInstance();

        if (g_status.classesFound == kClassCount)
        {
            ResolveOffsets();
            ResolveLateUpdate();
            ResolveUnityMethods();
            ResolveSilentAim();
            ResolveFlop();
            ResolveHumanBones();
            ResolveTracers(image);
            LocateDamageFlinch();
            if (g_lateUpdate)
                LocateHipPitch(g_lateUpdate);
        }
    }

    const SchemaStatus& Status() { return g_status; }
    const Offsets& Fields() { return g_offsets; }
    void* PlayerFpParentLateUpdate() { return g_lateUpdate; }
    const UnityMethods& Unity() { return g_unity; }
    CodePatches& Patches() { return g_patches; }
    const SilentAimInfo& SilentAim() { return g_silentAim; }
    const FlopInfo& Flop() { return g_flop; }
    const HumanBoneInfo& HumanBones() { return g_humanBones; }
    const TracerInfo& Tracers() { return g_tracers; }

    uintptr_t PlayerActor()
    {
        const uintptr_t manager = ActorManagerInstance();
        uintptr_t player = 0;
        if (!manager || !g_offsets.ok || !mem::SafeRead(manager + g_offsets.actorManagerPlayer, player))
            return 0;
        return player;
    }

    uintptr_t ActorManagerInstance()
    {
        uintptr_t instance = 0;
        if (!g_actorManagerStatics || !mem::SafeRead(g_actorManagerStatics + g_instanceOffset, instance))
            return 0;
        return instance;
    }
}
