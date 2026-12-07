#include "pch.h"
#include "hooks.h"
#include "log.h"
#include <MinHook.h>
#include <atomic>

namespace
{
    std::atomic<int> g_inFlight{ 0 };
    bool g_initialized = false;
}

namespace hooks
{
    CallGuard::CallGuard()  { g_inFlight.fetch_add(1, std::memory_order_acq_rel); }
    CallGuard::~CallGuard() { g_inFlight.fetch_sub(1, std::memory_order_acq_rel); }

    bool Init()
    {
        MH_STATUS status = MH_Initialize();
        if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED)
        {
            logger::Error("MinHook init failed: %s", MH_StatusToString(status));
            return false;
        }
        g_initialized = true;
        return true;
    }

    bool Create(const char* name, void* target, void* detour, void** original)
    {
        if (!target)
        {
            logger::Error("hook %s: target is null", name);
            return false;
        }

        MH_STATUS status = MH_CreateHook(target, detour, original);
        if (status != MH_OK)
        {
            logger::Error("hook %s at %p: %s", name, target, MH_StatusToString(status));
            return false;
        }
        logger::Info("hook %s created at %p", name, target);
        return true;
    }

    bool EnableAll()
    {
        MH_STATUS status = MH_EnableHook(MH_ALL_HOOKS);
        if (status != MH_OK)
        {
            logger::Error("enabling hooks failed: %s", MH_StatusToString(status));
            return false;
        }
        return true;
    }

    void DisableAll()
    {
        if (!g_initialized) return;
        MH_STATUS status = MH_DisableHook(MH_ALL_HOOKS);
        if (status != MH_OK)
            logger::Warn("disabling hooks: %s", MH_StatusToString(status));
    }

    bool WaitForCallsToDrain(DWORD timeoutMs)
    {
        const ULONGLONG deadline = GetTickCount64() + timeoutMs;
        while (g_inFlight.load(std::memory_order_acquire) > 0)
        {
            if (GetTickCount64() >= deadline)
            {
                logger::Warn("%d hook call(s) still running after %lu ms", g_inFlight.load(), timeoutMs);
                return false;
            }
            Sleep(5);
        }
        return true;
    }

    void Shutdown()
    {
        if (!g_initialized) return;
        MH_STATUS status = MH_Uninitialize();
        if (status != MH_OK)
            logger::Warn("MinHook uninit: %s", MH_StatusToString(status));
        g_initialized = false;
    }
}
