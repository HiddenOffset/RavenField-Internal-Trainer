#pragma once
#include <windows.h>

// Thin wrapper over MinHook that also tracks how many threads are currently inside one of our
// detours. Unload uses that count so the DLL is never freed while game code is running our code.
namespace hooks
{
    bool Init();

    // Creates (but does not enable) a hook. `original` receives the trampoline to call the original.
    bool Create(const char* name, void* target, void* detour, void** original);

    bool EnableAll();
    void DisableAll();

    // Waits until no thread is inside a detour. Returns false on timeout.
    bool WaitForCallsToDrain(DWORD timeoutMs);

    // Removes all hooks and frees MinHook's trampolines. Only call after a successful drain.
    void Shutdown();

    // Put one of these at the top of every detour (and our WndProc). It must stay alive across the
    // call to the original function, because the return address points back into our module.
    struct CallGuard
    {
        CallGuard();
        ~CallGuard();
        CallGuard(const CallGuard&) = delete;
        CallGuard& operator=(const CallGuard&) = delete;
    };
}
