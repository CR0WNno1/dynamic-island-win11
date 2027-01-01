# Dynamic Island Debugging Analysis

## Current State (2026-12-31)

**Goal**: Create a Windows 11 Dynamic Island pill app using native C++/Win32 + DirectComposition + D2D.

**Status**: App compiles and runs but **no visible pill on screen**. All init succeeds, render loop runs, but `CreateBitmapFromDxgiSurface` fails with `E_INVALIDARG (0x80070057)`.

---

## Log Summary (Latest Run)

```
[Init] DPI scale: 1.00
[Init] D3D11CreateDevice: OK
D3D11 flags: 0x00000020 (BGRA_SUPPORT=yes, DEBUG=no)
[Init] Query IDXGIDevice from D3D11 device: OK
[Init] DWriteCreateFactory: OK
[Init] CreateTextFormat: OK
[Init] D2D1CreateFactory: OK
[Init] CreateDevice (with DXGI device): OK
[Init] CreateDeviceContext: OK
[Init] DCompositionCreateDevice (with DXGI device): OK
[Init] CreateTargetForHwnd: OK
[Init] CreateVisual (root): OK
[Init] CreateVisual (content child): OK
[Init] Add content visual to root: OK
[Init] SetRoot: OK
[Init] CreateD2DBitmap for direct SetContent: OK
[Init] SetContent (D2D bitmap on content visual): OK
[Init] ALL OK
[Main] CreateWindowExW OK
FAIL: CreateBitmapFromDxgiSurface hr=0x80070057
FAIL: EndDraw D2D hr=0x80070057
```

**Key observation**: Init fully succeeds, but render fails immediately on first frame.

---

## Approaches Tried

| Approach | Result |
|----------|--------|
| Swap chain (FLIP_SEQUENTIAL) + `GetBuffer(0)` + `CreateBitmapFromDxgiSurface` | `E_INVALIDARG` on bitmap creation |
| Composition surface (`CreateSurface`) + `BeginDraw` + `CreateBitmapFromDxgiSurface` | Surface is 1024x1024 (wrong size), then `E_INVALIDARG` |
| Direct D2D bitmap (`CreateBitmap`) + `SetContent` on visual | `SetContent` fails with `E_INVALIDARG` |
| Various `D2D1_BITMAP_OPTIONS` combinations (TARGET, NONE, CANNOT_DRAW) | All fail |

---

## Core Issue: `CreateBitmapFromDxgiSurface` returns `E_INVALIDARG (0x80070057)`

**Parameters at failure:**
- Surface: `Format=87 (B8G8R8A8_UNORM)`, `Width=200`, `Height=44`
- BitmapProperties: `format=87`, `alphaMode=1 (PREMULTIPLIED)`, `options=0x1 (TARGET)`, `dpiX=96.0`, `dpiY=96.0`
- D2D context DPI: `96.0, 96.0`
- D3D11 device: Created with `D3D11_CREATE_DEVICE_BGRA_SUPPORT`
- DXGI device: QI'd from D3D11 device, passed to both DComposition and D2D

**Why this should work but doesn't:**
1. Format matches exactly (B8G8R8A8_UNORM = 87)
2. Alpha mode matches (PREMULTIPLIED = 1)
3. DPI matches (96/96)
4. D3D11 BGRA_SUPPORT flag is set
5. DXGI device is shared across D3D11, D2D, DComposition

---

## Hypotheses

### 1. Surface/backbuffer not actually created at requested size
- Swap chain reports 200x44 but backing store might be different
- Composition surface created at 200x44 but query returns 1024x1024 (internal default)

### 2. D2D bitmap options conflict
- `D2D1_BITMAP_OPTIONS_TARGET` might not be valid for surfaces from swap chain/composition
- Try `D2D1_BITMAP_OPTIONS_NONE` (also fails)

### 3. DXGI surface not compatible with D2D
- Surface from `GetBuffer(0)` on FLIP_SEQUENTIAL swap chain may not support `CreateBitmapFromDxgiSurface`
- Composition surface `BeginDraw` returns surface that D2D rejects

### 4. Missing `IDXGISurface2` or specific interface
- `CreateBitmapFromDxgiSurface` may need `IDXGISurface2` with specific flags
- The surface might be "composition-only" not "D2D-compatible"

### 5. `SetContent` with D2D bitmap is unsupported
- DirectComposition may not accept `ID2D1Bitmap1` directly via `SetContent`
- Docs suggest only `IDXGISurface`, `ICompositionSurface`, or swap chain

---

## Next Steps to Investigate

1. **Check if surface supports IDXGISurface2** - Query for `IDXGISurface2` and check `GetDesc` vs `GetDesc2`
2. **Try `CreateBitmapFromDxgiSurface` with `D2D1_BITMAP_OPTIONS_NONE`** - Already tried, same error
3. **Use `ID2D1DeviceContext::CreateBitmapFromDxgiSurface` with explicit rect** - Already doing
4. **Alternative: Render to intermediate D2D bitmap, then copy** - More complex
5. **Use composition surface but with proper size** - Surface created at 200x44 but becomes 1024x1024
6. **Check `g_compSurface->BeginDraw` with `NULL` update rect** - May allocate full surface

---

## Code State

Current approach: Direct D2D bitmap (`CreateBitmap`) + `SetContent` on content visual
- **Init succeeds** ✓
- **Render fails on first `EndDraw`** ✗

The `SetContent` with D2D bitmap returns `OK` but render fails - suggesting the visual accepts it but D2D can't use it as target.

---

## Files

- `main.cpp` - Single file app (~550 lines)
- `CMakeLists.txt` - MSVC build config
- `build-direct.ps1` - Build script
- `dynamic_island.log` - File logger at `%TEMP%`

---

## Key Constants

```cpp
PILL_WIDTH = 200
PILL_HEIGHT = 44
CORNER_RADIUS = 22
TIMER_ELAPSE = 16ms (~60fps)
```

---

## Window Styles

```cpp
WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP
WS_POPUP
```

No `WS_EX_LAYERED` - conflicts with composition swap chain.

---

## Next Debug Action

Add more logging to:
1. Query `IDXGISurface2` from backbuffer/surface
2. Check surface `GetDesc2` for flags
3. Try creating bitmap with `D2D1_BITMAP_OPTIONS_CANNOT_DRAW` + separate render target
4. Verify D2D device context is valid after `SetTarget`