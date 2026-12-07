#pragma once

// Silent aim: a detour on Weapon.SpawnProjectile, the call that creates each bullet with its final
// world-space direction and muzzle position (game::SilentAim()). For the player's bullets only, while
// the checkbox is on, the direction is replaced with one from the muzzle to the enemy head closest
// to the crosshair inside the aim FOV circle (with bullet drop and target movement compensated), and
// the weapon's spread is zeroed for that one bullet. The camera never moves.
namespace silentaim
{
    // Creates (does not enable) the hook. False if the method wasn't found or hooking failed.
    bool InstallHook();

    bool Installed();
    bool Faulted();   // our code crashed once and switched itself off
}
