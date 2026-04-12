// dllmain.cpp : Defines the entry point for the DLL application.
#include "pch.h"
#include <windows.h>
#include <d3d11.h>
#include "../../libraries/include/MinHook.h"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "mem.h"

// For linking
#pragma comment(lib, "d3d11.lib")

// Important: Link your MinHook library (Update "libMinHook.x64.lib" path if not in the same dir)
#ifdef _WIN64
#pragma comment(lib, "libMinHook.x64.lib")
#else
#pragma comment(lib, "libMinHook.x86.lib")
#endif

// Forward declare Win32 message handler
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
WNDPROC OriginalWndProc;

// Globals
HWND window = NULL;
ID3D11Device* pDevice = NULL;
ID3D11DeviceContext* pContext = NULL;
ID3D11RenderTargetView* mainRenderTargetView = NULL;
bool init = false;

// Cheat Status
bool bAmmo = false;
bool wasAmmoOn = false;
int originalAmmo = -1;
bool bMenuOpen = true; // Toggle the menu itself

// Hook definitions
typedef HRESULT(__stdcall* Present_t)(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags);
Present_t Original_Present;

// Intercept window messages for ImGui input
LRESULT __stdcall WndProc(const HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    if (bMenuOpen && ImGui_ImplWin32_WndProcHandler(hWnd, uMsg, wParam, lParam))
        return true;

    return CallWindowProc(OriginalWndProc, hWnd, uMsg, wParam, lParam);
}

// Intercept DirectX 11 Present
HRESULT __stdcall Hooked_Present(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags)
{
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
        else
            return Original_Present(pSwapChain, SyncInterval, Flags);
    }

    // Start ImGui frame
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    // ====== DRAW YOUR GUI ======
    if (bMenuOpen)
    {
        ImGui::Begin("Ravenfield Internal Cheat", &bMenuOpen, ImGuiWindowFlags_AlwaysAutoResize);
        
        ImGui::Text("Press INSERT to toggle menu");
        ImGui::Separator();

        // Checkbox for Ammo hack
        if (ImGui::Checkbox("Infinite Ammo [NUMPAD 2]", &bAmmo))
        {
            // If we toggled it via mouse, the logic loop will catch `bAmmo` and handle it
        }

        ImGui::Separator();
        ImGui::TextColored(ImVec4(1, 0, 0, 1), "Press END to Eject");

        ImGui::End();
    }
    // ============================

    ImGui::Render();
    pContext->OMSetRenderTargets(1, &mainRenderTargetView, NULL);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    return Original_Present(pSwapChain, SyncInterval, Flags);
}

// Callback to locate the exact window belonging to our injected process
BOOL CALLBACK EnumWindowsCallback(HWND handle, LPARAM lParam)
{
    DWORD wndProcId;
    GetWindowThreadProcessId(handle, &wndProcId);

    // Filter to ensure we capture the main visible window of our current target process
    if (GetCurrentProcessId() == wndProcId && GetWindow(handle, GW_OWNER) == 0 && IsWindowVisible(handle))
    {
        HWND* pWindow = (HWND*)lParam;
        *pWindow = handle;
        return FALSE; // Return FALSE to stop enumerating once found
    }
    return TRUE; // Continue enumerating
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
    // To hook ID3D11, we create a dummy swapchain to get the virtual table address of 'Present' (Index 8)
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    DXGI_SWAP_CHAIN_DESC swapChainDesc;
    ZeroMemory(&swapChainDesc, sizeof(swapChainDesc));
    swapChainDesc.BufferCount = 1;
    swapChainDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.OutputWindow = gameWindow; // <-- Used resolved gameWindow instead of GetForegroundWindow()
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
        // Fail silently or handle error
        FreeLibraryAndExitThread(hModule, 0);
        return 0;
    }

    // 'Present' is at index 8 of the swapchain's virtual method table
    void** pVTable = *reinterpret_cast<void***>(dummySwapChain);
    void* presentAddress = pVTable[8];

    // Cleanup dummy device
    dummySwapChain->Release();
    dummyDevice->Release();
    dummyContext->Release();

    // 2. Setup MinHook
    MH_Initialize();
    MH_CreateHook(presentAddress, &Hooked_Present, reinterpret_cast<void**>(&Original_Present));
    MH_EnableHook(MH_ALL_HOOKS);

    // 3. Main Logic Loop
    uintptr_t unityPlayerBase = (uintptr_t)GetModuleHandle(L"UnityPlayer.dll");

    while (true)
    {
        // Hotkey to close cheat
        if (GetAsyncKeyState(VK_END) & 1) break;

        // Hotkey to toggle menu visibility
        if (GetAsyncKeyState(VK_INSERT) & 1) bMenuOpen = !bMenuOpen;

        // Hotkey for Ammo
        if (GetAsyncKeyState(VK_NUMPAD2) & 1) bAmmo = !bAmmo;

        // Ammo Memory Logic
        if (unityPlayerBase)
        {
            // This runs 100 times a second. It will be 0 in the menu, and valid in-game.
            uintptr_t ammoAddr = mem::findDMAAddy(unityPlayerBase + 0x01A6D6A0, { 0x128, 0x38, 0x60, 0x110, 0xA0, 0x14C });
            
            if (ammoAddr)
            {
                int* ammo = (int*)ammoAddr;
                if (bAmmo)
                {
                    if (!wasAmmoOn) 
                    { 
                        originalAmmo = *ammo; 
                        wasAmmoOn = true; 
                    }
                    *ammo = 999;
                }
                else
                {
                    if (wasAmmoOn) 
                    { 
                        if (originalAmmo != -1) *ammo = originalAmmo; 
                        wasAmmoOn = false; 
                    }
                }
            }
            else
            {
                // CRUCIAL ADDITION: 
                // We are in the menu (addr is 0). Reset the toggle state so next 
                // time we join a game, it gets a fresh 'originalAmmo' value.
                wasAmmoOn = false;
            }
        }
        Sleep(10);
    }

    // 4. Cleanup & Unhook
    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
    
    // Restore window procedure
    if (OriginalWndProc)
        SetWindowLongPtr(window, GWLP_WNDPROC, (LONG_PTR)OriginalWndProc);

    // Clean ImGui
    if (init)
    {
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

