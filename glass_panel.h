// Glass shape definition for the pill.
#pragma once

#include <windows.h>

#include <vector>

namespace island {

struct GlassShape {
    float left = 0, top = 0, right = 0, bottom = 0;
    float radius = 0;
    float fade = 0;
    float rotate = 0;
    float inset = 0;
};

struct GlassPanel {
    HWND hwnd = nullptr;
    RECT window{};
    int bufferW = 0, bufferH = 0;
    float inset = 0;
    float radius = 0;
    std::vector<GlassShape> shapes;
    bool visible = false;
    bool desktop = false;
    bool animating = false;
    unsigned pop = 0;
    bool popOpen = true;
    float popX = 0, popY = 0;
    unsigned gen = 0;
    unsigned shown = 0;
    POINT offset{};
};

} // namespace island