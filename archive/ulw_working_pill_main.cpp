#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <dwmapi.h>
#include <chrono>
#include <ctime>
#include <string>
#include <memory>
#include <algorithm>

#pragma comment(lib, "dwmapi.lib")

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")

// ── Constants ──────────────────────────────────────────────────────────────
constexpr int LOGICAL_PILL_WIDTH   = 200;
constexpr int LOGICAL_PILL_HEIGHT  = 44;
constexpr int LOGICAL_EXPANDED_WIDTH  = 480;
constexpr int LOGICAL_EXPANDED_HEIGHT = 180;
constexpr int LOGICAL_CORNER_RADIUS = 22;
constexpr int LOGICAL_EXPANDED_RADIUS = 24;
constexpr int LOGICAL_MARGIN_TOP    = 8;
constexpr UINT  TIMER_ID            = 1;
constexpr UINT  TIMER_ELAPSE        = 16; // ~60fps
constexpr UINT  HOTKEY_TOGGLE_CLICK = 1;
constexpr UINT  HOTKEY_QUIT         = 2;

// Spring animation constants - tuned for fluid liquid glass feel
constexpr float SPRING_TENSION = 150.0f;  // slightly softer
constexpr float SPRING_DAMPING = 18.0f;   // more damping for smoother settle
constexpr float SPRING_MASS = 1.0f;
constexpr float SPRING_VELOCITY_THRESHOLD = 0.3f;  // tighter settle
constexpr float SPRING_POSITION_THRESHOLD = 0.3f;

// ── File Logger ────────────────────────────────────────────────────────────
HANDLE g_logFile = INVALID_HANDLE_VALUE;
DWORD g_lastLogTick = 0;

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
ULONG_PTR g_gdiplusToken = 0;
bool g_initialized = false;
bool g_clickThrough = false; // WS_EX_TRANSPARENT toggles this - OFF by default for hover
bool g_hovered = false;       // cursor polling hover state

int g_dpi = 96;
int g_pillWidth = LOGICAL_PILL_WIDTH;
int g_pillHeight = LOGICAL_PILL_HEIGHT;
int g_cornerRadius = LOGICAL_CORNER_RADIUS;
int g_marginTop = LOGICAL_MARGIN_TOP;

// DIBSection for UpdateLayeredWindow
HBITMAP g_dib = nullptr;
void* g_dibBits = nullptr;
BITMAPINFO g_bmi = {};

// ── Animation State ────────────────────────────────────────────────────────
enum class IslandState { Collapsed, Expanding, Expanded, Collapsing };
IslandState g_state = IslandState::Collapsed;

struct Spring {
    float position = 0.0f;  // 0 = collapsed, 1 = expanded
    float velocity = 0.0f;
    float target = 0.0f;
};

Spring g_spring;
bool g_animating = false;
DWORD g_lastFrameTime = 0;

// Expanded content metrics
int g_expandedWidth = LOGICAL_EXPANDED_WIDTH;
int g_expandedHeight = LOGICAL_EXPANDED_HEIGHT;
int g_expandedRadius = LOGICAL_EXPANDED_RADIUS;


// ── Forward declarations ───────────────────────────────────────────────────
void DrawExpandedContent(Gdiplus::Graphics& g, int width, int height, int radius);
float GetCpuUsage();

// ── Helpers ────────────────────────────────────────────────────────────────
std::wstring GetClockString() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm; localtime_s(&tm, &t);
    wchar_t buf[16];
    std::wcsftime(buf, 16, L"%H:%M", &tm);
    return buf;
}

void UpdateScaledMetrics() {
    g_pillWidth = MulDiv(LOGICAL_PILL_WIDTH, g_dpi, 96);
    g_pillHeight = MulDiv(LOGICAL_PILL_HEIGHT, g_dpi, 96);
    g_cornerRadius = MulDiv(LOGICAL_CORNER_RADIUS, g_dpi, 96);
    g_marginTop = MulDiv(LOGICAL_MARGIN_TOP, g_dpi, 96);
    g_expandedWidth = MulDiv(LOGICAL_EXPANDED_WIDTH, g_dpi, 96);
    g_expandedHeight = MulDiv(LOGICAL_EXPANDED_HEIGHT, g_dpi, 96);
    g_expandedRadius = MulDiv(LOGICAL_EXPANDED_RADIUS, g_dpi, 96);
}

void UpdateSpring(float dt) {
    // Spring physics: F = -k*x - c*v
    float displacement = g_spring.position - g_spring.target;
    float acceleration = (-SPRING_TENSION * displacement - SPRING_DAMPING * g_spring.velocity) / SPRING_MASS;

    g_spring.velocity += acceleration * dt;
    g_spring.position += g_spring.velocity * dt;

    // Clamp position to [0, 1]
    if (g_spring.position < 0.0f) {
        g_spring.position = 0.0f;
        g_spring.velocity = 0.0f;
    } else if (g_spring.position > 1.0f) {
        g_spring.position = 1.0f;
        g_spring.velocity = 0.0f;
    }

    // Check if settled
    displacement = g_spring.position - g_spring.target;
    if (fabsf(g_spring.velocity) < SPRING_VELOCITY_THRESHOLD &&
        fabsf(displacement) < SPRING_POSITION_THRESHOLD) {
        g_spring.position = g_spring.target;
        g_spring.velocity = 0.0f;
        g_animating = false;
    }
}

float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

int InterpolatedWidth() {
    return static_cast<int>(Lerp(static_cast<float>(g_pillWidth), static_cast<float>(g_expandedWidth), g_spring.position));
}

int InterpolatedHeight() {
    return static_cast<int>(Lerp(static_cast<float>(g_pillHeight), static_cast<float>(g_expandedHeight), g_spring.position));
}

int InterpolatedRadius() {
    return static_cast<int>(Lerp(static_cast<float>(g_cornerRadius), static_cast<float>(g_expandedRadius), g_spring.position));
}

void SetExpandedTarget(bool expanded) {
    g_spring.target = expanded ? 1.0f : 0.0f;
    if (!g_animating) {
        g_animating = true;
        g_lastFrameTime = GetTickCount();
    }
    // Update state
    if (expanded) {
        g_state = (g_spring.position > 0.5f) ? IslandState::Expanded : IslandState::Expanding;
    } else {
        g_state = (g_spring.position < 0.5f) ? IslandState::Collapsed : IslandState::Collapsing;
    }
}

bool CreateDIBSectionForWindow() {
    if (g_dib) {
        DeleteObject(g_dib);
        g_dib = nullptr;
        g_dibBits = nullptr;
    }

    // Use max size for DIB so we don't need to recreate during animation
    int maxWidth = std::max(g_pillWidth, g_expandedWidth);
    int maxHeight = std::max(g_pillHeight, g_expandedHeight);

    ZeroMemory(&g_bmi, sizeof(g_bmi));
    g_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    g_bmi.bmiHeader.biWidth = maxWidth;
    g_bmi.bmiHeader.biHeight = -maxHeight; // top-down
    g_bmi.bmiHeader.biPlanes = 1;
    g_bmi.bmiHeader.biBitCount = 32;
    g_bmi.bmiHeader.biCompression = BI_RGB;

    HDC hdcScreen = GetDC(nullptr);
    g_dib = CreateDIBSection(hdcScreen, &g_bmi, DIB_RGB_COLORS, &g_dibBits, nullptr, 0);
    ReleaseDC(nullptr, hdcScreen);

    if (!g_dib || !g_dibBits) {
        LogErr(L"CreateDIBSection");
        return false;
    }
    return true;
}

void DrawPill(Gdiplus::Graphics& g, int width, int height, int radius) {
    using namespace Gdiplus;

    // Clear to transparent
    g.Clear(Color(0, 0, 0, 0));

    // Pill path
    GraphicsPath path;
    RectF bounds(0, 0, static_cast<REAL>(width), static_cast<REAL>(height));
    REAL r = static_cast<REAL>(radius);
    REAL d = r * 2;
    path.AddArc(0.0f, 0.0f, d, d, 180.0f, 90.0f);
    path.AddArc(bounds.Width - d, 0.0f, d, d, 270.0f, 90.0f);
    path.AddArc(bounds.Width - d, bounds.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(0.0f, bounds.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();

    // Base alpha - higher when expanded
    int baseAlpha = static_cast<int>(140 + 100 * g_spring.position); // 140 -> 240

    // --- Liquid glass: frosted dark gradient fill ---
    // Vertical gradient: darker at top, slightly lighter at bottom (frosted glass)
    RectF gradRect(bounds.X, bounds.Y, bounds.Width, bounds.Height);
    Color blendColors[3] = {
        Color(static_cast<BYTE>(baseAlpha), 10, 10, 14),   // top - very dark
        Color(static_cast<BYTE>(baseAlpha * 0.85f), 16, 16, 22), // mid
        Color(static_cast<BYTE>(baseAlpha * 0.95f), 12, 12, 18)  // bottom
    };
    REAL blendPositions[3] = { 0.0f, 0.5f, 1.0f };
    LinearGradientBrush gradBrush(gradRect, Color(0,0,0,0), Color(0,0,0,0), LinearGradientModeVertical);
    gradBrush.SetInterpolationColors(blendColors, blendPositions, 3);
    g.FillPath(&gradBrush, &path);

    // --- Subtle top-edge specular highlight (inner glow) ---
    // Thin line along top edge, fading downward
    GraphicsPath highlightPath;
    REAL highlightHeight = height * 0.15f;
    RectF highlightBounds(0, 0, bounds.Width, highlightHeight);
    REAL hr = r * 0.5f;
    REAL hd = hr * 2;
    highlightPath.AddArc(0.0f, 0.0f, hd, hd, 180.0f, 90.0f);
    highlightPath.AddArc(highlightBounds.Width - hd, 0.0f, hd, hd, 270.0f, 90.0f);
    highlightPath.AddLine(highlightBounds.Width, highlightHeight, 0.0f, highlightHeight);
    highlightPath.CloseFigure();

    Color highlightColors[2] = {
        Color(static_cast<BYTE>(60 * g_spring.position), 255, 255, 255), // top - white specular
        Color(0, 255, 255, 255) // bottom - fade to transparent
    };
    REAL highlightPositions[2] = { 0.0f, 1.0f };
    LinearGradientBrush highlightBrush(highlightBounds, Color(0,0,0,0), Color(0,0,0,0), LinearGradientModeVertical);
    highlightBrush.SetInterpolationColors(highlightColors, highlightPositions, 2);
    g.FillPath(&highlightBrush, &highlightPath);

    // --- Softer thin rim border (liquid glass edge) ---
    int borderAlpha = static_cast<int>(80 + 100 * g_spring.position);
    Pen borderPen(Color(borderAlpha, 80, 100, 130), 1.0f); // thinner, cooler tone
    g.DrawPath(&borderPen, &path);

    // --- Inner subtle border for depth (1px inset) ---
    GraphicsPath innerPath;
    REAL inset = 1.0f;
    RectF innerBounds(inset, inset, bounds.Width - 2*inset, bounds.Height - 2*inset);
    REAL ir = r - inset;
    REAL id = ir * 2;
    if (ir > 0) {
        innerPath.AddArc(innerBounds.X, innerBounds.Y, id, id, 180.0f, 90.0f);
        innerPath.AddArc(innerBounds.X + innerBounds.Width - id, innerBounds.Y, id, id, 270.0f, 90.0f);
        innerPath.AddArc(innerBounds.X + innerBounds.Width - id, innerBounds.Y + innerBounds.Height - id, id, id, 0.0f, 90.0f);
        innerPath.AddArc(innerBounds.X, innerBounds.Y + innerBounds.Height - id, id, id, 90.0f, 90.0f);
        innerPath.CloseFigure();
        Pen innerPen(Color(static_cast<BYTE>(30 * g_spring.position), 40, 60, 90), 0.5f);
        g.DrawPath(&innerPen, &innerPath);
    }

    // Clock text (always centered in collapsed portion)
    FontFamily ff(L"Segoe UI");
    float fontSize = static_cast<REAL>(g_pillHeight * 0.5);
    Font font(&ff, fontSize, FontStyleRegular, UnitPixel);
    SolidBrush textBrush(Color(255, 255, 255, 255));
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentCenter);
    fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);

    // Clock centered in the left portion (collapsed width area)
    RectF clockRect(0, 0, static_cast<REAL>(g_pillWidth), static_cast<REAL>(g_pillHeight));
    auto clockStr = GetClockString();
    g.DrawString(clockStr.c_str(), -1, &font, clockRect, &fmt, &textBrush);

    // Expanded content - system info
    if (g_spring.position > 0.1f) {
        DrawExpandedContent(g, width, height, radius);
    }
}

void DrawExpandedContent(Gdiplus::Graphics& g, int width, int height, int radius) {
    using namespace Gdiplus;

    FontFamily ff(L"Segoe UI");
    SolidBrush textBrush(Color(255, 220, 220, 230));
    StringFormat fmtLeft;
    fmtLeft.SetAlignment(StringAlignmentNear);
    fmtLeft.SetLineAlignment(StringAlignmentNear);

    StringFormat fmtCenter;
    fmtCenter.SetAlignment(StringAlignmentCenter);
    fmtCenter.SetLineAlignment(StringAlignmentNear);

    int startX = g_pillWidth + 20;
    int contentWidth = width - g_pillWidth - 40;
    if (contentWidth < 100) return; // Not enough space yet

    // CPU usage
    static float cpuUsage = 0.0f;
    static DWORD lastCpuUpdate = 0;
    DWORD now = GetTickCount();
    if (now - lastCpuUpdate > 1000) {
        cpuUsage = GetCpuUsage();
        lastCpuUpdate = now;
    }

    // RAM usage
    MEMORYSTATUSEX memInfo;
    memInfo.dwLength = sizeof(memInfo);
    GlobalMemoryStatusEx(&memInfo);
    float ramPercent = (float)memInfo.dwMemoryLoad;

    // Battery (if laptop)
    SYSTEM_POWER_STATUS powerStatus;
    bool hasBattery = GetSystemPowerStatus(&powerStatus) && powerStatus.BatteryFlag != 128;

    float y = 12.0f;
    float lineHeight = 22.0f;
    float smallFontSize = 13.0f * (g_dpi / 96.0f);
    Font smallFont(&ff, smallFontSize, FontStyleRegular, UnitPixel);

    // CPU
    wchar_t cpuStr[64];
    swprintf_s(cpuStr, L"CPU: %.0f%%", cpuUsage);
    g.DrawString(cpuStr, -1, &smallFont, RectF(startX, y, contentWidth, lineHeight), &fmtLeft, &textBrush);
    y += lineHeight;

    // RAM
    wchar_t ramStr[64];
    swprintf_s(ramStr, L"RAM: %.0f%%", ramPercent);
    g.DrawString(ramStr, -1, &smallFont, RectF(startX, y, contentWidth, lineHeight), &fmtLeft, &textBrush);
    y += lineHeight;

    // Battery
    if (hasBattery) {
        wchar_t batStr[64];
        int batLife = powerStatus.BatteryLifePercent;
        if (batLife > 100) batLife = 100;
        const wchar_t* state = (powerStatus.ACLineStatus == 1) ? L" (charging)" : L"";
        swprintf_s(batStr, L"Battery: %d%%%ls", batLife, state);
        g.DrawString(batStr, -1, &smallFont, RectF(startX, y, contentWidth, lineHeight), &fmtLeft, &textBrush);
        y += lineHeight;
    }

    // Volume (placeholder)
    wchar_t volStr[64];
    swprintf_s(volStr, L"Volume: --%%");
    g.DrawString(volStr, -1, &smallFont, RectF(startX, y, contentWidth, lineHeight), &fmtLeft, &textBrush);
}

float GetCpuUsage() {
    static ULARGE_INTEGER lastIdleTime = {0}, lastKernelTime = {0}, lastUserTime = {0};
    static bool firstCall = true;

    FILETIME idleTime, kernelTime, userTime;
    if (!GetSystemTimes(&idleTime, &kernelTime, &userTime)) return 0.0f;

    ULARGE_INTEGER idle, kernel, user;
    idle.LowPart = idleTime.dwLowDateTime; idle.HighPart = idleTime.dwHighDateTime;
    kernel.LowPart = kernelTime.dwLowDateTime; kernel.HighPart = kernelTime.dwHighDateTime;
    user.LowPart = userTime.dwLowDateTime; user.HighPart = userTime.dwHighDateTime;

    if (firstCall) {
        lastIdleTime = idle;
        lastKernelTime = kernel;
        lastUserTime = user;
        firstCall = false;
        return 0.0f;
    }

    ULONGLONG idleDiff = idle.QuadPart - lastIdleTime.QuadPart;
    ULONGLONG kernelDiff = kernel.QuadPart - lastKernelTime.QuadPart;
    ULONGLONG userDiff = user.QuadPart - lastUserTime.QuadPart;
    ULONGLONG totalDiff = kernelDiff + userDiff;

    lastIdleTime = idle;
    lastKernelTime = kernel;
    lastUserTime = user;

    if (totalDiff == 0) return 0.0f;
    float usage = 100.0f * (1.0f - (float)idleDiff / (float)totalDiff);
    return std::min(std::max(usage, 0.0f), 100.0f);
}

void PremultiplyAlpha(int width, int height) {
    // Convert straight ARGB to premultiplied ARGB in place
    uint32_t* pixels = static_cast<uint32_t*>(g_dibBits);
    int totalPixels = width * height;
    for (int i = 0; i < totalPixels; ++i) {
        uint32_t px = pixels[i];
        uint8_t a = (px >> 24) & 0xFF;
        if (a == 0) {
            pixels[i] = 0; // fully transparent -> black premultiplied
        } else if (a != 255) {
            uint8_t r = (px >> 16) & 0xFF;
            uint8_t g_ = (px >> 8) & 0xFF;
            uint8_t b = px & 0xFF;
            r = (r * a + 127) / 255;
            g_ = (g_ * a + 127) / 255;
            b = (b * a + 127) / 255;
            pixels[i] = (a << 24) | (r << 16) | (g_ << 8) | b;
        }
    }
}

void RenderAndPresent() {
    if (!g_dib || !g_dibBits) return;

    // Update spring animation
    if (g_animating) {
        DWORD now = GetTickCount();
        float dt = (now - g_lastFrameTime) / 1000.0f; // seconds
        g_lastFrameTime = now;
        if (dt > 0.05f) dt = 0.05f; // clamp large jumps
        UpdateSpring(dt);
    }

    int curWidth = InterpolatedWidth();
    int curHeight = InterpolatedHeight();
    int curRadius = InterpolatedRadius();

    // Wrap DIB in GDI+ Bitmap (use max DIB size, but draw in current size)
    int maxWidth = std::max(g_pillWidth, g_expandedWidth);
    int maxHeight = std::max(g_pillHeight, g_expandedHeight);
    Gdiplus::Bitmap bitmap(maxWidth, maxHeight, maxWidth * 4,
                           PixelFormat32bppARGB, static_cast<BYTE*>(g_dibBits));
    Gdiplus::Graphics gfx(&bitmap);
    gfx.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    gfx.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

    DrawPill(gfx, curWidth, curHeight, curRadius);

    // Premultiply for UpdateLayeredWindow
    PremultiplyAlpha(maxWidth, maxHeight);

    // Present via UpdateLayeredWindow
    HDC hdcScreen = GetDC(nullptr);
    HDC hdcMem = CreateCompatibleDC(hdcScreen);
    HBITMAP hOldBmp = static_cast<HBITMAP>(SelectObject(hdcMem, g_dib));

    SIZE size = { curWidth, curHeight };
    POINT ptSrc = { 0, 0 };

    // Window position - top center, adjust X for width change
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    POINT ptDest = {
        (screenW - curWidth) / 2,
        g_marginTop
    };

    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    BOOL ok = UpdateLayeredWindow(g_hwnd, hdcScreen, &ptDest, &size, hdcMem, &ptSrc, 0, &bf, ULW_ALPHA);

    SelectObject(hdcMem, hOldBmp);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScreen);

    if (!ok) {
        LogErr(L"UpdateLayeredWindow");
    } else {
        // Log window rect once per second
        DWORD now = GetTickCount();
        if (now - g_lastLogTick > 1000) {
            RECT wr;
            GetWindowRect(g_hwnd, &wr);
            wchar_t buf[128];
            swprintf_s(buf, L"Window rect: (%d,%d)-(%d,%d) size=%dx%d spring=%.2f", wr.left, wr.top, wr.right, wr.bottom, wr.right-wr.left, wr.bottom-wr.top, g_spring.position);
            LogWrite(buf);
            g_lastLogTick = now;
        }
    }
}

void PositionWindow() {
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    int x = (screenW - g_pillWidth) / 2;
    int y = g_marginTop;
    SetWindowPos(g_hwnd, HWND_TOPMOST, x, y, g_pillWidth, g_pillHeight, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void UpdateHitRegion() {
    // No-op: cursor polling handles hover, not window region
}

void CheckHover() {
    POINT pt;
    GetCursorPos(&pt);
    RECT rc;
    GetWindowRect(g_hwnd, &rc);
    // Add small padding when expanded to avoid flicker at edges
    int pad = (g_spring.position > 0.5f) ? 4 : 0;
    rc.left -= pad; rc.top -= pad; rc.right += pad; rc.bottom += pad;

    bool inside = PtInRect(&rc, pt);
    // Debug log every 2 seconds
    static DWORD lastDbg = 0;
    DWORD now = GetTickCount();
    if (now - lastDbg > 2000) {
        wchar_t buf[256];
        swprintf_s(buf, L"CHECKHOVER: inside=%d clickThru=%d pt=(%d,%d) rc=(%d,%d)-(%d,%d) spring=%.2f",
                   inside, g_clickThrough, pt.x, pt.y, rc.left, rc.top, rc.right, rc.bottom, g_spring.position);
        LogWrite(buf);
        lastDbg = now;
    }
    if (inside != g_hovered) {
        g_hovered = inside;
        wchar_t buf[256];
        swprintf_s(buf, L"HOVER: %d pt=(%d,%d) rc=(%d,%d)-(%d,%d) spring=%.2f",
                   inside, pt.x, pt.y, rc.left, rc.top, rc.right, rc.bottom, g_spring.position);
        LogWrite(buf);
        if (inside && !g_clickThrough) {
            SetExpandedTarget(true);
        } else if (!inside && !g_clickThrough) {
            SetExpandedTarget(false);
        }
    }
}

void ToggleClickThrough() {
    g_clickThrough = !g_clickThrough;
    LONG exStyle = GetWindowLong(g_hwnd, GWL_EXSTYLE);
    if (g_clickThrough) {
        exStyle |= WS_EX_TRANSPARENT;
        LogWrite(L"Click-through: ON");
    } else {
        exStyle &= ~WS_EX_TRANSPARENT;
        LogWrite(L"Click-through: OFF");
    }
    SetWindowLong(g_hwnd, GWL_EXSTYLE, exStyle);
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
        if (!CreateDIBSectionForWindow()) return -1;
        RegisterHotKey(hwnd, HOTKEY_TOGGLE_CLICK, MOD_CONTROL | MOD_ALT, 'T');
        RegisterHotKey(hwnd, HOTKEY_QUIT, MOD_CONTROL | MOD_ALT, 'Q');

        // Try DWM blur-behind (mica/acrylic-like) - may not work with UpdateLayeredWindow
        DWM_BLURBEHIND bb = { 0 };
        bb.dwFlags = DWM_BB_ENABLE;
        bb.fEnable = TRUE;
        bb.hRgnBlur = nullptr; // entire window
        HRESULT hr = DwmEnableBlurBehindWindow(hwnd, &bb);
        if (FAILED(hr)) {
            LogHR(L"DwmEnableBlurBehindWindow", hr);
        } else {
            LogWrite(L"DWM blur-behind: ENABLED");
        }

        g_initialized = true;
        LogWrite(L"[Init] ALL OK");
        return 0;
    }
    case WM_HOTKEY:
        if (wParam == HOTKEY_TOGGLE_CLICK) ToggleClickThrough();
        else if (wParam == HOTKEY_QUIT) PostMessage(hwnd, WM_CLOSE, 0, 0);
        return 0;
    case WM_TIMER:
        if (wParam == TIMER_ID && g_initialized) {
            CheckHover();
            RenderAndPresent();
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
        CreateDIBSectionForWindow();
        PositionWindow();
        RenderAndPresent();
        return 0;
    }
    case WM_DISPLAYCHANGE:
        if (g_initialized) {
            PositionWindow();
            RenderAndPresent();
        }
        return 0;
    case WM_DESTROY:
        UnregisterHotKey(hwnd, HOTKEY_TOGGLE_CLICK);
        UnregisterHotKey(hwnd, HOTKEY_QUIT);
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

    // Per-monitor DPI awareness v2
    HRESULT hr = SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(hr)) LogHR(L"SetProcessDpiAwarenessContext", hr);

    // GDI+ startup
    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    Gdiplus::GdiplusStartup(&g_gdiplusToken, &gdiplusStartupInput, nullptr);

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

    // Initial metrics from primary monitor
    g_dpi = GetDpiForSystem();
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

    // Show window (layered, so it's transparent until first UpdateLayeredWindow)
    ShowWindow(g_hwnd, nCmdShow);
    UpdateWindow(g_hwnd);

    // Initial render
    RenderAndPresent();

    // Start animation timer
    SetTimer(g_hwnd, TIMER_ID, TIMER_ELAPSE, nullptr);

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    // Cleanup
    if (g_dib) DeleteObject(g_dib);
    Gdiplus::GdiplusShutdown(g_gdiplusToken);
    LogClose();
    return static_cast<int>(msg.wParam);
}