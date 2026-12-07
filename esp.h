#pragma once
#include <cstdint>

// Bot dot ESP and aim assist. Collect runs on the main thread (from the tick) and asks Unity itself
// for each enemy head's world and screen position; Draw/Aim run in Present and only use that snapshot.
namespace esp
{
    void Collect(uintptr_t playerActor);   // main thread
    void Draw();                           // render thread
    void Aim();                            // render thread: moves the mouse while Left Alt is held

    // How much bigger the overlay's pixels are than the game's render (1 windowed; >1 when Unity
    // stretches a lower resolution to fill the screen). Used to scale the menu to match.
    float UiScale();
}
