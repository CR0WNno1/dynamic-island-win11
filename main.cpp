#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellscalingapi.h>
#include <dwmapi.h>
#include <winrt/base.h>

#include "gpu.h"
#include "capture.h"
#include "glass_renderer.h"
#include "glass_panel.h"

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "shcore.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")

// ── Constants ──────────────────────────────────────────────────────────────
constexpr int LOGICAL_PILL_WIDTH  = 200;
constexpr int LOGICAL_PILL_HEIGHT = 44;
constexpr int LOGICAL_CORNER_RADIUS = 22;
constexpr int LOGICAL_MARGIN_TOP = 8;
constexpr float PILL_SCALE_FACTOR = 1.5f;  // 1.5x - slightly smaller than 2x
constexpr UINT TIMER_ID = 1;
constexpr UINT TIMER_ELAPSE = 16;
constexpr UINT HOTKEY_QUIT = 2;
constexpr UINT STATS_INTERVAL_MS = 1000;  // Stats log interval

// ── File Logger ────────────────────────────────────────────────────────────
HANDLE g_logFile = INVALID_HANDLE_VALUE;

inline void LogOpen() {
    wchar_t tempPath[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, tempPath)) return;
    wchar_t logPath[MAX_PATH];
    swprintf_s(logPath, L"%sdynamic_island.log", tempPath);

    g_logFile = CreateFileW(
        logPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr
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
    OutputDebugStringW(prefix);
    OutputDebugStringW(msg);
    OutputDebugStringW(L"\n");
}

inline void LogHR(const wchar_t* label, HRESULT hr) {
    wchar_t buf[256];
    if (FAILED(hr)) {
        swprintf_s(buf, L"FAIL: %s hr=0x%08X", label, hr);
    } else {
        swprintf_s(buf, L"OK:   %s", label);
    }
    LogWrite(buf);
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
bool g_initialized = false;

int g_dpi = 96;
int g_pillWidth = LOGICAL_PILL_WIDTH;
int g_pillHeight = LOGICAL_PILL_HEIGHT;
int g_cornerRadius = LOGICAL_CORNER_RADIUS;
int g_marginTop = LOGICAL_MARGIN_TOP;

std::unique_ptr<island::Gpu> g_gpu;
std::unique_ptr<island::DuplicationCapture> g_capture;
std::unique_ptr<island::GlassRenderer> g_renderer;

HMONITOR g_monitor = nullptr;
RECT g_windowRect{};

// Frame timing stats
ULONGLONG g_frameCount = 0;
ULONGLONG g_totalFrameTimeUs = 0;
ULONGLONG g_maxFrameTimeUs = 0;
ULONGLONG g_totalAcquireTimeUs = 0;
ULONGLONG g_maxAcquireTimeUs = 0;
ULONGLONG g_totalPresentTimeUs = 0;
ULONGLONG g_maxPresentTimeUs = 0;
ULONGLONG g_lastStatsTime = 0;
LARGE_INTEGER g_qpcFreq{};

// ── Helpers ────────────────────────────────────────────────────────────────
void UpdateScaledMetrics() {
    g_pillWidth = MulDiv(static_cast<int>(LOGICAL_PILL_WIDTH * PILL_SCALE_FACTOR), g_dpi, 96);
    g_pillHeight = MulDiv(static_cast<int>(LOGICAL_PILL_HEIGHT * PILL_SCALE_FACTOR), g_dpi, 96);
    g_cornerRadius = MulDiv(static_cast<int>(LOGICAL_CORNER_RADIUS * PILL_SCALE_FACTOR), g_dpi, 96);
    g_marginTop = MulDiv(LOGICAL_MARGIN_TOP, g_dpi, 96);
    {
        wchar_t buf[128];
        swprintf_s(buf, L"[Metrics] Pill: %dx%d, Radius: %d, MarginTop: %d, DPI: %d", g_pillWidth, g_pillHeight, g_cornerRadius, g_marginTop, g_dpi);
        LogWrite(buf);
    }
}

void PositionWindow() {
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    int x = (screenW - g_pillWidth) / 2;
    int y = g_marginTop;
    SetWindowPos(g_hwnd, HWND_TOPMOST, x, y, g_pillWidth, g_pillHeight, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    GetWindowRect(g_hwnd, &g_windowRect);
}

island::GlassParams BuildGlassParams() {
    island::GlassParams p{};
    p.sizeX = static_cast<float>(g_pillWidth);
    p.sizeY = static_cast<float>(g_pillHeight);
    p.radius = static_cast<float>(g_cornerRadius);
    p.edge = 24.0f;           // Liquid preset: Edge width
    p.refract = 30.0f;        // Liquid preset: Refraction
    p.dispersion = 0.3f;      // Liquid preset: Dispersion
    p.blurLod = 0.5f;         // Liquid preset: Blur
    p.tintMix = 0.0f;         // Liquid preset: no tint
    p.tintR = 1.0f; p.tintG = 1.0f; p.tintB = 1.0f; p.tintA = 1.0f;
    p.highlight = 0.8f;       // Liquid preset: Highlight
    p.shadow = 0.3f;          // Liquid preset: Shadow
    p.lightX = 0.0f; p.lightY = -1.0f; // Light from top
    p.inset = 14.0f;          // Shadow room
    p.blurMix = 0.5f;         // Liquid preset: Blur
    p.fade = 0.0f;
    p.rotate = 0.0f;
    p.shapeL = p.inset;
    p.shapeT = p.inset;
    p.shapeR = p.sizeX - p.inset;
    p.shapeB = p.sizeY - p.inset;
    p.rippleX = 0; p.rippleY = 0; p.rippleR = 0; p.rippleA = 0;
    p.partCount = 0; p.melt = 0; p.partMix = 0; p.pad1 = 0;
    p.tailX = 0; p.tailHalfWidth = 0; p.tailHeight = 0; p.tailInset = 0;
    p.waveX = 0; p.waveWidth = 0; p.waveHeight = 0; p.wavePad = 0;
    p.fromArea = D2D1::Matrix3x2F::Identity();
    p.fromAreaPad[0] = 0; p.fromAreaPad[1] = 0;
    return p;
}

inline ULONGLONG QpcUs() {
    LARGE_INTEGER qpc;
    QueryPerformanceCounter(&qpc);
    return (ULONGLONG)((qpc.QuadPart * 1000000ULL) / g_qpcFreq.QuadPart);
}

void RenderFrame() {
    ULONGLONG frameStart = QpcUs();

    // Acquire backdrop frame
    ULONGLONG acquireStart = QpcUs();
    if (g_capture) {
        bool isNewFrame = false;
        ID3D11Texture2D* frame = g_capture->Acquire(&isNewFrame);
        if (frame && isNewFrame) {
            int x = g_windowRect.left;
            int y = g_windowRect.top;
            float sdrWhiteScale = g_capture->SdrWhiteScale();
            g_renderer->UpdateBackdrop(frame, x, y, sdrWhiteScale);
        }
    }
    ULONGLONG acquireEnd = QpcUs();

    // Present glass
    ULONGLONG presentStart = QpcUs();
    if (g_renderer && g_renderer->Ready()) {
        island::GlassParams params = BuildGlassParams();
        g_renderer->Present(params);
        g_renderer->Poll(); // process readback
    }
    ULONGLONG presentEnd = QpcUs();

    ULONGLONG frameEnd = QpcUs();

    // Accumulate stats
    g_frameCount++;
    g_totalFrameTimeUs += (frameEnd - frameStart);
    g_maxFrameTimeUs = std::max(g_maxFrameTimeUs, frameEnd - frameStart);
    g_totalAcquireTimeUs += (acquireEnd - acquireStart);
    g_maxAcquireTimeUs = std::max(g_maxAcquireTimeUs, acquireEnd - acquireStart);
    g_totalPresentTimeUs += (presentEnd - presentStart);
    g_maxPresentTimeUs = std::max(g_maxPresentTimeUs, presentEnd - presentStart);

    // Log stats once per second
    ULONGLONG now = GetTickCount64();
    if (now - g_lastStatsTime >= STATS_INTERVAL_MS) {
        if (g_frameCount > 0) {
            double avgFrameMs = (g_totalFrameTimeUs / g_frameCount) / 1000.0;
            double maxFrameMs = g_maxFrameTimeUs / 1000.0;
            double avgAcquireMs = (g_totalAcquireTimeUs / g_frameCount) / 1000.0;
            double maxAcquireMs = g_maxAcquireTimeUs / 1000.0;
            double avgPresentMs = (g_totalPresentTimeUs / g_frameCount) / 1000.0;
            double maxPresentMs = g_maxPresentTimeUs / 1000.0;

            wchar_t buf[512];
            swprintf_s(buf, L"[Stats] Frames: %llu | Frame: avg=%.2fms max=%.2fms | Acquire: avg=%.2fms max=%.2fms | Present: avg=%.2fms max=%.2fms",
                       g_frameCount, avgFrameMs, maxFrameMs, avgAcquireMs, maxAcquireMs, avgPresentMs, maxPresentMs);
            LogWrite(buf);
        }
        // Reset counters
        g_frameCount = 0;
        g_totalFrameTimeUs = 0;
        g_maxFrameTimeUs = 0;
        g_totalAcquireTimeUs = 0;
        g_maxAcquireTimeUs = 0;
        g_totalPresentTimeUs = 0;
        g_maxPresentTimeUs = 0;
        g_lastStatsTime = now;
    }
}

// ── Window Proc ────────────────────────────────────────────────────────────
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        LogWrite(L"[WndProc] WM_CREATE");
        g_hwnd = hwnd;
        g_dpi = GetDpiForWindow(hwnd);
        {
            wchar_t buf[128];
            swprintf_s(buf, L"[Init] DPI: %d", g_dpi);
            LogWrite(buf);
        }
        UpdateScaledMetrics();

        // Get monitor for this window
        g_monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(g_monitor, &mi);
        {
            wchar_t buf[128];
            swprintf_s(buf, L"[Init] Monitor: (%d,%d)-(%d,%d)", mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom);
            LogWrite(buf);
        }

        // GPU on the monitor's adapter
        try {
            g_gpu = std::make_unique<island::Gpu>(island::Gpu::ForMonitor(g_monitor));
            {
                wchar_t buf[256];
                swprintf_s(buf, L"[Init] GPU: %ls", g_gpu->adapterName.c_str());
                LogWrite(buf);
            }
        } catch (const winrt::hresult_error& e) {
            LogHR(L"Gpu::ForMonitor", e.code());
            return -1;
        }

        // Create capture
        HRESULT why = S_OK;
        bool elsewhere = false;
        try {
            g_capture = island::DuplicationCapture::Create(*g_gpu, g_monitor, why, elsewhere);
            if (!g_capture) {
                LogHR(L"DuplicationCapture::Create", why);
                return -1;
            }
            LogWrite(L"[Init] Desktop Duplication capture created");
        } catch (const winrt::hresult_error& e) {
            LogHR(L"DuplicationCapture::Create", e.code());
            return -1;
        }

        // Create renderer
        try {
            g_renderer = std::make_unique<island::GlassRenderer>(*g_gpu, hwnd, g_pillWidth, g_pillHeight, true, true, false);
            LogWrite(L"[Init] GlassRenderer created");
        } catch (const winrt::hresult_error& e) {
            LogHR(L"GlassRenderer", e.code());
            return -1;
        }

        // Exclude window from Desktop Duplication
        island::SetCaptureExclusion(hwnd, false);

        // Register quit hotkey
        RegisterHotKey(hwnd, HOTKEY_QUIT, MOD_CONTROL | MOD_ALT, 'Q');

        g_initialized = true;
        g_lastStatsTime = GetTickCount64();
        LogWrite(L"[Init] ALL OK");
        return 0;
    }
    case WM_HOTKEY:
        if (wParam == HOTKEY_QUIT) PostMessage(hwnd, WM_CLOSE, 0, 0);
        return 0;
    case WM_TIMER:
        if (wParam == TIMER_ID && g_initialized) {
            RenderFrame();
        }
        return 0;
    case WM_APP + 1:  // Custom message to trigger frame
        if (g_initialized) {
            RenderFrame();
        }
        return 0;
    case WM_DPICHANGED: {
        if (!g_initialized) return 0;
        g_dpi = HIWORD(wParam);
        {
            wchar_t buf[128];
            swprintf_s(buf, L"[DPI] Changed to %d", g_dpi);
            LogWrite(buf);
        }
        UpdateScaledMetrics();
        g_renderer->Resize(g_pillWidth, g_pillHeight);
        PositionWindow();
        return 0;
    }
    case WM_DISPLAYCHANGE:
        if (g_initialized) {
            PositionWindow();
        }
        return 0;
    case WM_MOVE:
        if (g_initialized) {
            GetWindowRect(hwnd, &g_windowRect);
        }
        return 0;
    case WM_DESTROY:
        UnregisterHotKey(hwnd, HOTKEY_QUIT);
        KillTimer(hwnd, TIMER_ID);
        island::SetCaptureExclusion(hwnd, true);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

// ── Entry ──────────────────────────────────────────────────────────────────
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    LogOpen();
    LogWrite(L"===== DynamicIsland START (Stage 1: Liquid Glass) =====");

    // High-resolution timer
    QueryPerformanceFrequency(&g_qpcFreq);

    // Per-monitor DPI awareness v2
    HRESULT hr = SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(hr)) LogHR(L"SetProcessDpiAwarenessContext", hr);

    // Verify awareness context
    DPI_AWARENESS_CONTEXT ctx = GetThreadDpiAwarenessContext();
    {
        wchar_t buf[128];
        swprintf_s(buf, L"[DPI] Thread context: 0x%p", ctx);
        LogWrite(buf);
    }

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

    // Get primary monitor DPI for initial sizing
    HMONITOR primaryMon = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    UINT dpiX = 96, dpiY = 96;
    if (primaryMon) {
        GetDpiForMonitor(primaryMon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    }
    g_dpi = static_cast<int>(dpiX);
    {
        wchar_t buf[128];
        swprintf_s(buf, L"[DPI] Primary monitor DPI: %d", g_dpi);
        LogWrite(buf);
    }
    UpdateScaledMetrics();

    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int x = (screenW - g_pillWidth) / 2;
    int y = g_marginTop;

    g_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
        L"DynamicIslandClass", L"",
        WS_POPUP,
        x, y, g_pillWidth, g_pillHeight,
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

    GetWindowRect(g_hwnd, &g_windowRect);

    // Use waitable object from swap chain for VSync-paced rendering
    HANDLE frameWaitable = g_renderer ? g_renderer->FrameWaitable() : nullptr;

    // Disable timer - we'll use waitable object + MsgWaitForMultipleObjects
    // SetTimer(g_hwnd, TIMER_ID, TIMER_ELAPSE, nullptr);

    // Prime the first frame
    if (g_renderer) {
        RenderFrame();
    }

    // Message loop with frame pacing
    MSG msg;
    HANDLE waitHandles[2] = {frameWaitable, nullptr};
    if (!frameWaitable) {
        // Fallback to timer if no waitable object
        SetTimer(g_hwnd, TIMER_ID, TIMER_ELAPSE, nullptr);
        while (GetMessage(&msg, nullptr, 0, 0)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    } else {
        // VSync-paced loop using waitable object with short timeout fallback
        while (true) {
            DWORD result = MsgWaitForMultipleObjects(1, waitHandles, FALSE, 16, QS_ALLINPUT);  // 16ms max wait
            if (result == WAIT_OBJECT_0) {
                // Frame waitable signaled - render next frame
                RenderFrame();
            } else if (result == WAIT_OBJECT_0 + 1) {
                // Window message available
                if (!GetMessage(&msg, nullptr, 0, 0)) {
                    break; // WM_QUIT
                }
                TranslateMessage(&msg);
                DispatchMessage(&msg);
            } else if (result == WAIT_TIMEOUT) {
                // Timeout - render frame anyway to keep things moving
                RenderFrame();
            } else {
                // Error
                break;
            }
        }
    }

    LogClose();
    return static_cast<int>(msg.wParam);
}