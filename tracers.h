#pragma once
#include <cstdint>

// Bullet tracers: a blue line along the path of each bullet you fire, from the muzzle through every
// position the bullet has been (so bullet drop curves it) to where it lands, then it fades out.
//
// - Weapon.SpawnProjectile (the silent aim hook) hands every new bullet to OnSpawn; only the
//   player's own are tracked. Each one is held by a Mono GC handle while tracked.
// - A detour on Projectile.Hit adds the exact impact point (RaycastHit.point).
// - Collect (main-thread tick) adds the bullet's position each frame, notices it has landed when the
//   game puts it back in its pool (Behaviour.isActiveAndEnabled false), and projects the paths.
// - Draw (render thread) draws the last projection.
namespace tracers
{
    // Creates (does not enable) the Projectile.Hit hook. False if it wasn't found; tracers still work
    // then, they just end at the bullet's last position instead of the exact impact point.
    bool InstallHook();

    // Whether tracers can run at all (lookups found and the bullet hook installed).
    bool Available();
    bool Faulted();   // our code crashed once and switched tracers off

    // From the Weapon.SpawnProjectile detour, main thread, after the game created the bullet.
    void OnSpawn(void* weapon, void* muzzle, void* projectile);

    void Collect();   // main thread (tick)
    void Draw();      // render thread

    // Frees every GC handle. Registered with restore:: for unload.
    void ReleaseAll();
}
