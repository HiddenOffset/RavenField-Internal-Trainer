// dllmain.cpp : entry point and lifecycle (attach -> hook -> run -> safe unload).
#include "pch.h"
#include "config.h"
#include "log.h"
#include "hooks.h"
#include "render.h"
#include "restore.h"
#include "gamestate.h"

GameState gameState;

namespace
{
    HMODULE g_module = nullptr;

    BOOL CALLBACK FindGameWindow(HWND handle, LPARAM lParam)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(handle, &pid);
        if (pid == GetCurrentProcessId() && GetWindow(handle, GW_OWNER) == nullptr && IsWindowVisible(handle))
        {
            *reinterpret_cast<HWND*>(lParam) = handle;
            return FALSE;
        }
        return TRUE;
    }

    // Waits for the game's main window, so injecting at launch works too.
    HWND WaitForGameWindow()
    {
        const ULONGLONG deadline = GetTickCount64() + config::kWindowWaitMs;
        while (GetTickCount64() < deadline)
        {
            HWND window = nullptr;
            EnumWindows(FindGameWindow, reinterpret_cast<LPARAM>(&window));
            if (window)
                return window;
            Sleep(100);
        }
        return nullptr;
    }

    bool GameIsForeground()
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        return pid == GetCurrentProcessId();
    }

    // Edge-triggered key press: true once per physical press, only while the game is focused.
    // (GetAsyncKeyState's low bit is shared by every caller in the process, so it's unreliable.)
    bool KeyPressed(int vk, bool& wasDown)
    {
        const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        const bool pressed = down && !wasDown;
        wasDown = down;
        return pressed && GameIsForeground();
    }

    // D7: restore values, unhook, wait until no thread is inside our code, then free.
    // Returns false if it isn't safe to free the DLL.
    bool Unload()
    {
        logger::Info("unloading...");

        // TODO(Phase 3): run RestoreAll on the main-thread tick instead, so writes stay on Unity's thread.
        restore::RestoreAll();

        render::RestoreWndProc();
        hooks::DisableAll();

        if (!hooks::WaitForCallsToDrain(config::kDrainTimeoutMs))
        {
            logger::Error("a hook call didn't return; staying loaded to avoid crashing the game");
            return false;
        }
        Sleep(config::kSettleMs);

        render::Shutdown();
        hooks::Shutdown();

        logger::Info("unloaded cleanly");
        return true;
    }

    DWORD WINAPI MainThread(LPVOID)
    {
        logger::Init();
        logger::Info("RavenField Internal %s attached (pid %lu, module %p)",
                     config::kVersion, GetCurrentProcessId(), g_module);

        bool safeToFree = true;

        if (!WaitForGameWindow())
        {
            logger::Error("game window not found within %lu ms", config::kWindowWaitMs);
        }
        else if (!hooks::Init() || !render::InstallHooks() || !hooks::EnableAll())
        {
            logger::Error("hook setup failed; unloading");
            safeToFree = Unload();
        }
        else
        {
            logger::Info("hooks enabled. INSERT = menu, END = unload");

            bool menuWasDown = false;
            bool unloadWasDown = false;
            while (true)
            {
                if (KeyPressed(config::kUnloadKey, unloadWasDown))
                    break;
                if (KeyPressed(config::kMenuKey, menuWasDown))
                    gameState.menuOpen = !gameState.menuOpen;

                Sleep(10);
            }

            safeToFree = Unload();
        }

        if (!safeToFree)
        {
            // Leaving the module mapped is better than freeing it under a running call.
            return 0;
        }

        logger::Shutdown();
        FreeLibraryAndExitThread(g_module, 0);
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_module = module;
        DisableThreadLibraryCalls(module);
        if (HANDLE thread = CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr))
            CloseHandle(thread);
    }
    return TRUE;
}
