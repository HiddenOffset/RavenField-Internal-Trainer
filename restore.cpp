#include "pch.h"
#include "restore.h"
#include "log.h"
#include <mutex>
#include <string>

namespace
{
    struct Entry
    {
        std::string name;
        std::function<void()> undo;
    };

    std::mutex g_mutex;
    std::vector<Entry> g_entries;

    void InvokeUndo(const std::function<void()>& undo)
    {
        undo();
    }

    // SEH can't live in a function that needs C++ unwinding, so the guarded call is separate.
    bool InvokeGuarded(const std::function<void()>* undo)
    {
        __try
        {
            InvokeUndo(*undo);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }
}

namespace restore
{
    void Register(const char* name, std::function<void()> undo)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_entries.push_back({ name, std::move(undo) });
    }

    void RestoreAll()
    {
        std::vector<Entry> entries;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            entries.swap(g_entries);
        }

        for (auto it = entries.rbegin(); it != entries.rend(); ++it)
        {
            // __except also catches C++ exceptions thrown by the undo.
            if (InvokeGuarded(&it->undo))
                logger::Info("restored %s", it->name.c_str());
            else
                logger::Error("restoring %s faulted", it->name.c_str());
        }
    }
}
