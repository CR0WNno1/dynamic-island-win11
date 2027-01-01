# Findings: Windows Dynamic Island Pill App

## Stack Validation
- **C++/Win32 + DirectComposition** confirmed: lowest overhead, full per-pixel alpha control, GPU path
- `WS_EX_LAYERED` + `WS_EX_TOPMOST` + `WS_EX_TRANSPARENT` (temporarily) for click-through; remove `WS_EX_TRANSPARENT` when expanded so pill receives input
- `SetWindowRgn` with dynamic `HRGN` (rounded rect) = exact hit-region. Recreate on resize/animation frame
- DirectWrite for text rendering on `IDCompositionSurface` — no GDI, no airspace issues

## DWM / Liquid Glass
- `DWMWA_SYSTEMBACKDROP_TYPE` (Mica/Acrylic) requires opaque window → **not usable** for pill shape
- Alternative: DirectComposition `GaussianBlurEffect` + `ArithmeticCompositeEffect` on backdrop bitmap → frosted glass
- Capture backdrop via `IDCompositionDesktopDevice::CreateSurfaceFromHwnd` (Win10 1809+) or `DwmGetWindowAttribute` + `BitBlt`
- Border highlight: thin `IDCompositionRectangleGeometry` with gradient brush at pill edge

## Hit-Region Details
- `CreateRoundRectRgn(x, y, w, h, radius, radius)` each frame
- `SetWindowRgn(hwnd, hrgn, TRUE)` — OS owns region after, don't delete
- On high DPI: scale coords by `GetDpiForWindow` / 96.0f
- `WS_EX_TRANSPARENT` makes window fully click-through; toggle off when expanded, on when collapsed

## Animation
- Mass-spring-damper: `x'' + 2ζωx' + ω²x = 0` → discrete: `v += (target - x) * stiffness - v * damping; x += v`
- Stiffness ~180, damping ~14 for snappy "liquid" feel
- Run on `WM_TIMER` (16ms) or `RequestAnimationFrame`-style loop via `SetTimer`

## System Metrics
- CPU/RAM: `PdhOpenQuery` + `PdhAddCounter` (`\Processor(_Total)\% Processor Time`, `\Memory\Available MBytes`)
- Volume: `IAudioEndpointVolume` via `MMDeviceEnumerator`
- Network: `GetIfTable2` + delta bytes/sec