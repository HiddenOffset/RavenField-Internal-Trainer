#include "pch.h"
#include "log.h"
#include "config.h"
#include <cstdarg>
#include <cstdio>
#include <initializer_list>
#include <mutex>

namespace
{
    std::mutex g_mutex;
    FILE* g_out = nullptr;
    FILE* g_file = nullptr;
    bool g_ownsConsole = false;

    // Ctrl+C / Ctrl+Break in a console attached to the game would terminate the game. Swallow them.
    BOOL WINAPI ConsoleCtrlHandler(DWORD type)
    {
        return type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT;
    }

    void Write(const char* level, const char* fmt, va_list args)
    {
        std::lock_guard<std::mutex> lock(g_mutex);

        SYSTEMTIME t;
        GetLocalTime(&t);
        for (FILE* out : { g_out, g_file })
        {
            if (!out) continue;
            va_list copy;
            va_copy(copy, args);
            fprintf(out, "[%02d:%02d:%02d.%03d] %s ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, level);
            vfprintf(out, fmt, copy);
            fputc('\n', out);
            fflush(out);
            va_end(copy);
        }
    }
}

namespace logger
{
    void Init(const wchar_t* logFilePath)
    {
        std::lock_guard<std::mutex> lock(g_mutex);

        if (logFilePath && !g_file && _wfopen_s(&g_file, logFilePath, L"w") != 0)
            g_file = nullptr;

        if (!config::kEnableConsole || g_out) return;

        g_ownsConsole = AllocConsole() != FALSE;
        if (freopen_s(&g_out, "CONOUT$", "w", stdout) != 0)
        {
            g_out = nullptr;
            return;
        }

        SetConsoleTitleA("RavenField Internal - log");
        SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);

        // Closing a console window kills the process it belongs to (the game).
        // Remove the close button so the console can only go away through unload.
        if (HWND console = GetConsoleWindow())
        {
            if (HMENU menu = GetSystemMenu(console, FALSE))
                DeleteMenu(menu, SC_CLOSE, MF_BYCOMMAND);
        }
    }

    void Shutdown()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_file)
        {
            fclose(g_file);
            g_file = nullptr;
        }
        if (!g_out) return;

        fclose(g_out);
        g_out = nullptr;
        SetConsoleCtrlHandler(ConsoleCtrlHandler, FALSE);
        if (g_ownsConsole)
            FreeConsole();
        g_ownsConsole = false;
    }

    void Info(const char* fmt, ...)
    {
        va_list args;
        va_start(args, fmt);
        Write("[info] ", fmt, args);
        va_end(args);
    }

    void Warn(const char* fmt, ...)
    {
        va_list args;
        va_start(args, fmt);
        Write("[warn] ", fmt, args);
        va_end(args);
    }

    void Error(const char* fmt, ...)
    {
        va_list args;
        va_start(args, fmt);
        Write("[error]", fmt, args);
        va_end(args);
    }
}
