#include "pch.h"
#include "tracers.h"
#include "game.h"
#include "gamestate.h"
#include "silentaim.h"
#include "esp.h"
#include "tick.h"
#include "hooks.h"
#include "mono.h"
#include "mem.h"
#include "log.h"
#include "imgui.h"
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>

namespace
{
    struct Vector3 { float x, y, z; };

    Vector3 operator-(Vector3 a, Vector3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
    Vector3 operator+(Vector3 a, Vector3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
    Vector3 operator*(Vector3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
    float Dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

    constexpr size_t    kMaxTracers = 128;          // oldest dropped past this (miniguns)
    constexpr size_t    kMaxPathPoints = 512;       // per bullet; a long flight just stops adding points
    constexpr ULONGLONG kMaxFlightMs = 10000;       // a bullet still "flying" after this is treated as landed
    constexpr float     kMinFadeSeconds = 1.0f;     // after landing a tracer fades out over gameState.tracerFade
    constexpr float     kMaxFadeSeconds = 3.0f;     // seconds (the menu slider), then it's gone
    constexpr ULONGLONG kMaxSnapshotAgeMs = 200;    // render thread ignores an older projection (tick paused)
    constexpr float     kMinStepMeters = 0.05f;     // path points closer than this aren't added
    constexpr float     kNearPlane = 0.05f;         // segments are clipped this far in front of the camera

    // Projectile.Hit(Ray, RaycastHit, ref bool): Mono on x64 Windows passes each struct as a pointer
    // to a copy (as with SpawnProjectile's Vector3s). rcx = this, rdx = &ray, r8 = &hit, r9 = &bool.
    // The HitType result comes back in rax untouched.
    using Hit_t = uint64_t(*)(void* self, void* ray, void* hit, void* flag);
    Hit_t g_originalHit = nullptr;

    std::atomic<bool> g_hookInstalled{ false };
    std::atomic<bool> g_faulted{ false };
    std::atomic<bool> g_stopped{ false };   // set on unload: nothing new is tracked

    struct Tracer
    {
        uintptr_t projectile = 0;
        uint32_t  handle = 0;            // GC handle while flying; 0 once landed
        std::vector<Vector3> path;
        bool      landed = false;
        ULONGLONG spawnedAt = 0, landedAt = 0;
    };

    // Written on the main thread (spawn, hit, tick); the lock is for unload, which may release from
    // the control thread while the game is still firing.
    std::mutex g_tracerMutex;
    std::vector<Tracer> g_tracers;

    // One projected segment, Unity screen space (y up).
    struct Segment
    {
        float ax, ay, bx, by;
        float alpha;
    };
    std::mutex g_drawMutex;
    std::vector<Segment> g_segments;
    ULONGLONG g_collectedAt = 0;

    template <typename T>
    bool InvokeValue(void* method, void* object, void** params, T& out)
    {
        void* result = nullptr;
        return method && mono::Invoke(method, object, params, &result) && mono::ReadResult(result, out);
    }

    // The bullet's world position (Component.transform.position).
    bool Position(uintptr_t projectile, Vector3& out)
    {
        const game::UnityMethods& unity = game::Unity();
        void* transform = nullptr;
        return mono::Invoke(unity.componentGetTransform, reinterpret_cast<void*>(projectile), nullptr, &transform)
            && transform && InvokeValue(unity.transformGetPosition, transform, nullptr, out);
    }

    // Still flying: the game turns a bullet off when it returns it to its pool after landing.
    bool Flying(uintptr_t projectile)
    {
        bool active = false;
        return InvokeValue(game::Tracers().isActiveAndEnabled, reinterpret_cast<void*>(projectile), nullptr, active)
            && active;
    }

    void Land(Tracer& tracer, ULONGLONG now)
    {
        mono::FreeHandle(tracer.handle);
        tracer.handle = 0;
        tracer.projectile = 0;
        tracer.landed = true;
        tracer.landedAt = now;
    }

    void AddPoint(Tracer& tracer, Vector3 point)
    {
        if (tracer.path.size() >= kMaxPathPoints)
            return;
        if (!tracer.path.empty())
        {
            const Vector3 step = point - tracer.path.back();
            if (Dot(step, step) < kMinStepMeters * kMinStepMeters)
                return;
        }
        tracer.path.push_back(point);
    }

    Tracer* FlyingTracer(uintptr_t projectile)
    {
        for (Tracer& tracer : g_tracers)
            if (!tracer.landed && tracer.projectile == projectile)
                return &tracer;
        return nullptr;
    }

    void Spawn(void* weapon, void* muzzle, void* projectile)
    {
        if (!gameState.tracers || g_stopped.load(std::memory_order_acquire) || !projectile || !game::Tracers().found)
            return;

        // Only your own bullets.
        uintptr_t user = 0;
        const uintptr_t player = game::PlayerActor();
        if (!player || !mem::SafeRead(reinterpret_cast<uintptr_t>(weapon) + game::SilentAim().weaponUser, user)
            || user != player)
            return;

        Vector3 start{};
        if (!mem::SafeRead(reinterpret_cast<uintptr_t>(muzzle), start))
            return;

        const ULONGLONG now = GetTickCount64();
        const uintptr_t object = reinterpret_cast<uintptr_t>(projectile);
        std::lock_guard<std::mutex> lock(g_tracerMutex);

        // A pooled bullet fired again: whatever it was doing before is over.
        if (Tracer* old = FlyingTracer(object))
            Land(*old, now);
        if (g_tracers.size() >= kMaxTracers)
        {
            mono::FreeHandle(g_tracers.front().handle);
            g_tracers.erase(g_tracers.begin());
        }

        Tracer tracer;
        tracer.handle = mono::NewHandle(projectile);
        if (!tracer.handle)
            return;
        tracer.projectile = object;
        tracer.spawnedAt = now;
        tracer.path.push_back(start);
        g_tracers.push_back(std::move(tracer));
    }

    void OnHit(void* self, void* hitArg)
    {
        if (!hitArg || g_stopped.load(std::memory_order_acquire))
            return;
        std::lock_guard<std::mutex> lock(g_tracerMutex);
        Tracer* tracer = FlyingTracer(reinterpret_cast<uintptr_t>(self));
        Vector3 point{};   // RaycastHit.point is its first field
        if (tracer && mem::SafeRead(reinterpret_cast<uintptr_t>(hitArg), point))
            AddPoint(*tracer, point);
    }

    // Clips a segment to the part in front of the camera. False if none of it is.
    bool ClipToCamera(Vector3& a, Vector3& b, Vector3 cameraPos, Vector3 forward)
    {
        const float da = Dot(a - cameraPos, forward);
        const float db = Dot(b - cameraPos, forward);
        if (da < kNearPlane && db < kNearPlane)
            return false;
        if (da < kNearPlane)
            a = a + (b - a) * ((kNearPlane - da) / (db - da));
        else if (db < kNearPlane)
            b = b + (a - b) * ((kNearPlane - db) / (da - db));
        return true;
    }

    bool ScreenPoint(void* camera, Vector3 world, Vector3& out)
    {
        void* params[] = { &world };
        return InvokeValue(game::Unity().cameraWorldToScreen, camera, params, out);
    }

    void CollectTracers()
    {
        const ULONGLONG now = GetTickCount64();
        float fadeSeconds = gameState.tracerFade;
        fadeSeconds = fadeSeconds < kMinFadeSeconds ? kMinFadeSeconds : fadeSeconds > kMaxFadeSeconds ? kMaxFadeSeconds : fadeSeconds;
        const ULONGLONG fadeMs = static_cast<ULONGLONG>(fadeSeconds * 1000.0f);
        std::vector<Segment> segments;
        {
            std::lock_guard<std::mutex> lock(g_tracerMutex);

            if (!gameState.tracers)
            {
                for (Tracer& tracer : g_tracers)
                    mono::FreeHandle(tracer.handle);
                g_tracers.clear();
            }

            // Follow the bullets still flying; the ones the game has put away have landed.
            for (Tracer& tracer : g_tracers)
            {
                if (tracer.landed)
                    continue;
                if (!Flying(tracer.projectile) || now - tracer.spawnedAt > kMaxFlightMs)
                {
                    Land(tracer, now);
                    continue;
                }
                Vector3 position{};
                if (Position(tracer.projectile, position))
                    AddPoint(tracer, position);
            }

            // Faded out: gone.
            for (auto it = g_tracers.begin(); it != g_tracers.end();)
                it = (it->landed && now - it->landedAt > fadeMs) ? g_tracers.erase(it) : std::next(it);

            // Project every path through the current camera.
            const game::UnityMethods& unity = game::Unity();
            void* camera = nullptr;
            void* cameraTransform = nullptr;
            Vector3 cameraPos{}, forward{};
            const bool haveCamera = !g_tracers.empty()
                && mono::Invoke(unity.cameraGetMain, nullptr, nullptr, &camera) && camera
                && mono::Invoke(unity.componentGetTransform, camera, nullptr, &cameraTransform) && cameraTransform
                && InvokeValue(unity.transformGetPosition, cameraTransform, nullptr, cameraPos)
                && InvokeValue(unity.transformGetForward, cameraTransform, nullptr, forward);

            for (const Tracer& tracer : g_tracers)
            {
                if (!haveCamera)
                    break;
                const float alpha = tracer.landed ? 1.0f - static_cast<float>(now - tracer.landedAt) / fadeMs : 1.0f;
                for (size_t i = 1; i < tracer.path.size(); ++i)
                {
                    Vector3 a = tracer.path[i - 1], b = tracer.path[i];
                    Vector3 sa{}, sb{};
                    if (ClipToCamera(a, b, cameraPos, forward) && ScreenPoint(camera, a, sa) && ScreenPoint(camera, b, sb))
                        segments.push_back({ sa.x, sa.y, sb.x, sb.y, alpha });
                }
            }
        }

        std::lock_guard<std::mutex> lock(g_drawMutex);
        g_segments.swap(segments);
        g_collectedAt = now;
    }

    // Our code must never take the game down: on a fault, tracers switch off and the shot goes on.
    // (No C++ objects in these, so __try is allowed.)
    bool GuardedSpawn(void* weapon, void* muzzle, void* projectile)
    {
        __try { Spawn(weapon, muzzle, projectile); return true; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    bool GuardedHit(void* self, void* hit)
    {
        __try { OnHit(self, hit); return true; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    bool GuardedCollect()
    {
        __try { CollectTracers(); return true; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    void Fault(const char* where)
    {
        if (!g_faulted.exchange(true))
            logger::Error("tracers faulted in %s; they're off until re-inject", where);
    }

    uint64_t HookedHit(void* self, void* ray, void* hit, void* flag)
    {
        hooks::CallGuard guard;
        const uint64_t result = g_originalHit(self, ray, hit, flag);
        if (gameState.tracers && !g_faulted.load(std::memory_order_acquire) && !GuardedHit(self, hit))
            Fault("Projectile.Hit");
        return result;
    }
}

namespace tracers
{
    bool InstallHook()
    {
        const game::TracerInfo& info = game::Tracers();
        if (!info.found || !info.projectileHit)
            return false;
        const bool ok = hooks::Create("Projectile.Hit", info.projectileHit, reinterpret_cast<void*>(&HookedHit),
                                      reinterpret_cast<void**>(&g_originalHit));
        g_hookInstalled.store(ok, std::memory_order_release);
        return ok;
    }

    bool Available() { return game::Tracers().found && silentaim::Installed(); }
    bool Faulted() { return g_faulted.load(std::memory_order_acquire); }

    void OnSpawn(void* weapon, void* muzzle, void* projectile)
    {
        if (gameState.tracers && !g_faulted.load(std::memory_order_acquire) && !GuardedSpawn(weapon, muzzle, projectile))
            Fault("Weapon.SpawnProjectile");
    }

    void Collect()
    {
        if (g_faulted.load(std::memory_order_acquire) || g_stopped.load(std::memory_order_acquire) || !Available())
            return;
        if (!GuardedCollect())
            Fault("the tick");
    }

    void Draw()
    {
        if (!gameState.tracers)
            return;

        std::vector<Segment> segments;
        {
            std::lock_guard<std::mutex> lock(g_drawMutex);
            if (GetTickCount64() - g_collectedAt > kMaxSnapshotAgeMs)
                return;
            segments = g_segments;
        }
        if (segments.empty())
            return;

        const esp::OverlayMap map = esp::CurrentOverlayMap();
        ImDrawList* draw = ImGui::GetBackgroundDrawList();
        const float thickness = 2.0f * map.scale;
        for (const Segment& s : segments)
        {
            ImVec2 a, b;
            map.Apply(s.ax, s.ay, a.x, a.y);
            map.Apply(s.bx, s.by, b.x, b.y);
            const int alpha = static_cast<int>(255.0f * (s.alpha < 0.0f ? 0.0f : s.alpha));
            draw->AddLine(a, b, IM_COL32(0, 0, 0, alpha / 2), thickness * 2.0f);
            draw->AddLine(a, b, IM_COL32(40, 140, 255, alpha), thickness);
        }
    }

    void ReleaseAll()
    {
        g_stopped.store(true, std::memory_order_release);

        // GC handles need a thread Mono knows: the main thread, or attach this one for the call.
        const bool mainThread = GetCurrentThreadId() == tick::GetSnapshot().mainThreadId;
        std::unique_ptr<mono::ThreadScope> scope;
        if (!mainThread)
            scope = std::make_unique<mono::ThreadScope>();

        std::lock_guard<std::mutex> lock(g_tracerMutex);
        size_t released = 0;
        for (Tracer& tracer : g_tracers)
        {
            if (tracer.handle)
            {
                mono::FreeHandle(tracer.handle);
                ++released;
            }
        }
        g_tracers.clear();
        if (released)
            logger::Info("restored: released %zu bullet tracer handle(s)", released);
    }
}
