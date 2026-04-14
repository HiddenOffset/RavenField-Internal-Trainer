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

bool bHealth = false;
bool wasHealthOn = false;
float originalHealth = -1.0f;

bool bSpread = false;
bool wasSpreadOn = false;

bool bOverheat = false;

bool bNoFall = false;
bool wasNoFallOn = false;

bool bNoBob = false;
bool wasNoBobOn = false;

bool bNoSway = false;
bool wasNoSwayOn = false;
// Add near other globals
int noSwayVariant = 0; // 0 = none, 1 = F0 7C 8E, 2 = 80 7B 8E E5

float speedMulti = 1.0f;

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

        // Checkbox for Health hack
        ImGui::Checkbox("Infinite Health [numpad 1]", &bHealth);

        // Checkbox for Ammo hack
        ImGui::Checkbox("Infinite Ammo [numpad 2]", &bAmmo);

        // Checkbox for Spread hack
        ImGui::Checkbox("Spread [numpad 3]", &bSpread);

        // Checkbox for No Overheat hack
        ImGui::Checkbox("No Overheat [numpad 4]", &bOverheat);

        // Checkbox for No Fall hack
        ImGui::Checkbox("No Fall [numpad 5]", &bNoFall);

        // Checkbox for No Bob hack
        ImGui::Checkbox("NoBob [numpad 6]", &bNoBob);
        ImGui::Checkbox("NoSway [numpad 7]", &bNoSway);

        ImGui::Text("Player Speed Multiplier");
        ImGui::SliderFloat("##speedslider", &speedMulti, 1.0f, 10.0f);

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

    while (true)
    {
        // Hotkey to close cheat
        if (GetAsyncKeyState(VK_END) & 1) break;

        // Hotkey to toggle menu visibility
        if (GetAsyncKeyState(VK_INSERT) & 1) bMenuOpen = !bMenuOpen;

        // Hotkey for Health
        if (GetAsyncKeyState(VK_NUMPAD1) & 1) bHealth = !bHealth;

        // Hotkey for Ammo
        if (GetAsyncKeyState(VK_NUMPAD2) & 1) bAmmo = !bAmmo;

        // Hotkey for Spread
        if (GetAsyncKeyState(VK_NUMPAD3) & 1) bSpread = !bSpread;

        // Hotkey for No Overheat
        if (GetAsyncKeyState(VK_NUMPAD4) & 1) bOverheat = !bOverheat;

        // Hotkey for No Fall
        if (GetAsyncKeyState(VK_NUMPAD5) & 1) bNoFall = !bNoFall;

        // Hotkey for No Bob
        if (GetAsyncKeyState(VK_NUMPAD6) & 1) bNoBob = !bNoBob;

        // Hotkey for No Sway
        if (GetAsyncKeyState(VK_NUMPAD7) & 1) bNoSway = !bNoSway;

        if (unityPlayerBase)
        {
            // Ammo Memory Logic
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
                    *ammo = 9999;
                }
                else if (wasAmmoOn) 
                { 
                    if (originalAmmo != -1) *ammo = originalAmmo; 
                    wasAmmoOn = false; 
                }
            }
            else
            {
                wasAmmoOn = false;
            }

            // Health Memory Logic
            uintptr_t healthAddr = mem::findDMAAddy(unityPlayerBase + 0x01A6D6A0, { 0x128, 0x38, 0x60, 0x110, 0x128 });
            if (healthAddr)
            {
                float* health = (float*)healthAddr;
                if (bHealth)
                {
                    if (!wasHealthOn)
                    {
                        originalHealth = *health;
                        wasHealthOn = true;
                    }
                    *health = 9999.0f;
                }
                else if (wasHealthOn)
                {
                    if (originalHealth != -1.0f) *health = originalHealth;
                    wasHealthOn = false;
                }
            }
            else
            {
                wasHealthOn = false;
            }

            // Spread Memory Logic
            uintptr_t spreadAddr = mem::findDMAAddy(unityPlayerBase + 0x01A6D6A0, { 0x128, 0x38, 0x60, 0x110, 0xA0, 0x1A0 });
            if (spreadAddr)
            {
                float* spread = (float*)spreadAddr;
                if (bSpread)
                {
                    if (!wasSpreadOn)
                    {
                        wasSpreadOn = true;
                    }
                    *spread = -10.0f;
                }
                else if (wasSpreadOn)
                {
                    *spread = 0.0f;
                    wasSpreadOn = false;
                }
            }
            else
            {
                wasSpreadOn = false;
            }

            // No Overheat Memory Logic
            uintptr_t overheatAddr = mem::findDMAAddy(unityPlayerBase + 0x01A6D6A0, { 0x128, 0x38, 0x60, 0x110, 0xA0, 0x1B4 });
            if (overheatAddr)
            {
                float* overheat = (float*)overheatAddr;
                if (bOverheat)
                {
                    *overheat = 0.0f;
                }
            }

            // No Fall Memory Logic
            uintptr_t maxBalanceAddr = mem::findDMAAddy(unityPlayerBase + 0x01A6D6A0, { 0x128, 0x38, 0x60, 0x110, 0x134 });
            uintptr_t balanceAddr = mem::findDMAAddy(unityPlayerBase + 0x01A6D6A0, { 0x128, 0x38, 0x60, 0x110, 0x130 });
            if (maxBalanceAddr && balanceAddr)
            {
                float* maxBalance = (float*)maxBalanceAddr;
                float* balance = (float*)balanceAddr;
                
                if (bNoFall)
                {
                    if (!wasNoFallOn)
                    {
                        wasNoFallOn = true;
                    }
                    *maxBalance = 9999.0f;
                    *balance = 9999.0f;
                }
                else if (wasNoFallOn)
                {
                    *maxBalance = 100.0f;
                    *balance = 100.0f;
                    wasNoFallOn = false;
                }
            }
            else
            {
                wasNoFallOn = false;
            }

            // No Bob Memory Logic (Walk, Sprint, Prone)
            uintptr_t walkBobAddr = mem::findDMAAddy(unityPlayerBase + 0x01A6D6A0, { 0x128, 0x38, 0x60, 0x110, 0xA0, 0x138 });
            uintptr_t sprintBobAddr = mem::findDMAAddy(unityPlayerBase + 0x01A6D6A0, { 0x128, 0x38, 0x60, 0x110, 0xA0, 0x13C });
            uintptr_t proneBobAddr = mem::findDMAAddy(unityPlayerBase + 0x01A6D6A0, { 0x128, 0x38, 0x60, 0x110, 0xA0, 0x140 });

            if (walkBobAddr && sprintBobAddr && proneBobAddr)
            {
                float* walkBob = (float*)walkBobAddr;
                float* sprintBob = (float*)sprintBobAddr;
                float* proneBob = (float*)proneBobAddr;

                if (bNoBob)
                {
                    if (!wasNoBobOn)
                    {
                        wasNoBobOn = true;
                    }
                    *walkBob = 0.0f;
                    *sprintBob = 0.0f;
                    *proneBob = 0.0f;
                }
                else if (wasNoBobOn)
                {
                    *walkBob = 1.0f;
                    *sprintBob = 1.0f;
                    *proneBob = 1.0f;
                    wasNoBobOn = false;
                }
            }
            else
            {
                wasNoBobOn = false;
            }

            // No Sway Memory Logic (NOP/Patch with runtime byte detection)
            uintptr_t noSwayAddr = mem::findDMAAddy(
                unityPlayerBase + 0x01A6D6A0,
                { 0x128, 0x38, 0x60, 0x110, 0x20, 0x40, 0x48 }
            );

            if (noSwayAddr)
            {
                BYTE b0 = *(BYTE*)(noSwayAddr + 0);
                BYTE b1 = *(BYTE*)(noSwayAddr + 1);
                BYTE b2 = *(BYTE*)(noSwayAddr + 2);
                BYTE b3 = *(BYTE*)(noSwayAddr + 3);

                if (bNoSway)
                {
                    if (!wasNoSwayOn)
                    {
                        if (b0 == 0xF0 && b1 == 0x7C && b2 == 0x8E)
                        {
                            mem::Nop((BYTE*)noSwayAddr, 3);
                            noSwayVariant = 1;
                            wasNoSwayOn = true;
                        }
                        else if (b0 == 0x80 && b1 == 0x7B && b2 == 0x8E && b3 == 0xE5)
                        {
                            mem::Nop((BYTE*)noSwayAddr, 4);
                            noSwayVariant = 2;
                            wasNoSwayOn = true;
                        }
                    }
                }
                else if (wasNoSwayOn)
                {
                    if (noSwayVariant == 1)
                    {
                        mem::Patch((BYTE*)noSwayAddr, (BYTE*)"\xF0\x7C\x8E", 3);
                    }
                    else if (noSwayVariant == 2)
                    {
                        mem::Patch((BYTE*)noSwayAddr, (BYTE*)"\x80\x7B\x8E\xE5", 4);
                    }

                    wasNoSwayOn = false;
                    noSwayVariant = 0;
                }
            }
            else
            {
                // address invalid (menu/loading/etc.)
                if (!bNoSway)
                {
                    wasNoSwayOn = false;
                    noSwayVariant = 0;
                }
            }

            // Speed Multiplier Memory Logic
            uintptr_t speedAddr = mem::findDMAAddy(unityPlayerBase + 0x01A6D6A0, { 0x128, 0x38, 0x60, 0x110, 0x360 });
            if (speedAddr)
            {
                float* speed = (float*)speedAddr;
                *speed = speedMulti;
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

