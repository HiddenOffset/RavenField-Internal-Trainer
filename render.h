#pragma once
#include <windows.h>

// DX11 Present / ResizeBuffers hooks and the ImGui context (D1-A, D2-A, D3: DX11 only).
// Present only draws; game logic does not run here (D5: it moves to the main-thread hook in Phase 3).
namespace render
{
    // Finds Present/ResizeBuffers through a dummy swap chain and creates (does not enable) the hooks.
    bool InstallHooks();

    // Unload, step 1: put the game's original window procedure back.
    void RestoreWndProc();

    // Unload, step 2 (only after hooks are disabled and drained): shut down ImGui and release D3D objects.
    void Shutdown();
}
