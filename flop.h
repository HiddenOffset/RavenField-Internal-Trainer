#pragma once
#include <cstdint>

// Flop: one press knocks every living enemy over into a ragdoll. Enemies in a vehicle seat are pulled
// out of it first, then knocked over. The menu only asks for it (gameState.flopRequested); the work
// happens on the main thread in the next tick, through the game's own Actor methods (game::Flop()).
namespace flop
{
    // Main thread only. Does nothing unless a flop was requested.
    void Tick(uintptr_t player);

    // What the last flop did, for the menu.
    struct Result
    {
        int flopped = 0;        // enemies knocked over
        int unseated = 0;       // of those, pulled out of a vehicle seat first
        int failed = 0;         // calls the game rejected (threw)
        bool done = false;      // at least one flop has run
    };
    Result LastResult();
}
