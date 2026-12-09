// dllmain.cpp : entry point and lifecycle (attach -> hook -> run -> safe unload).
#include "pch.h"
#include "config.h"
#include "log.h"
#include "hooks.h"
#include "render.h"
#include "restore.h"
#include "gamestate.h"
#include "mono.h"
#include "game.h"
#include "tick.h"
#include "features.h"
#include "silentaim.h"
#include "tracers.h"
#include <string>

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

    // Output files (log, field dump) go next to the DLL (x64\Release, which git ignores).
    std::wstring ModuleDirFile(const wchar_t* fileName)
    {
        wchar_t path[MAX_PATH]{};
        GetModuleFileNameW(g_module, path, MAX_PATH);
        std::wstring dir(path);
        dir.erase(dir.find_last_of(L"\\/") + 1);
        return dir + fileName;
    }

    // Phase 2: look up the game's classes through Mono. The thread is attached only for the
    // duration of the lookups.
    void ResolveGameSchema()
    {
        if (!mono::Init())
            return;

        mono::ThreadScope scope;
        if (!scope)
            return;

        game::ResolveSchema(ModuleDirFile(L"mono_dump.txt").c_str());
    }

    // D7: restore values, unhook, wait until no thread is inside our code, then free.
    // Returns false if it isn't safe to free the DLL.
    bool Unload()
    {
        logger::Info("unloading...");

        // Restore on Unity's main thread (D5). The tick only runs while the player is spawned, so if
        // none comes along (dead, menu), restore from here instead: nothing else is writing then.
        if (tick::RunOnMainThreadAndWait([] { restore::RestoreAll(); }, config::kMainThreadWaitMs))
            logger::Info("restored on the main thread");
        else
        {
            logger::Info("no main-thread tick; restoring from the control thread");
            restore::RestoreAll();
        }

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
        logger::Init(ModuleDirFile(L"trainer.log").c_str());
        logger::Info("RavenField Internal %s attached (pid %lu, module %p)",
                     config::kVersion, GetCurrentProcessId(), g_module);

        bool safeToFree = true;

        settings::Load(ModuleDirFile(L"trainer.ini").c_str());
        restore::Register("features", [] { features::RestoreAll(); });
        restore::Register("tracers", [] { tracers::ReleaseAll(); });

        const bool windowFound = WaitForGameWindow() != nullptr;
        if (windowFound)
            ResolveGameSchema();   // before hooks: the menu only ever reads the finished status

        if (!windowFound)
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
            // The menu still works without the tick, so a missing LateUpdate isn't fatal.
            // It's enabled separately so a failure here can't undo the render hooks.
            if (tick::InstallHook(game::PlayerFpParentLateUpdate()))
                hooks::EnableAll();
            if (silentaim::InstallHook())
                hooks::EnableAll();
            if (tracers::InstallHook())
                hooks::EnableAll();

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

        settings::Save();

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
