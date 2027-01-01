# Progress: Windows Dynamic Island Pill App

## Status
**Phase 1 complete** — spec locked, stack chosen, planning files initialized.

## Files Created
- `task_plan.md` — 3 milestones, stack rationale, DWM caveats
- `findings.md` — technical validation, hit-region approach, animation math, system metrics APIs
- `progress.md` — this file

## Next Action
**Milestone 1 code complete** — `CMakeLists.txt` + `main.cpp` created.

### Build Requirements
- **Compiler**: MSVC (Visual Studio 2022 17.x) — `cl.exe`
- **SDK**: Windows 10 SDK 10.0.19041.0+ (DirectComposition/DirectWrite/DXGI headers)
- **CMake**: 3.20+, Ninja or VS generator
- **Arch**: x64

### Build Commands
```powershell
cd dynamic_island
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```
Output: `build/Release/DynamicIsland.exe`

### M1 Features Implemented
- Frameless `WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW` pill window
- DirectComposition device + swap chain + root visual
- DirectWrite text format (Segoe UI, centered) for live clock
- Per-frame clock render via D2D on composition surface
- Dynamic `HRGN` (`CreateRoundRectRgn`) via `SetWindowRgn` — outside clicks pass through
- `WM_NCHITTEST` + HRGN returns `HTTRANSPARENT` outside pill
- Timer-driven render loop (~60fps)
- Per-monitor DPI v2 awareness

### Next: Verify Visually
Run exe → `Win+Shift+S` capture pill → `Alt+V` paste here.