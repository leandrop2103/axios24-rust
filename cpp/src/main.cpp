#include "embedded_assets.hpp"
#include "model.hpp"
#include "ui_app.hpp"
#include "updater.hpp"

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

ID3D11Device* g_pd3dDevice = nullptr;
ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
IDXGISwapChain* g_pSwapChain = nullptr;
bool g_SwapChainOccluded = false;
UINT g_ResizeWidth = 0, g_ResizeHeight = 0;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;

void CreateRenderTarget() {
    ID3D11Texture2D* pBackBuffer = nullptr;
    if (SUCCEEDED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer))) && pBackBuffer) {
        g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
        pBackBuffer->Release();
    }
}

void CleanupRenderTarget() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT res = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags,
        featureLevelArray, 2, D3D11_SDK_VERSION, &sd,
        &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext
    );
    if (res == DXGI_ERROR_UNSUPPORTED) {
        res = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createDeviceFlags,
            featureLevelArray, 2, D3D11_SDK_VERSION, &sd,
            &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext
        );
    }
    if (FAILED(res)) return false;
    CreateRenderTarget();
    return true;
}

void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

ID3D11ShaderResourceView* LoadPngTextureFromMemory(ID3D11Device* dev, const uint8_t* png_data, size_t png_len) {
    if (!dev || !png_data || png_len == 0) return nullptr;
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) || !factory) {
        return nullptr;
    }

    IWICStream* stream = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    if (SUCCEEDED(factory->CreateStream(&stream)) && stream) {
        if (SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(png_data), static_cast<DWORD>(png_len)))) {
            IWICBitmapDecoder* decoder = nullptr;
            if (SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) && decoder) {
                IWICBitmapFrameDecode* frame = nullptr;
                if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame) {
                    IWICFormatConverter* conv = nullptr;
                    if (SUCCEEDED(factory->CreateFormatConverter(&conv)) && conv) {
                        if (SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                            UINT w = 0, h = 0;
                            conv->GetSize(&w, &h);
                            if (w > 0 && h > 0) {
                                std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
                                if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(rgba.size()), rgba.data()))) {
                                    D3D11_TEXTURE2D_DESC td{};
                                    td.Width = w;
                                    td.Height = h;
                                    td.MipLevels = 1;
                                    td.ArraySize = 1;
                                    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                                    td.SampleDesc.Count = 1;
                                    td.Usage = D3D11_USAGE_DEFAULT;
                                    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

                                    D3D11_SUBRESOURCE_DATA initData{};
                                    initData.pSysMem = rgba.data();
                                    initData.SysMemPitch = w * 4;

                                    ID3D11Texture2D* tex = nullptr;
                                    if (SUCCEEDED(dev->CreateTexture2D(&td, &initData, &tex)) && tex) {
                                        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
                                        srvd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                                        srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                                        srvd.Texture2D.MipLevels = 1;
                                        dev->CreateShaderResourceView(tex, &srvd, &srv);
                                        tex->Release();
                                    }
                                }
                            }
                        }
                        conv->Release();
                    }
                    frame->Release();
                }
                decoder->Release();
            }
        }
        stream->Release();
    }
    factory->Release();
    return srv;
}

bool SaveBackBufferPng(const wchar_t* out_path) {
    if (!g_pSwapChain || !g_pd3dDevice || !g_pd3dDeviceContext || !out_path) return false;
    ID3D11Texture2D* back_buf = nullptr;
    if (FAILED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&back_buf))) || !back_buf) return false;
    D3D11_TEXTURE2D_DESC desc{};
    back_buf->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    ID3D11Texture2D* staging = nullptr;
    bool ok = false;
    if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&desc, nullptr, &staging)) && staging) {
        g_pd3dDeviceContext->CopyResource(staging, back_buf);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(g_pd3dDeviceContext->Map(staging, 0, D3D11_MAP_READ, 0, &mapped))) {
            IWICImagingFactory* factory = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) && factory) {
                IWICStream* stream = nullptr;
                if (SUCCEEDED(factory->CreateStream(&stream)) && stream) {
                    if (SUCCEEDED(stream->InitializeFromFilename(out_path, GENERIC_WRITE))) {
                        IWICBitmapEncoder* enc = nullptr;
                        if (SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && enc) {
                            if (SUCCEEDED(enc->Initialize(stream, WICBitmapEncoderNoCache))) {
                                IWICBitmapFrameEncode* frame = nullptr;
                                if (SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && frame) {
                                    if (SUCCEEDED(frame->Initialize(nullptr))) {
                                        frame->SetSize(desc.Width, desc.Height);
                                        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
                                        frame->SetPixelFormat(&fmt);
                                        std::vector<uint8_t> bgra(static_cast<size_t>(desc.Width) * desc.Height * 4);
                                        for (UINT y = 0; y < desc.Height; ++y) {
                                            const uint8_t* src = static_cast<const uint8_t*>(mapped.pData) + y * mapped.RowPitch;
                                            uint8_t* dst = bgra.data() + static_cast<size_t>(y) * desc.Width * 4;
                                            for (UINT x = 0; x < desc.Width; ++x) {
                                                dst[x * 4 + 0] = src[x * 4 + 2];
                                                dst[x * 4 + 1] = src[x * 4 + 1];
                                                dst[x * 4 + 2] = src[x * 4 + 0];
                                                dst[x * 4 + 3] = 255;
                                            }
                                        }
                                        if (SUCCEEDED(frame->WritePixels(desc.Height, desc.Width * 4, static_cast<UINT>(bgra.size()), bgra.data())) &&
                                            SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit())) {
                                            ok = true;
                                        }
                                    }
                                    frame->Release();
                                }
                            }
                            enc->Release();
                        }
                    }
                    stream->Release();
                }
                factory->Release();
            }
            g_pd3dDeviceContext->Unmap(staging, 0);
        }
        staging->Release();
    }
    back_buf->Release();
    return ok;
}

void ApplyDarkTitleBar(HWND hwnd, bool dark) {
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
    BOOL use_dark = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &use_dark, sizeof(use_dark));
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg) {
        case WM_SIZE:
            if (wParam == SIZE_MINIMIZED) return 0;
            g_ResizeWidth = static_cast<UINT>(LOWORD(lParam));
            g_ResizeHeight = static_cast<UINT>(HIWORD(lParam));
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = 1024;
            mmi->ptMinTrackSize.y = 640;
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) // Disable ALT application menu so Alt+1..8 SOF works!
                return 0;
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

void SetupFonts() {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();

    static const ImWchar latin_and_symbols_ranges[] = {
        0x0020, 0x024F, // Basic Latin + Latin-1 Supplement + Latin Extended-A/B (Portuguese accents, Ø, °)
        0x2000, 0x206F, // General Punctuation (—, …)
        0x2190, 0x21FF, // Arrows (←, →)
        0x2200, 0x22FF, // Mathematical Operators (∞, ≈, ±)
        0x25A0, 0x25FF, // Geometric Shapes (●)
        0,
    };

    ImFontConfig roboto_cfg;
    roboto_cfg.FontDataOwnedByAtlas = false;
    roboto_cfg.OversampleH = 3;
    roboto_cfg.OversampleV = 2;
    roboto_cfg.PixelSnapH = true;
    io.Fonts->AddFontFromMemoryTTF(
        const_cast<uint8_t*>(axios24::assets::ROBOTO_TTF),
        static_cast<int>(axios24::assets::ROBOTO_TTF_LEN),
        14.5f,
        &roboto_cfg,
        latin_and_symbols_ranges
    );

    static const ImWchar nerd_ranges[] = {
        0x25A0, 0x26FF, // Extra geometric/misc symbols fallback
        0xE000, 0xF8FF, // Nerd Fonts / FontAwesome Private Use Area (\uf001..\uf293)
        0,
    };
    ImFontConfig nerd_cfg;
    nerd_cfg.FontDataOwnedByAtlas = false;
    nerd_cfg.MergeMode = true;
    nerd_cfg.PixelSnapH = true;
    nerd_cfg.GlyphMinAdvanceX = 13.0f;
    nerd_cfg.GlyphOffset = ImVec2(0.0f, 1.0f);
    io.Fonts->AddFontFromMemoryTTF(
        const_cast<uint8_t*>(axios24::assets::NERD_SYMBOLS_TTF),
        static_cast<int>(axios24::assets::NERD_SYMBOLS_TTF_LEN),
        13.5f,
        &nerd_cfg,
        nerd_ranges
    );

    io.Fonts->Build();
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/, PWSTR lpCmdLine, int nCmdShow) {
    if (lpCmdLine && wcsstr(lpCmdLine, L"--self-test") != nullptr) {
        if (AttachConsole(ATTACH_PARENT_PROCESS) || AllocConsole()) {
            FILE* fp = nullptr;
            freopen_s(&fp, "CONOUT$", "w", stdout);
            freopen_s(&fp, "CONOUT$", "w", stderr);
        }
        return axios24::run_all_tests();
    }

    ImGui_ImplWin32_EnableDpiAwareness();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    axios24::cleanup_old_exe();

    HICON hAppIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(101));
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = hAppIcon;
    wc.hIconSm = hAppIcon;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"Axios24CppMixerWndClass";
    RegisterClassExW(&wc);

    std::wstring title = L"Duonn Axios 24 \x2014 DS Mixer Pro v";
    for (const char* p = axios24::CURRENT_VERSION; *p; ++p) title.push_back(static_cast<wchar_t>(*p));
    title += L" (C++)";

    RECT wr = {0, 0, 1440, 860};
    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        title.c_str(),
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, wc.hInstance, nullptr
    );
    if (!hwnd) return 1;

    if (!CreateDeviceD3D(hwnd)) {
        CleanupDeviceD3D();
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // Managed cleanly via axios24_prefs.ini

    SetupFonts();

    axios24::Axios24State state(true);
    bool last_dark_theme = state.dark_theme;
    axios24::ui::apply_axios_theme(state.dark_theme);
    ApplyDarkTitleBar(hwnd, state.dark_theme);

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    ID3D11ShaderResourceView* ferris_srv = LoadPngTextureFromMemory(
        g_pd3dDevice,
        axios24::assets::FERRIS_ICON_PNG,
        axios24::assets::FERRIS_ICON_PNG_LEN
    );

    std::wstring dump_frame_path;
    if (lpCmdLine && wcsstr(lpCmdLine, L"--dump-frame") != nullptr) {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            for (int i = 1; i + 1 < argc; ++i) {
                if (wcscmp(argv[i], L"--dump-frame") == 0) {
                    dump_frame_path = argv[i + 1];
                    break;
                }
            }
            LocalFree(argv);
        }
    }

    auto last_time = std::chrono::steady_clock::now();
    bool done = false;
    int frame_idx = 0;

    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        if (dump_frame_path.empty() && g_SwapChainOccluded && g_pSwapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) {
            Sleep(16);
            continue;
        }
        g_SwapChainOccluded = false;

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;
            CreateRenderTarget();
        }

        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - last_time).count();
        last_time = now;
        dt = std::clamp(dt, 0.001f, 0.1f);

        if (state.dark_theme != last_dark_theme) {
            last_dark_theme = state.dark_theme;
            axios24::ui::apply_axios_theme(state.dark_theme);
            ApplyDarkTitleBar(hwnd, state.dark_theme);
        }

        state.tick(dt);

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        axios24::ui::render_app(state, reinterpret_cast<ImTextureID>(ferris_srv));

        ImGui::Render();
        const float clear_col_dark[4] = {0.035f, 0.047f, 0.071f, 1.00f};
        const float clear_col_light[4] = {0.933f, 0.949f, 0.973f, 1.00f};
        const float* clear_col = state.dark_theme ? clear_col_dark : clear_col_light;
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_col);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        if (!dump_frame_path.empty() && ++frame_idx >= 4) {
            SaveBackBufferPng(dump_frame_path.c_str());
            break;
        }

        HRESULT hr = g_pSwapChain->Present(1, 0); // VSync 60 Hz
        g_SwapChainOccluded = (hr == DXGI_STATUS_OCCLUDED);
    }

    state.save_user_prefs();

    if (ferris_srv) ferris_srv->Release();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    CoUninitialize();
    return 0;
}
