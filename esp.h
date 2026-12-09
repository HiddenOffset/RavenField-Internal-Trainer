#pragma once
#include <cstdint>

// Bot dot ESP and aim assist. Collect runs on the main thread (from the tick) and asks Unity itself
// for each enemy head's world and screen position; Draw/Aim run in Present and only use that snapshot.
namespace esp
{
    void Collect(uintptr_t playerActor);   // main thread
    void Draw();                           // render thread
    void Aim();                            // render thread: moves the mouse while Left Alt is held

    // An enemy head picked for silent aim.
    struct Target
    {
        uintptr_t actor = 0;
        uintptr_t head = 0;              // the head bone's Transform
        float x = 0, y = 0, z = 0;       // its world position at the last Collect
    };

    // Main thread only: the enemy head closest to the crosshair inside the aim FOV circle, from the
    // last Collect (respects Visible targets only). False if there's none.
    bool PickTarget(Target& out);

    // How much bigger the overlay's pixels are than the game's render (1 windowed; >1 when Unity
    // stretches a lower resolution to fill the screen). Used to scale the menu to match.
    float UiScale();

    // Unity screen pixels (y up from the bottom) -> overlay pixels, for anything else drawn over the
    // game (bullet tracers). Same mapping the dots use, so it holds in scaled fullscreen too.
    struct OverlayMap
    {
        float scale = 1.0f, offsetX = 0.0f, offsetY = 0.0f, gameHeight = 0.0f;

        void Apply(float x, float y, float& outX, float& outY) const
        {
            outX = offsetX + x * scale;
            outY = offsetY + (gameHeight - y) * scale;
        }
    };
    OverlayMap CurrentOverlayMap();   // render thread
}
