#pragma once
#include <cstdint>

// Ravenfield's managed classes, looked up through Mono (Phase 2).
namespace game
{
    struct SchemaStatus
    {
        bool monoReady = false;
        int  classesFound = 0;
        int  classesExpected = 0;
        int  offsetsMatched = 0;    // EA40 offsets from the external trainer that still hold a field
        int  offsetsExpected = 0;
        bool instanceFieldFound = false;
    };

    // Looks up the classes and fields, checks them against the known EA40 layout, and writes a
    // full field dump to `dumpPath`. Must run on a thread attached to Mono (mono::ThreadScope).
    // Call before the render hooks are enabled: the status is read-only afterwards.
    void ResolveSchema(const wchar_t* dumpPath);

    const SchemaStatus& Status();

    // ActorManager.instance, read fresh each call (null on the main menu / between matches).
    // Plain guarded memory read: safe from any thread.
    uintptr_t ActorManagerInstance();
}
