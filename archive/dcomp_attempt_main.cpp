#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dcomp.h>
#include <dwrite.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <dxgi1_2.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <chrono>
#include <ctime>
#include <string>
#include <memory>

using Microsoft::WRL::ComPtr;

#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")

// ── Constants ──────────────────────────────────────────────────────────────
constexpr int PILL_WIDTH   = 600;
constexpr int PILL_HEIGHT  = 120;
constexpr int CORNER_RADIUS = 60;
constexpr int MARGIN_TOP    = 20;
constexpr UINT  TIMER_ID    = 1;
constexpr UINT  TIMER_ELAPSE = 16; // ~60fps

// ── File Logger ────────────────────────────────────────────────────────────
HANDLE g_logFile = INVALID_HANDLE_VALUE;
HRESULT g_lastRenderHR = E_FAIL; // init to non-S_OK so first success logs

inline void LogOpen() {
    wchar_t tempPath[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, tempPath)) return;
    wchar_t logPath[MAX_PATH];
    swprintf_s(logPath, L"%sdynamic_island.log", tempPath);

    g_logFile = CreateFileW(
        logPath,
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH,
        nullptr
    );
}

inline void LogWrite(const wchar_t* msg) {
    if (g_logFile == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t prefix[64];
    swprintf_s(prefix, L"[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

    DWORD written;
    WriteFile(g_logFile, prefix, static_cast<DWORD>(wcslen(prefix) * sizeof(wchar_t)), &written, nullptr);
    WriteFile(g_logFile, msg, static_cast<DWORD>(wcslen(msg) * sizeof(wchar_t)), &written, nullptr);
    WriteFile(g_logFile, L"\n", 2, &written, nullptr);
    FlushFileBuffers(g_logFile);
}

inline void LogHR(const wchar_t* label, HRESULT hr) {
    if (hr == g_lastRenderHR) return; // dedupe identical render failures
    g_lastRenderHR = hr;

    wchar_t buf[256];
    if (FAILED(hr)) {
        swprintf_s(buf, L"FAIL: %s hr=0x%08X", label, hr);
    } else {
        swprintf_s(buf, L"OK:   %s", label);
    }
    LogWrite(buf);
    OutputDebugStringW(buf);
    OutputDebugStringW(L"\n");
}

inline void LogErr(const wchar_t* label) {
    wchar_t buf[256];
    DWORD err = GetLastError();
    swprintf_s(buf, L"FAIL: %s GetLastError=%lu", label, err);
    LogWrite(buf);
    OutputDebugStringW(buf);
    OutputDebugStringW(L"\n");
}

inline void LogClose() {
    if (g_logFile != INVALID_HANDLE_VALUE) {
        LogWrite(L"===== LOG CLOSED =====");
        CloseHandle(g_logFile);
        g_logFile = INVALID_HANDLE_VALUE;
    }
}

// ── Globals ────────────────────────────────────────────────────────────────
HWND g_hwnd = nullptr;
ComPtr<ID3D11Device> g_d3dDevice;
ComPtr<IDXGIDevice> g_dxgiDevice;
ComPtr<IDCompositionDevice> g_compDevice;
ComPtr<IDCompositionTarget> g_target;
ComPtr<IDCompositionVisual> g_rootVisual;
ComPtr<IDCompositionSurface> g_compSurface;
ComPtr<IDWriteFactory> g_dwriteFactory;
ComPtr<IDWriteTextFormat> g_textFormat;
ComPtr<ID2D1Factory1> g_d2dFactory;
ComPtr<ID2D1Device> g_d2dDevice;
ComPtr<ID2D1DeviceContext> g_d2dContext;
bool g_initialized = false;
float g_dpiScale = 1.0f;

// ── Helpers ────────────────────────────────────────────────────────────────
std::wstring GetClockString() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm; localtime_s(&tm, &t);
    wchar_t buf[16];
    std::wcsftime(buf, 16, L"%H:%M", &tm);
    return buf;
}

HRGN CreatePillRgn(int width, int height, int radius) {
    return CreateRoundRectRgn(0, 0, width, height, radius, radius);
}

void UpdateHitRegion() {
    if (!g_hwnd) return;
    int w = static_cast<int>(PILL_WIDTH * g_dpiScale);
    int h = static_cast<int>(PILL_HEIGHT * g_dpiScale);
    int r = static_cast<int>(CORNER_RADIUS * g_dpiScale);
    HRGN rgn = CreatePillRgn(w, h, r);
    if (rgn) SetWindowRgn(g_hwnd, rgn, TRUE);
}

bool InitD3D11() {
    HRESULT hr;

    LogWrite(L"[Init] D3D11CreateDevice");
    D3D_FEATURE_LEVEL featureLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
    };
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#if _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    // Log D3D11 creation flags
    {
        wchar_t buf[128];
        swprintf_s(buf, L"D3D11 flags: 0x%08X (BGRA_SUPPORT=%s, DEBUG=%s)",
                   flags,
                   (flags & D3D11_CREATE_DEVICE_BGRA_SUPPORT) ? L"yes" : L"no",
                   (flags & D3D11_CREATE_DEVICE_DEBUG) ? L"yes" : L"no");
        LogWrite(buf);
    }

    hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        flags,
        featureLevels, ARRAYSIZE(featureLevels),
        D3D11_SDK_VERSION,
        &g_d3dDevice, nullptr, nullptr
    );
    LogHR(L"D3D11CreateDevice", hr);
    if (FAILED(hr)) return false;

    LogWrite(L"[Init] Query IDXGIDevice from D3D11 device");
    hr = g_d3dDevice.As(&g_dxgiDevice);
    LogHR(L"D3D11Device.As IDXGIDevice", hr);
    if (FAILED(hr)) return false;

    return true;
}

bool InitComposition(HWND hwnd) {
    HRESULT hr;

    LogWrite(L"[Init] DCompositionCreateDevice (with DXGI device)");
    hr = DCompositionCreateDevice(g_dxgiDevice.Get(), IID_PPV_ARGS(&g_compDevice));
    LogHR(L"DCompositionCreateDevice", hr);
    if (FAILED(hr)) return false;

    LogWrite(L"[Init] CreateTargetForHwnd");
    hr = g_compDevice->CreateTargetForHwnd(hwnd, TRUE, &g_target);
    LogHR(L"CreateTargetForHwnd", hr);
    if (FAILED(hr)) return false;

    LogWrite(L"[Init] CreateVisual (root)");
    hr = g_compDevice->CreateVisual(&g_rootVisual);
    LogHR(L"CreateVisual root", hr);
    if (FAILED(hr)) return false;

    // Clip root visual to pill bounds (surface is 1024x1024)
    ComPtr<IDCompositionRectangleClip> clip;
    hr = g_compDevice->CreateRectangleClip(&clip);
    if (SUCCEEDED(hr)) {
        clip->SetLeft(0.0f);
        clip->SetTop(0.0f);
        clip->SetRight(static_cast<float>(PILL_WIDTH));
        clip->SetBottom(static_cast<float>(PILL_HEIGHT));
        g_rootVisual->SetClip(clip.Get());
        LogWrite(L"Set clip on root visual");
    }
    {
        wchar_t buf[128];
        swprintf_s(buf, L"Root visual clip: %dx%d", PILL_WIDTH, PILL_HEIGHT);
        LogWrite(buf);
    }

    LogWrite(L"[Init] SetRoot");
    hr = g_target->SetRoot(g_rootVisual.Get());
    LogHR(L"SetRoot", hr);
    if (FAILED(hr)) return false;

    return true;
}

bool InitSwapChain() {
    HRESULT hr;

    int width = static_cast<int>(PILL_WIDTH * g_dpiScale);
    int height = static_cast<int>(PILL_HEIGHT * g_dpiScale);

    LogWrite(L"[Init] CreateSurface");
    hr = g_compDevice->CreateSurface(width, height,
                                     DXGI_FORMAT_B8G8R8A8_UNORM,
                                     DXGI_ALPHA_MODE_PREMULTIPLIED,
                                     &g_compSurface);
    LogHR(L"CreateSurface", hr);
    if (FAILED(hr)) return false;

    // Log surface creation params once
    {
        wchar_t buf[256];
        swprintf_s(buf, L"Surface params: %dx%d Format=87 AlphaMode=1", width, height);
        LogWrite(buf);
    }

    // Bind composition surface directly to root visual
    LogWrite(L"[Init] SetContent (surface on root visual)");
    hr = g_rootVisual->SetContent(g_compSurface.Get());
    LogHR(L"SetContent surface on root", hr);
    if (FAILED(hr)) return false;

    return true;
}

bool InitDirectWrite() {
    HRESULT hr;

    LogWrite(L"[Init] DWriteCreateFactory");
    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                             reinterpret_cast<IUnknown**>(g_dwriteFactory.GetAddressOf()));
    LogHR(L"DWriteCreateFactory", hr);
    if (FAILED(hr)) return false;

    LogWrite(L"[Init] CreateTextFormat");
    hr = g_dwriteFactory->CreateTextFormat(
        L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        64.0f * g_dpiScale, L"en-us", &g_textFormat
    );
    LogHR(L"CreateTextFormat", hr);
    if (FAILED(hr)) return false;

    g_textFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    g_textFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    return true;
}

bool InitD2D() {
    HRESULT hr;

    LogWrite(L"[Init] D2D1CreateFactory");
    D2D1_FACTORY_OPTIONS options = {};
#if _DEBUG
    options.debugLevel = D2D1_DEBUG_LEVEL_INFORMATION;
#endif
    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &options,
                           reinterpret_cast<void**>(g_d2dFactory.GetAddressOf()));
    LogHR(L"D2D1CreateFactory", hr);
    if (FAILED(hr)) return false;

    // Log D2D factory options
    {
        wchar_t buf[128];
        swprintf_s(buf, L"D2D factory options: debugLevel=%u", options.debugLevel);
        LogWrite(buf);
    }

    LogWrite(L"[Init] CreateDevice (with DXGI device)");
    hr = g_d2dFactory->CreateDevice(g_dxgiDevice.Get(), &g_d2dDevice);
    LogHR(L"CreateDevice", hr);
    if (FAILED(hr)) return false;

    // Log D2D device context options
    {
        wchar_t buf[128];
        swprintf_s(buf, L"D2D device context options: D2D1_DEVICE_CONTEXT_OPTIONS_NONE");
        LogWrite(buf);
    }

    LogWrite(L"[Init] CreateDeviceContext");
    hr = g_d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &g_d2dContext);
    LogHR(L"CreateDeviceContext", hr);
    if (FAILED(hr)) return false;

    return true;
}

void RenderFrame() {
    if (!g_initialized) return;

    // Use composition surface BeginDraw/EndDraw for D2D rendering
    // Pass explicit update rect matching pill size (surface is 1024x1024 but we only draw 200x44)
    RECT updateRect = { 0, 0, PILL_WIDTH, PILL_HEIGHT };
    POINT offset = {};
    ComPtr<IDXGISurface> dxgiSurface;
    HRESULT hr = g_compSurface->BeginDraw(&updateRect, IID_PPV_ARGS(&dxgiSurface), &offset);
    if (FAILED(hr) || !dxgiSurface) {
        LogHR(L"CompSurface BeginDraw", hr);
        return;
    }

    // Query surface description
    DXGI_SURFACE_DESC desc = {};
    hr = dxgiSurface->GetDesc(&desc);
    if (SUCCEEDED(hr)) {
        wchar_t buf[256];
        swprintf_s(buf, L"Surface desc: Format=%u Width=%u Height=%u",
                   desc.Format, desc.Width, desc.Height);
        LogWrite(buf);
    }

    // Use CreateDxgiSurfaceRenderTarget - the correct D2D way to render to comp surface
    D2D1_RENDER_TARGET_PROPERTIES rtProps = {};
    rtProps.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
    rtProps.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    rtProps.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    rtProps.dpiX = 96.0f;
    rtProps.dpiY = 96.0f;
    rtProps.usage = D2D1_RENDER_TARGET_USAGE_NONE;
    rtProps.minLevel = D2D1_FEATURE_LEVEL_DEFAULT;

    ComPtr<ID2D1RenderTarget> renderTarget;
    hr = g_d2dFactory->CreateDxgiSurfaceRenderTarget(dxgiSurface.Get(), &rtProps, &renderTarget);
    if (FAILED(hr) || !renderTarget) {
        LogHR(L"CreateDxgiSurfaceRenderTarget", hr);
        g_compSurface->EndDraw();
        return;
    }

    // Render to composition surface via D2D render target
    renderTarget->BeginDraw();
    renderTarget->Clear(D2D1::ColorF(0, 0)); // transparent

    // Draw pill background (rounded rect) - SOLID HIGH-CONTRAST for visibility
    D2D1_ROUNDED_RECT pillRect = {};
    pillRect.rect = D2D1::RectF(0, 0, PILL_WIDTH * g_dpiScale, PILL_HEIGHT * g_dpiScale);
    pillRect.radiusX = CORNER_RADIUS * g_dpiScale;
    pillRect.radiusY = CORNER_RADIUS * g_dpiScale;

    ComPtr<ID2D1SolidColorBrush> bgBrush;
    hr = renderTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &bgBrush);
    if (SUCCEEDED(hr)) {
        renderTarget->FillRoundedRectangle(pillRect, bgBrush.Get());
    }

    // Draw clock text
    auto clockStr = GetClockString();
    ComPtr<IDWriteTextLayout> textLayout;
    hr = g_dwriteFactory->CreateTextLayout(
        clockStr.c_str(), static_cast<UINT32>(clockStr.size()),
        g_textFormat.Get(), PILL_WIDTH * g_dpiScale, PILL_HEIGHT * g_dpiScale,
        &textLayout
    );
    if (SUCCEEDED(hr)) {
        ComPtr<ID2D1SolidColorBrush> textBrush;
        hr = renderTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &textBrush);
        if (SUCCEEDED(hr)) {
            renderTarget->DrawTextLayout(
                D2D1::Point2F(0, 0), textLayout.Get(), textBrush.Get(),
                D2D1_DRAW_TEXT_OPTIONS_NO_SNAP
            );
        }
    }

    hr = renderTarget->EndDraw();
    if (FAILED(hr)) {
        LogHR(L"EndDraw D2D renderTarget", hr);
    }

    // EndDraw on composition surface and commit
    hr = g_compSurface->EndDraw();
    LogHR(L"CompSurface EndDraw", hr);
    if (FAILED(hr)) return;

    hr = g_compDevice->Commit();
    LogHR(L"Commit", hr);
    if (SUCCEEDED(hr)) {
        g_lastRenderHR = S_OK;
        // Log window rect once per second to verify position
        static DWORD lastLog = 0;
        DWORD now = GetTickCount();
        if (now - lastLog > 1000) {
            RECT wr;
            GetWindowRect(g_hwnd, &wr);
            wchar_t buf[128];
            swprintf_s(buf, L"Window rect: (%d,%d)-(%d,%d) size=%dx%d", wr.left, wr.top, wr.right, wr.bottom, wr.right-wr.left, wr.bottom-wr.top);
            LogWrite(buf);
            lastLog = now;
        }
    }
}

// ── Window Proc ────────────────────────────────────────────────────────────
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        LogWrite(L"[WndProc] WM_CREATE");
        g_dpiScale = GetDpiForWindow(hwnd) / 96.0f;
        {
            wchar_t buf[128];
            swprintf_s(buf, L"[Init] DPI scale: %.2f", g_dpiScale);
            LogWrite(buf);
        }
        UpdateHitRegion();

        if (!InitD3D11())           { LogWrite(L"[Init] FAILED D3D11");       return -1; }
        if (!InitDirectWrite())     { LogWrite(L"[Init] FAILED DirectWrite"); return -1; }
        if (!InitD2D())             { LogWrite(L"[Init] FAILED D2D");         return -1; }
        if (!InitComposition(hwnd)) { LogWrite(L"[Init] FAILED composition"); return -1; }
        if (!InitSwapChain())       { LogWrite(L"[Init] FAILED swap chain");  return -1; }

        g_initialized = true;
        LogWrite(L"[Init] ALL OK");

        SetTimer(hwnd, TIMER_ID, TIMER_ELAPSE, nullptr);
        return 0;
    }
    case WM_TIMER:
        if (wParam == TIMER_ID && g_initialized) RenderFrame();
        return 0;
    case WM_DPICHANGED: {
        if (!g_initialized) return 0;
        g_dpiScale = HIWORD(wParam) / 96.0f;
        UpdateHitRegion();
        return 0;
    }
    case WM_NCHITTEST: {
        if (!g_initialized) return HTTRANSPARENT;
        LRESULT hit = DefWindowProc(hwnd, msg, wParam, lParam);
        return hit == HTCLIENT ? HTCLIENT : HTTRANSPARENT;
    }
    case WM_DESTROY:
        KillTimer(hwnd, TIMER_ID);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

// ── Entry ──────────────────────────────────────────────────────────────────
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    LogOpen();
    LogWrite(L"===== DynamicIsland START =====");
    LogWrite(L"[Main] Entry");

    // Per-monitor DPI awareness
    HRESULT hr = SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(hr)) LogHR(L"SetProcessDpiAwarenessContext", hr);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"DynamicIslandClass";
    if (!RegisterClassExW(&wc)) {
        LogErr(L"RegisterClassExW");
        LogClose();
        return 1;
    }
    LogWrite(L"[Main] RegisterClassExW OK");

    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    int x = (screenW - PILL_WIDTH) / 2;
    int y = MARGIN_TOP;

    g_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_NOREDIRECTIONBITMAP,
        L"DynamicIslandClass", L"",
        WS_POPUP,
        x, y, PILL_WIDTH, PILL_HEIGHT,
        nullptr, nullptr, hInstance, nullptr
    );

    if (!g_hwnd) {
        LogErr(L"CreateWindowExW");
        LogClose();
        return 1;
    }
    LogWrite(L"[Main] CreateWindowExW OK");

    ShowWindow(g_hwnd, nCmdShow);
    UpdateWindow(g_hwnd);

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    LogClose();
    return static_cast<int>(msg.wParam);
}