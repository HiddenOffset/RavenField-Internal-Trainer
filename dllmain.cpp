// dllmain.cpp : Defines the entry point for the DLL application.
#include "pch.h"
#include <windows.h>
#include <d3d11.h>
#include "../../libraries/include/MinHook.h"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "mem.h"
#include "offsets.h"
#include "gamestate.h"
#include "gui.h"
#include "hacks.h"
#include <mutex>

// For linking
#pragma comment(lib, "d3d11.lib")

#ifdef _WIN64
#pragma comment(lib, "libMinHook.x64.lib")
#else
#pragma comment(lib, "libMinHook.x86.lib")
#endif

// Forward declare Win32 message handler
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
WNDPROC OriginalWndProc;

// Globals
std::mutex imgui_mutex; // <-- Add this thread lock
GameState gameState;

// DirectX globals
HWND window = NULL;
ID3D11Device* pDevice = NULL;
ID3D11DeviceContext* pContext = NULL;
ID3D11RenderTargetView* mainRenderTargetView = NULL;
bool init = false;

// Hook definitions
typedef HRESULT(__stdcall* Present_t)(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags);
Present_t Original_Present;

// Intercept window messages for ImGui input
LRESULT __stdcall WndProc(const HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    {
        // 1. Safely lock ImGui before sending inputs
        std::lock_guard<std::mutex> lock(imgui_mutex);
        
        if (init && ImGui::GetCurrentContext())
        {
            ImGui_ImplWin32_WndProcHandler(hWnd, uMsg, wParam, lParam);
        }
    }

    // 2. Block game from using mouse/keys if menu is open
    if (gameState.menuOpen) return true; // <-- Updated to use gameState

    return CallWindowProc(OriginalWndProc, hWnd, uMsg, wParam, lParam);
}

// Intercept DirectX 11 Present
HRESULT __stdcall Hooked_Present(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags)
{
    {
        // Safely lock ImGui before rendering the frame
        std::lock_guard<std::mutex> lock(imgui_mutex);

        if (!init)
        {
            if (SUCCEEDED(pSwapChain->GetDevice(__uuidof(ID3D11Device), (void**)&pDevice)))
            {
                pDevice->GetImmediateContext(&pContext);
                DXGI_SWAP_CHAIN_DESC sd;
                pSwapChain->GetDesc(&sd);
                window = sd.OutputWindow;
                
                ID3D11Texture2D* pBackBuffer;
                pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (LPVOID*)&pBackBuffer);
                pDevice->CreateRenderTargetView(pBackBuffer, NULL, &mainRenderTargetView);
                pBackBuffer->Release();

                OriginalWndProc = (WNDPROC)SetWindowLongPtr(window, GWLP_WNDPROC, (LONG_PTR)WndProc);

                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.ConfigFlags = ImGuiConfigFlags_NoMouseCursorChange;
                
                ImGui_ImplWin32_Init(window);
                ImGui_ImplDX11_Init(pDevice, pContext);
                
                init = true;
            }
        }

        if (init && ImGui::GetCurrentContext())
        {
            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();

            // <-- Replaced the old hardcoded ImGui with your external GUI function
            RenderGui(gameState); 

            ImGui::Render();
            pContext->OMSetRenderTargets(1, &mainRenderTargetView, NULL);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }
    } // <--- Lock automatically releases here, safely isolating Original_Present

    return Original_Present(pSwapChain, SyncInterval, Flags);
}

// Callback to locate the exact window belonging to our injected process
BOOL CALLBACK EnumWindowsCallback(HWND handle, LPARAM lParam)
{
    DWORD wndProcId;
    GetWindowThreadProcessId(handle, &wndProcId);

    if (GetCurrentProcessId() == wndProcId && GetWindow(handle, GW_OWNER) == 0 && IsWindowVisible(handle))
    {
        HWND* pWindow = (HWND*)lParam;
        *pWindow = handle;
        return FALSE;
    }
    return TRUE;
}

// Hack Thread where memory writing happens
DWORD WINAPI HackThread(HMODULE hModule)
{
    // 0. Locate the Process Window safely
    HWND gameWindow = NULL;
    EnumWindows(EnumWindowsCallback, (LPARAM)&gameWindow);

    if (gameWindow == NULL)
    {
        FreeLibraryAndExitThread(hModule, 0);
        return 0;
    }

    // 1. Hooking DirectX 11
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    DXGI_SWAP_CHAIN_DESC swapChainDesc;
    ZeroMemory(&swapChainDesc, sizeof(swapChainDesc));
    swapChainDesc.BufferCount = 1;
    swapChainDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.OutputWindow = gameWindow;
    swapChainDesc.SampleDesc.Count = 1;
    swapChainDesc.Windowed = TRUE;
    swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* dummySwapChain = nullptr;
    ID3D11Device* dummyDevice = nullptr;
    ID3D11DeviceContext* dummyContext = nullptr;

    if (FAILED(D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &featureLevel, 1,
        D3D11_SDK_VERSION, &swapChainDesc, &dummySwapChain, &dummyDevice, nullptr, &dummyContext)))
    {
        FreeLibraryAndExitThread(hModule, 0);
        return 0;
    }

    void** pVTable = *reinterpret_cast<void***>(dummySwapChain);
    void* presentAddress = pVTable[8];

    dummySwapChain->Release();
    dummyDevice->Release();
    dummyContext->Release();

    // 2. Setup MinHook
    MH_Initialize();
    MH_CreateHook(presentAddress, &Hooked_Present, reinterpret_cast<void**>(&Original_Present));
    MH_EnableHook(MH_ALL_HOOKS);

    // 3. Main Logic Loop
    uintptr_t unityPlayerBase = (uintptr_t)GetModuleHandle(L"UnityPlayer.dll");
    CachedAddresses cachedAddrs;

    while (true)
    {
        // Hotkey to close cheat
        if (GetAsyncKeyState(VK_END) & 1) break;

        // Hotkey to toggle menu visibility
        if (GetAsyncKeyState(VK_INSERT) & 1) gameState.menuOpen = !gameState.menuOpen;

        // Hotkey for Health
        if (GetAsyncKeyState(VK_NUMPAD1) & 1) gameState.health.enabled = !gameState.health.enabled;

        // Hotkey for Ammo
        if (GetAsyncKeyState(VK_NUMPAD2) & 1) gameState.ammo.enabled = !gameState.ammo.enabled;

        // Hotkey for Spread
        if (GetAsyncKeyState(VK_NUMPAD3) & 1) gameState.spread.enabled = !gameState.spread.enabled;

        // Hotkey for No Overheat
        if (GetAsyncKeyState(VK_NUMPAD4) & 1) gameState.overheat.enabled = !gameState.overheat.enabled;

        // Hotkey for No Fall
        if (GetAsyncKeyState(VK_NUMPAD5) & 1) gameState.noFall.enabled = !gameState.noFall.enabled;

		// Hotkey for Ignore Player
		if (GetAsyncKeyState(VK_NUMPAD6) & 1) gameState.ignorePlayer.enabled = !gameState.ignorePlayer.enabled;

        if (unityPlayerBase)
        {
            RefreshAddresses(unityPlayerBase, cachedAddrs);
            ApplyHacks(unityPlayerBase, gameState, cachedAddrs);
        }

        Sleep(10);
    }

    // 4. Cleanup & Unhook
    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
    
    // CRITICAL: Give the render thread time to finish the last Hooked_Present call!
    Sleep(150); 
    
    // Restore window procedure
    if (OriginalWndProc)
        SetWindowLongPtr(window, GWLP_WNDPROC, (LONG_PTR)OriginalWndProc);

    if (init)
    {
        std::lock_guard<std::mutex> lock(imgui_mutex); // Lock context before destroying
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        if (mainRenderTargetView) mainRenderTargetView->Release();
        if (pContext) pContext->Release();
        if (pDevice) pDevice->Release();
    }

    FreeLibraryAndExitThread(hModule, 0);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
    if (ul_reason_for_call == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        CloseHandle(CreateThread(NULL, 0, (LPTHREAD_START_ROUTINE)HackThread, hModule, 0, nullptr));
    }
    return TRUE;
}

