#pragma once

// Debug log console. Init opens it (if config::kEnableConsole), Shutdown closes it.
// Safe to call Info/Warn/Error from any thread.
namespace logger
{
    void Init();
    void Shutdown();

    void Info(const char* fmt, ...);
    void Warn(const char* fmt, ...);
    void Error(const char* fmt, ...);
}
