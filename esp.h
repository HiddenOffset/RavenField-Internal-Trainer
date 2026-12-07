#pragma once
#include <cstdint>

// Bot dot ESP. Collect runs on the main thread (from the tick) and asks Unity itself for each enemy
// head's world position and screen position; Draw runs in Present and only draws that snapshot.
namespace esp
{
    void Collect(uintptr_t playerActor);   // main thread
    void Draw();                           // render thread
}
