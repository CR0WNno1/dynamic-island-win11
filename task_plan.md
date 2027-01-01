# Task Plan: Windows Dynamic Island Pill App

## Stack Decision
**C++/Win32 + DirectComposition** — native, low RAM/latency, GPU-accelerated. Win32 layered window (`WS_EX_LAYERED`) + DirectComposition for liquid-glass effect. Dynamic hit-region via `SetWindowRgn`/`UpdateLayeredWindow` so transparent areas never block clicks.

## DWM / Liquid-Glass Caveats
- `DWMWA_SYSTEMBACKDROP_TYPE` (`Mica`/`Acrylic`) only on opaque windows; pill needs per-pixel alpha
- Use DirectComposition `IDCompositionSurface` + `CreateColorBrush` with alpha for glass look
- Hit-test: compute pill path (rounded rect), create `HRGN` each frame, `SetWindowRgn` — outside clicks pass through
- DPI: handle `WM_DPICHANGED`, scale hit-region accordingly

## Milestones

### M1: Skeleton Pill (Week 1)
- Frameless always-on-top window (`WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT` initially)
- DirectComposition device/swap chain bound to HWND
- Live clock text via DirectWrite on composition surface
- Dynamic rounded-rect `HRGN` matching pill visual bounds
- Click-through verified: clicks outside pill reach desktop

### M2: Spring Expansion (Week 1-2)
- Hover/click detection via `WM_MOUSEMOVE`/`WM_LBUTTONDOWN` inside hit-region
- Spring animation (mass-spring-damper) morphing pill width/height
- Expanded content slots: CPU, RAM, network, volume placeholders
- Smooth collapse on mouse leave + debounce

### M3: Polish & System Integration (Week 2)
- Real system metrics (PDH/WMI for CPU/RAM, `IAudioEndpointVolume` for volume)
- Liquid-glass shader: frosted glass + subtle border highlight via DirectComposition effects
- Auto-start (Run key), tray icon for quit/settings
- Multi-monitor: pill on primary, centered top