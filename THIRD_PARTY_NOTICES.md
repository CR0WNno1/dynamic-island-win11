# Third-Party Notices

## Atrium Desktop

**Source**: https://github.com/wynter-yaxley/atrium-desktop  
**License**: MIT License  
**Copyright**: (c) 2026 wynter-yaxley and Atrium Desktop contributors

### Adapted Components

This project (dynamic-island-win11) adapts the following concepts and implementation details from Atrium Desktop:

1. **Glass HLSL Shader Math** (`shaders/glass.hlsl`)
   - Signed-distance field pill shape with continuous G3 curvature corners
   - Refraction, dispersion, blur, highlight, shadow, tint parameters
   - Liquid glass visual model (realistic physics-based glass simulation)

2. **Corner Profile Mathematics** (`corner_profile.h`)
   - G3 continuous curvature corner interpolation
   - Shared CPU/GPU corner math for consistent shape rendering

3. **DXGI Desktop Duplication Capture Pattern** (`capture.h`, `capture.cpp`)
   - Desktop Duplication API for real-time backdrop capture
   - `WCA_EXCLUDED_FROM_DDA` (attribute 24) via `SetWindowCompositionAttribute` to exclude own window from capture
   - `SetWindowDisplayAffinity` with `WDA_EXCLUDEFROMCAPTURE` for screenshot exclusion
   - Multi-format support (SDR B8G8R8A8_UNORM, HDR R16G16B16A16_FLOAT)
   - Color space detection (PQ/HDR, sRGB)

4. **DirectComposition Swap Chain Architecture** (`glass_renderer.h`, `glass_renderer.cpp`)
   - DirectComposition visual tree with swap chain presentation
   - Mip-chain generation for efficient blur sampling
   - Luminance readback via compute shader for auto-exposure

5. **Glass Panel Definition** (`glass_panel.h`)
   - Shape parameter struct for pill geometry

### License Text

```
MIT License

Copyright (c) 2026 wynter-yaxley and Atrium Desktop contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## Windows SDK / System Libraries

This project uses Microsoft Windows SDK APIs (DirectX, DirectComposition, DXGI, DWM, etc.) which are subject to Microsoft's licensing terms. No additional attribution required beyond standard Windows development practices.