#pragma once
#include <windows.h>
#include <cstdint>
#include <functional>

// Main-thread tick (D5): a detour on PlayerFpParent.LateUpdate. All game reads/writes happen here,
// on Unity's main thread, after the game's own LateUpdate has run for the frame.
// It only ticks while the local player's first-person view is active (in a match, alive).
namespace tick
{
    // Creates (does not enable) the hook. `lateUpdate` comes from game::PlayerFpParentLateUpdate().
    bool InstallHook(void* lateUpdate);

    // Whether InstallHook succeeded. Without it no feature can run.
    bool Installed();

    // Runs `task` on the main thread at the next tick and waits for it.
    // Returns false if no tick picked it up within `timeoutMs` (the task was then not run, and
    // won't be), so the caller can decide to run it some other way.
    bool RunOnMainThreadAndWait(std::function<void()> task, DWORD timeoutMs);

    // What the main thread saw on its last tick. Copied out, so it's safe to read from any thread.
    struct Snapshot
    {
        uint64_t frame = 0;          // ticks since inject
        DWORD    mainThreadId = 0;
        ULONGLONG tickTimeMs = 0;    // GetTickCount64() of the last tick
        bool     faulted = false;    // our tick code crashed once and has been switched off
        bool     hasPlayer = false;
        float    playerHealth = 0.0f;
        float    playerMaxHealth = 0.0f;
        bool     playerDead = false;
    };
    Snapshot GetSnapshot();
}
