#include "pch.h"
#include "gamestate.h"
#include "log.h"
#include <cstdio>
#include <cstdlib>
#include <string>

GameState gameState;

namespace
{
    std::wstring g_iniPath;
    constexpr const wchar_t* kSection = L"features";

    bool ReadBool(const wchar_t* key)
    {
        return GetPrivateProfileIntW(kSection, key, 0, g_iniPath.c_str()) != 0;
    }

    void WriteBool(const wchar_t* key, bool value)
    {
        WritePrivateProfileStringW(kSection, key, value ? L"1" : L"0", g_iniPath.c_str());
    }

    float ReadFloat(const wchar_t* key, float fallback)
    {
        wchar_t buffer[32]{};
        GetPrivateProfileStringW(kSection, key, L"", buffer, 32, g_iniPath.c_str());
        if (!buffer[0]) return fallback;
        return static_cast<float>(_wtof(buffer));
    }

    void WriteFloat(const wchar_t* key, float value)
    {
        wchar_t buffer[32]{};
        swprintf_s(buffer, L"%.2f", value);
        WritePrivateProfileStringW(kSection, key, buffer, g_iniPath.c_str());
    }
}

namespace settings
{
    void Load(const wchar_t* iniPath)
    {
        g_iniPath = iniPath;

        gameState.godMode         = ReadBool(L"godMode");
        gameState.noFall          = ReadBool(L"noFall");
        gameState.ignorePlayer    = ReadBool(L"ignorePlayer");
        gameState.infiniteAmmo    = ReadBool(L"infiniteAmmo");
        gameState.infiniteReserve = ReadBool(L"infiniteReserve");
        gameState.noSpread        = ReadBool(L"noSpread");
        gameState.noOverheat      = ReadBool(L"noOverheat");
        gameState.noRecoil        = ReadBool(L"noRecoil");
        gameState.noBob           = ReadBool(L"noBob");
        gameState.esp             = ReadBool(L"esp");
        gameState.skeleton        = ReadBool(L"skeleton");
        gameState.box             = ReadBool(L"box");
        gameState.tracers         = ReadBool(L"tracers");
        gameState.noDamageFlinch  = ReadBool(L"noDamageFlinch");
        gameState.visibleOnly     = ReadBool(L"visibleOnly");
        gameState.aimAssist       = ReadBool(L"aimAssist");

        gameState.silentAim       = ReadBool(L"silentAim");
        gameState.showFov         = ReadBool(L"showFov");

        float tracerFade = ReadFloat(L"tracerFade", 1.0f);
        if (tracerFade < 1.0f || tracerFade > 3.0f) tracerFade = 1.0f;
        gameState.tracerFade = tracerFade;

        float fov = ReadFloat(L"aimFov", 150.0f);
        if (fov < 20.0f || fov > 600.0f) fov = 150.0f;
        gameState.aimFov = fov;

        float speed = ReadFloat(L"speed", 1.0f);
        if (speed < 1.0f || speed > 10.0f) speed = 1.0f;
        gameState.speed = speed;

        logger::Info("settings loaded from %ls", iniPath);
    }

    void Save()
    {
        if (g_iniPath.empty()) return;

        WriteBool(L"godMode", gameState.godMode);
        WriteBool(L"noFall", gameState.noFall);
        WriteBool(L"ignorePlayer", gameState.ignorePlayer);
        WriteBool(L"infiniteAmmo", gameState.infiniteAmmo);
        WriteBool(L"infiniteReserve", gameState.infiniteReserve);
        WriteBool(L"noSpread", gameState.noSpread);
        WriteBool(L"noOverheat", gameState.noOverheat);
        WriteBool(L"noRecoil", gameState.noRecoil);
        WriteBool(L"noBob", gameState.noBob);
        WriteBool(L"esp", gameState.esp);
        WriteBool(L"skeleton", gameState.skeleton);
        WriteBool(L"box", gameState.box);
        WriteBool(L"tracers", gameState.tracers);
        WriteBool(L"noDamageFlinch", gameState.noDamageFlinch);
        WriteBool(L"visibleOnly", gameState.visibleOnly);
        WriteBool(L"aimAssist", gameState.aimAssist);
        WriteBool(L"silentAim", gameState.silentAim);
        WriteBool(L"showFov", gameState.showFov);
        WriteFloat(L"aimFov", gameState.aimFov);
        WriteFloat(L"tracerFade", gameState.tracerFade);
        WriteFloat(L"speed", gameState.speed);
    }
}
