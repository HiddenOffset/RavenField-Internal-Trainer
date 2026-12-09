#pragma once

// Debug log console. Init opens it (if config::kEnableConsole), Shutdown closes it.
// Safe to call Info/Warn/Error from any thread.
namespace logger
{
    // Also mirrors every line into `logFilePath` (overwritten each inject) if given.
    void Init(const wchar_t* logFilePath);
    void Shutdown();

    void Info(const char* fmt, ...);
    void Warn(const char* fmt, ...);
    void Error(const char* fmt, ...);
}
