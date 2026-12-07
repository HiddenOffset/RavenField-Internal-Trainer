#include "pch.h"
#include "render.h"
#include "hooks.h"
#include "log.h"
#include "gui.h"
#include "gamestate.h"
#include "esp.h"
#include <d3d11.h>
#include <atomic>
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace
{
    using Present_t       = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT);
    using ResizeBuffers_t = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

    // IDXGISwapChain vtable slots.
    constexpr int kPresentIndex       = 8;
    constexpr int kResizeBuffersIndex = 13;

    Present_t       g_originalPresent = nullptr;
    ResizeBuffers_t g_originalResize  = nullptr;

    HWND                    g_window  = nullptr;
    WNDPROC                 g_originalWndProc = nullptr;
    ID3D11Device*           g_device  = nullptr;
    ID3D11DeviceContext*    g_context = nullptr;
    ID3D11RenderTargetView* g_rtv     = nullptr;
    bool                    g_imguiReady = false;

    // Set at unload start so Present stops drawing while teardown is in progress.
    std::atomic<bool> g_stopping{ false };

    void CreateRenderTarget(IDXGISwapChain* swapChain)
    {
        ID3D11Texture2D* backBuffer = nullptr;
        if (SUCCEEDED(swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer))) && backBuffer)
        {
            g_device->CreateRenderTargetView(backBuffer, nullptr, &g_rtv);
            backBuffer->Release();
        }
    }

    void ReleaseRenderTarget()
    {
        if (g_rtv)
        {
            g_rtv->Release();
            g_rtv = nullptr;
        }
    }

    LRESULT CALLBACK HookedWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        hooks::CallGuard guard;

        if (g_imguiReady && gameState.menuOpen && ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
            return TRUE;

        return CallWindowProcW(g_originalWndProc, hWnd, msg, wParam, lParam);
    }

    bool InitImGui(IDXGISwapChain* swapChain)
    {
        if (FAILED(swapChain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&g_device))))
            return false;

        g_device->GetImmediateContext(&g_context);

        DXGI_SWAP_CHAIN_DESC desc{};
        swapChain->GetDesc(&desc);
        g_window = desc.OutputWindow;

        CreateRenderTarget(swapChain);

        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        io.IniFilename = nullptr;   // don't drop imgui.ini into the game folder
        io.LogFilename = nullptr;

        ImGui_ImplWin32_Init(g_window);
        ImGui_ImplDX11_Init(g_device, g_context);

        g_originalWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HookedWndProc)));

        logger::Info("ImGui ready (window %p, %ux%u)", g_window, desc.BufferDesc.Width, desc.BufferDesc.Height);
        return true;
    }

    HRESULT __stdcall HookedPresent(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags)
    {
        hooks::CallGuard guard;

        if (!g_stopping.load(std::memory_order_acquire))
        {
            if (!g_imguiReady)
                g_imguiReady = InitImGui(swapChain);

            if (g_imguiReady && g_rtv)
            {
                ImGui_ImplDX11_NewFrame();
                ImGui_ImplWin32_NewFrame();
                ImGui::NewFrame();

                esp::Draw();          // always, menu open or not
                esp::Aim();
                RenderGui(gameState);

                ImGui::Render();
                g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            }
        }

        return g_originalPresent(swapChain, syncInterval, flags);
    }

    // The game can't resize its buffers while we hold a view of the back buffer, so release it
    // around the call and recreate it afterwards.
    HRESULT __stdcall HookedResizeBuffers(IDXGISwapChain* swapChain, UINT count, UINT width, UINT height,
                                          DXGI_FORMAT format, UINT flags)
    {
        hooks::CallGuard guard;

        ReleaseRenderTarget();
        HRESULT hr = g_originalResize(swapChain, count, width, height, format, flags);
        if (SUCCEEDED(hr) && g_device && !g_stopping.load(std::memory_order_acquire))
            CreateRenderTarget(swapChain);
        return hr;
    }

    // Reads the swap chain vtable from a throwaway device on our own hidden window, so we never
    // create a second swap chain on the game's window.
    bool FindSwapChainFunctions(void*& present, void*& resizeBuffers)
    {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc   = DefWindowProcW;
        wc.hInstance     = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"RFInternalDummy";
        RegisterClassExW(&wc);

        HWND dummyWindow = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
                                           0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
        if (!dummyWindow)
        {
            logger::Error("dummy window creation failed (%lu)", GetLastError());
            UnregisterClassW(wc.lpszClassName, wc.hInstance);
            return false;
        }

        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount       = 1;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferUsage       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow      = dummyWindow;
        sd.SampleDesc.Count  = 1;
        sd.Windowed          = TRUE;
        sd.SwapEffect        = DXGI_SWAP_EFFECT_DISCARD;

        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        IDXGISwapChain*      swapChain = nullptr;
        ID3D11Device*        device    = nullptr;
        ID3D11DeviceContext* context   = nullptr;

        HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &level, 1,
                                                   D3D11_SDK_VERSION, &sd, &swapChain, &device, nullptr, &context);
        bool ok = SUCCEEDED(hr) && swapChain;
        if (ok)
        {
            void** vtable = *reinterpret_cast<void***>(swapChain);
            present       = vtable[kPresentIndex];
            resizeBuffers = vtable[kResizeBuffersIndex];
        }
        else
        {
            logger::Error("dummy D3D11 device failed (0x%08lX)", static_cast<unsigned long>(hr));
        }

        if (swapChain) swapChain->Release();
        if (context)   context->Release();
        if (device)    device->Release();
        DestroyWindow(dummyWindow);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return ok;
    }
}

namespace render
{
    bool InstallHooks()
    {
        void* present = nullptr;
        void* resizeBuffers = nullptr;
        if (!FindSwapChainFunctions(present, resizeBuffers))
            return false;

        return hooks::Create("IDXGISwapChain::Present", present,
                             reinterpret_cast<void*>(&HookedPresent), reinterpret_cast<void**>(&g_originalPresent))
            && hooks::Create("IDXGISwapChain::ResizeBuffers", resizeBuffers,
                             reinterpret_cast<void*>(&HookedResizeBuffers), reinterpret_cast<void**>(&g_originalResize));
    }

    void RestoreWndProc()
    {
        g_stopping.store(true, std::memory_order_release);

        if (g_window && g_originalWndProc)
        {
            LONG_PTR current = GetWindowLongPtrW(g_window, GWLP_WNDPROC);
            if (current != reinterpret_cast<LONG_PTR>(HookedWndProc))
                logger::Warn("window procedure was replaced after us; restoring the game's original anyway");

            SetWindowLongPtrW(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_originalWndProc));
            g_originalWndProc = nullptr;
        }
    }

    void Shutdown()
    {
        if (g_imguiReady)
        {
            ImGui_ImplDX11_Shutdown();
            ImGui_ImplWin32_Shutdown();
            ImGui::DestroyContext();
            g_imguiReady = false;
        }

        ReleaseRenderTarget();
        if (g_context) { g_context->Release(); g_context = nullptr; }
        if (g_device)  { g_device->Release();  g_device  = nullptr; }
    }
}
