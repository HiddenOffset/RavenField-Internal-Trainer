#pragma once
#include <functional>

// Every change a feature makes to game memory registers how to undo it here.
// On unload (D7) everything is restored in reverse order before the DLL is freed,
// so nothing (health at 9999, patched code bytes, ...) is left behind.
namespace restore
{
    void Register(const char* name, std::function<void()> undo);

    // Runs every registered undo, newest first, then clears the list. A fault in one undo
    // (access violation or C++ exception) is logged and does not stop the others.
    void RestoreAll();
}
