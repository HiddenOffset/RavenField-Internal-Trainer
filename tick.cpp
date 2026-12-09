#include "pch.h"
#include "tick.h"
#include "hooks.h"
#include "game.h"
#include "features.h"
#include "esp.h"
#include "flop.h"
#include "tracers.h"
#include "mem.h"
#include "log.h"
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>

namespace
{
    // Mono JIT code on x64 Windows uses the normal x64 calling convention: `this` arrives in rcx.
    using LateUpdate_t = void(*)(void* self);
    LateUpdate_t g_originalLateUpdate = nullptr;

    // A queued main-thread task. `state` lets a waiter that times out take the task back safely.
    struct Task
    {
        enum State { Queued, Running, Done };
        std::function<void()> fn;
        std::atomic<int> state{ Queued };
    };

    std::mutex g_queueMutex;
    std::deque<std::shared_ptr<Task>> g_queue;

    std::mutex g_snapshotMutex;
    tick::Snapshot g_snapshot;

    uint64_t g_frame = 0;               // main thread only
    std::atomic<bool> g_faulted{ false };
    std::atomic<bool> g_installed{ false };

    // Marks the task done even if it faults, so a waiter never hangs. The project is built with /EHa,
    // so destructors run when a crash is caught by GuardedTick (and lock_guards unlock too).
    struct MarkDone
    {
        Task* task;
        ~MarkDone() { task->state.store(Task::Done, std::memory_order_release); }
    };

    void RunQueuedTasks()
    {
        for (;;)
        {
            std::shared_ptr<Task> task;
            {
                std::lock_guard<std::mutex> lock(g_queueMutex);
                if (g_queue.empty())
                    return;
                task = g_queue.front();
                g_queue.pop_front();
                task->state.store(Task::Running, std::memory_order_release);
            }
            MarkDone done{ task.get() };
            task->fn();
        }
    }

    // Reads what the menu's status section shows.
    void ReadPlayer(void* self, tick::Snapshot& snap)
    {
        const game::Offsets& f = game::Fields();
        if (!f.ok || !self)
            return;

        uintptr_t actor = 0;
        if (!mem::SafeRead(reinterpret_cast<uintptr_t>(self) + f.fpParentActor, actor) || !actor)
            return;

        snap.hasPlayer = mem::SafeRead(actor + f.actorHealth, snap.playerHealth)
                      && mem::SafeRead(actor + f.actorMaxHealth, snap.playerMaxHealth)
                      && mem::SafeRead(actor + f.actorDead, snap.playerDead);
    }

    // Everything our tick does, after the game's LateUpdate.
    void OurTick(void* self)
    {
        ++g_frame;
        RunQueuedTasks();

        tick::Snapshot snap;
        snap.frame = g_frame;
        snap.mainThreadId = GetCurrentThreadId();
        snap.tickTimeMs = GetTickCount64();
        features::Tick(self);
        flop::Tick(game::PlayerActor());
        esp::Collect(game::PlayerActor());
        tracers::Collect();
        ReadPlayer(self, snap);

        std::lock_guard<std::mutex> lock(g_snapshotMutex);
        g_snapshot = snap;
    }

    // A fault in our code must never take the game down: catch it, switch our tick off, keep going.
    // (No C++ objects in this function, so __try is allowed.)
    bool GuardedTick(void* self)
    {
        __try
        {
            OurTick(self);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    void HookedLateUpdate(void* self)
    {
        hooks::CallGuard guard;

        g_originalLateUpdate(self);

        if (!g_faulted.load(std::memory_order_acquire) && !GuardedTick(self))
        {
            g_faulted.store(true, std::memory_order_release);
            logger::Error("main-thread tick faulted; tick features are off until re-inject");
        }
    }
}

namespace tick
{
    bool InstallHook(void* lateUpdate)
    {
        if (!lateUpdate)
        {
            logger::Error("no LateUpdate address; main-thread tick unavailable");
            return false;
        }
        const bool ok = hooks::Create("PlayerFpParent.LateUpdate", lateUpdate,
                                      reinterpret_cast<void*>(&HookedLateUpdate),
                                      reinterpret_cast<void**>(&g_originalLateUpdate));
        g_installed.store(ok, std::memory_order_release);
        return ok;
    }

    bool Installed() { return g_installed.load(std::memory_order_acquire); }

    bool RunOnMainThreadAndWait(std::function<void()> fn, DWORD timeoutMs)
    {
        auto task = std::make_shared<Task>();
        task->fn = std::move(fn);
        {
            std::lock_guard<std::mutex> lock(g_queueMutex);
            g_queue.push_back(task);
        }

        const ULONGLONG deadline = GetTickCount64() + timeoutMs;
        while (task->state.load(std::memory_order_acquire) != Task::Done)
        {
            if (GetTickCount64() >= deadline)
            {
                // Take it back if no tick has started it yet. If one has, it's running right now:
                // wait for it to finish instead.
                std::lock_guard<std::mutex> lock(g_queueMutex);
                if (task->state.load(std::memory_order_acquire) == Task::Queued)
                {
                    for (auto it = g_queue.begin(); it != g_queue.end(); ++it)
                    {
                        if (*it == task)
                        {
                            g_queue.erase(it);
                            break;
                        }
                    }
                    return false;
                }
            }
            Sleep(1);
        }
        return true;
    }

    Snapshot GetSnapshot()
    {
        std::lock_guard<std::mutex> lock(g_snapshotMutex);
        Snapshot snap = g_snapshot;
        snap.faulted = g_faulted.load(std::memory_order_acquire);
        return snap;
    }
}
