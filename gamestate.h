#pragma once
#include <atomic>

// User settings. The menu writes them on the render thread and the tick reads them on the main
// thread, so every field is atomic. Saved to trainer.ini next to the DLL on every change.
struct GameState
{
    std::atomic<bool> menuOpen{ true };

    // Player
    std::atomic<bool>  godMode{ false };        // Actor.isInvulnerable
    std::atomic<bool>  noFall{ false };         // Actor.balance / maxBalance
    std::atomic<bool>  ignorePlayer{ false };   // Actor.isIgnored
    std::atomic<float> speed{ 1.0f };           // Actor.speedMultiplier (1 = off)
    std::atomic<bool>  noDamageFlinch{ false }; // ReceivedDamage shake/kick thresholds

    // Weapon
    std::atomic<bool> infiniteAmmo{ false };    // Weapon.ammo
    std::atomic<bool> infiniteReserve{ false }; // Weapon.spareAmmo
    std::atomic<bool> noSpread{ false };        // Weapon.followupSpreadMagnitude
    std::atomic<bool> noOverheat{ false };      // Weapon.heat
    std::atomic<bool> noRecoil{ false };        // Weapon.Configuration kick values
    std::atomic<bool> noBob{ false };           // bob multipliers + centered aim (pitch tilt, look sway)

    // Aim / visual
    std::atomic<bool> esp{ false };             // dot on enemy heads
    std::atomic<bool> skeleton{ false };        // skeleton lines on enemies
    std::atomic<bool> box{ false };             // 2D box around each enemy's whole body (fits crouch / prone)
    std::atomic<bool> tracers{ false };         // blue line along each of your bullets' paths until it lands
    std::atomic<float> tracerFade{ 1.0f };      // seconds a landed tracer takes to fade out (1-3)
    std::atomic<bool> visibleOnly{ false };     // game's line-of-sight table: green/red, aim skips hidden
    std::atomic<bool> aimAssist{ false };       // pulls toward the nearest head while Left Alt is held
    std::atomic<bool>  silentAim{ false };      // redirects your bullets to the head nearest the crosshair in the FOV
    std::atomic<bool>  showFov{ false };        // draws the aim FOV circle
    std::atomic<float> aimFov{ 150.0f };        // aim FOV radius (aim assist + silent aim), in game render pixels

    // Fun (one-shot actions, not saved)
    std::atomic<bool>  flopRequested{ false };  // Flop button: the next tick knocks every enemy over
};

extern GameState gameState;

namespace settings
{
    // Loads trainer.ini (missing file = defaults) and remembers the path for Save.
    void Load(const wchar_t* iniPath);
    void Save();
}
