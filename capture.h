// DXGI Desktop Duplication backdrop capture. Excludes our window via WCA_EXCLUDED_FROM_DDA.
#pragma once

#include "gpu.h"

#include <winrt/base.h>

#include <memory>

namespace island {

struct MonitorColorInfo {
    bool advancedColor = false;
    bool hdr = false;
    float sdrWhiteScale = 1.0f;
};

inline MonitorColorInfo ResolveMonitorColorInfo(bool advancedColorEnabled, bool wideColorEnforced, ULONG rawSdrWhiteLevel)
{
    MonitorColorInfo info;
    info.advancedColor = advancedColorEnabled;
    info.hdr = advancedColorEnabled && !wideColorEnforced;
    if (info.hdr && rawSdrWhiteLevel > 0)
        info.sdrWhiteScale = std::clamp(static_cast<float>(rawSdrWhiteLevel) / 1000.0f, 0.5f, 16.0f);
    return info;
}

MonitorColorInfo QueryMonitorColorInfo(HMONITOR monitor);

class DuplicationCapture {
public:
    struct Tag {
        explicit Tag() = default;
    };

    static std::unique_ptr<DuplicationCapture> Create(const Gpu& gpu, HMONITOR monitor, HRESULT& why, bool& elsewhere);
    DuplicationCapture(Tag, Gpu gpu, HMONITOR monitor) : gpu_(std::move(gpu)), monitor_(monitor) {}
    ~DuplicationCapture();

    ID3D11Texture2D* Acquire(bool* isNewFrame = nullptr);
    void Release();
    bool Lost() const { return state_ == State::Lost; }
    bool KeepsOwnWindowsOut() const { return true; }
    float SdrWhiteScale() const { return sdrWhiteScale_; }
    void SetPaused(bool paused);
    bool Temporary(HRESULT why);

private:
    enum class State { Starting, Streaming, Reopen, Lost };
    bool paused_ = false;
    bool Open(HRESULT& why, bool& elsewhere);
    void OnFailure(HRESULT hr);

    Gpu gpu_;
    winrt::com_ptr<IDXGIOutputDuplication> dup_;
    winrt::com_ptr<ID3D11Texture2D> texture_;
    HMONITOR monitor_ = nullptr;
    bool acquired_ = false;
    UINT metadataBytes_ = 0;
    State state_ = State::Starting;
    bool baselineAdvancedColor_ = false;
    float sdrWhiteScale_ = 1.0f;
    ULONGLONG colorCheckedMs_ = 0;
    winrt::com_ptr<ID3D11Texture2D> lastGoodFrame_; // cached frame for reuse
};

void SetCaptureExclusion(HWND hwnd, bool visible);

} // namespace island