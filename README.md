# dynamic-island-win11

A native Windows 11 Dynamic Island overlay — frameless, always-on-top pill with liquid glass refraction, live backdrop capture, and spring-physics expansion.

![Stage 1](docs/stage1-preview.png)

## Status: Stage 1 Complete

**Current**: Minimal refractive pill spike — static pill at top-center showing live desktop backdrop through liquid glass shader (refraction, dispersion, blur, highlight).

**Upcoming**:
- Stage 2: Hover-expand spring animation + system widgets (CPU, RAM, Battery, Volume)
- Stage 3: Media/weather/tray integration, HDR normalization, auto-start, tray icon

## Architecture

- **Language**: C++20 (MSVC)
- **Graphics**: DirectComposition swap chain + HLSL shaders
- **Capture**: DXGI Desktop Duplication (excludes own window via `WCA_EXCLUDED_FROM_DDA`)
- **Shape**: G3 continuous-curvature pill corners (shared CPU/GPU math)
- **DPI**: Per-monitor DPI awareness v2
- **Hit-testing**: `WS_EX_TRANSPARENT` + cursor polling (no WM_MOUSEMOVE)

## Build Instructions

### Prerequisites
- Visual Studio 2022 17.8+ or Build Tools with MSVC v143+
- Windows 10 SDK 10.0.19041+
- CMake 3.20+

### Quick Build (PowerShell)
```powershell
# Debug build
.\build-direct.ps1

# Release build
.\build-direct.ps1 -Config Release
```

### Manual CMake
```bash
cmake -B build-dbg -G "Visual Studio 18 2026" -DCMAKE_BUILD_TYPE=Debug
cmake --build build-dbg --config Debug
# or Release
cmake --build build-dbg --config Release
```

Output: `build-dbg/Debug/DynamicIsland.exe` (or `Release/DynamicIsland.exe`)

### Run
```powershell
# From build directory
.\build-dbg\Debug\DynamicIsland.exe
```
- Pill appears at top-center of primary monitor
- `Ctrl+Alt+Q` — quit
- Log: `%TEMP%\dynamic_island.log`

## Hotkeys

| Key | Action |
|-----|--------|
| `Ctrl+Alt+Q` | Quit application |

## Acknowledgements

This project adapts core rendering and capture techniques from **[Atrium Desktop](https://github.com/wynter-yaxley/atrium-desktop)** by wynter-yaxley and contributors (MIT License).

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for detailed attribution of adapted components:
- Liquid glass HLSL shader mathematics
- G3 continuous curvature corner profile
- DXGI Desktop Duplication capture with window exclusion
- DirectComposition swap chain architecture

## License

This project is licensed under the MIT License — see [LICENSE](LICENSE) for details.

Third-party components retain their original licenses as documented in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).