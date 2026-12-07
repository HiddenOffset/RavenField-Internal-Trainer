#pragma once

// Phase 4 features. Everything here runs on the main thread (from the LateUpdate tick).
namespace features
{
    // Applies every enabled feature for this frame. `fpParent` is the PlayerFpParent being updated.
    void Tick(void* fpParent);

    // Puts back every value a feature changed (persistent settings like isInvulnerable, maxBalance,
    // speedMultiplier, the cursor overrides). Registered with restore:: for unload.
    void RestoreAll();
}
