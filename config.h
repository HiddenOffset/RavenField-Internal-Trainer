#pragma once
#include <windows.h>

// Build-wide settings for the internal trainer.
namespace config
{
    // Hotkeys (D9: keep the old INSERT / END layout; feature numpad keys arrive in Phase 4).
    constexpr int kMenuKey   = VK_INSERT;
    constexpr int kUnloadKey = VK_END;

    // Debug log console. Only events are logged (attach, hooks, unload), never per-frame spam.
    constexpr bool kEnableConsole = true;

    // How long to wait for the game window after injection (covers injecting at launch).
    constexpr DWORD kWindowWaitMs = 30000;

    // Unload (D7): after hooks are disabled, wait this long for in-flight hook calls to return.
    // If they don't, the DLL stays loaded instead of being freed under a running call.
    constexpr DWORD kDrainTimeoutMs = 3000;

    // How long unload waits for a main-thread tick to run the restore before doing it itself.
    constexpr DWORD kMainThreadWaitMs = 1000;

    // Extra settle time after the drain, so a thread returning out of a detour is past our code.
    constexpr DWORD kSettleMs = 100;

    constexpr const char* kVersion = "2.0-dev";
}
