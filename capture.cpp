#include "capture.h"

#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <utility>
#include <vector>

namespace island {

namespace {

constexpr int kBuffers = 1;
constexpr ULONGLONG kColorRefreshIntervalMs = 1000;

struct CompositionData {
    DWORD attribute;
    PVOID data;
    SIZE_T size;
};
constexpr DWORD kExcludedFromDda = 24;
using SetCompositionFn = BOOL(WINAPI*)(HWND, CompositionData*);

SetCompositionFn SetComposition()
{
    static auto fn = reinterpret_cast<SetCompositionFn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    return fn;
}

bool RefreshCaptureColorInfo(HMONITOR monitor, bool baselineAdvancedColor, float& sdrWhiteScale, ULONGLONG& colorCheckedMs)
{
    if (!monitor)
        return true;
    const ULONGLONG now = GetTickCount64();
    if (now - colorCheckedMs < kColorRefreshIntervalMs)
        return true;
    colorCheckedMs = now;
    const MonitorColorInfo info = QueryMonitorColorInfo(monitor);
    sdrWhiteScale = info.sdrWhiteScale;
    if (info.advancedColor != baselineAdvancedColor) {
        return false;
    }
    return true;
}

} // namespace

MonitorColorInfo QueryMonitorColorInfo(HMONITOR monitor)
{
    if (!monitor)
        return {};
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi))
        return {};
    UINT32 pathCount = 0, modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS || pathCount == 0)
        return {};
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS)
        return {};
    for (UINT32 i = 0; i < pathCount; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = paths[i].sourceInfo.adapterId;
        source.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || wcscmp(source.viewGdiDeviceName, mi.szDevice) != 0)
            continue;
        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO adv{};
        adv.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
        adv.header.size = sizeof(adv);
        adv.header.adapterId = paths[i].targetInfo.adapterId;
        adv.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&adv.header) != ERROR_SUCCESS)
            return {};
        if (adv.advancedColorEnabled && !adv.wideColorEnforced) {
            DISPLAYCONFIG_SDR_WHITE_LEVEL whiteLevel{};
            whiteLevel.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
            whiteLevel.header.size = sizeof(whiteLevel);
            whiteLevel.header.adapterId = paths[i].targetInfo.adapterId;
            whiteLevel.header.id = paths[i].targetInfo.id;
            const ULONG raw = DisplayConfigGetDeviceInfo(&whiteLevel.header) == ERROR_SUCCESS ? whiteLevel.SDRWhiteLevel : 0;
            return ResolveMonitorColorInfo(true, false, raw);
        }
        return ResolveMonitorColorInfo(adv.advancedColorEnabled != 0, adv.wideColorEnforced != 0, 0);
    }
    return {};
}

void SetCaptureExclusion(HWND hwnd, bool visible)
{
    if (!hwnd)
        return;
    BOOL on = visible ? FALSE : TRUE;
    CompositionData d{kExcludedFromDda, &on, sizeof(on)};
    if (!SetComposition() || !SetComposition()(hwnd, &d))
        visible = false;
    if (!SetWindowDisplayAffinity(hwnd, visible ? WDA_NONE : WDA_EXCLUDEFROMCAPTURE)) {
        // Ignore failure
    }
}

bool DuplicationCapture::Temporary(HRESULT why)
{
    return why == E_ACCESSDENIED || why == DXGI_ERROR_SESSION_DISCONNECTED || why == DXGI_ERROR_ACCESS_LOST;
}

std::unique_ptr<DuplicationCapture> DuplicationCapture::Create(const Gpu& gpu, HMONITOR monitor, HRESULT& why, bool& elsewhere)
{
    auto capture = std::make_unique<DuplicationCapture>(Tag{}, gpu, monitor);
    if (!capture->Open(why, elsewhere))
        return nullptr;
    return capture;
}

bool DuplicationCapture::Open(HRESULT& why, bool& elsewhere)
{
    why = DXGI_ERROR_NOT_FOUND;
    elsewhere = false;
    winrt::com_ptr<IDXGIDevice> dxgi = gpu_.device.as<IDXGIDevice>();
    winrt::com_ptr<IDXGIAdapter> mine;
    why = dxgi->GetAdapter(mine.put());
    if (FAILED(why))
        return false;
    DXGI_ADAPTER_DESC md{};
    mine->GetDesc(&md);
    winrt::com_ptr<IDXGIOutput> output, o;
    for (UINT i = 0; !output && mine->EnumOutputs(i, o.put()) == S_OK; ++i, o = nullptr) {
        DXGI_OUTPUT_DESC d{};
        if (SUCCEEDED(o->GetDesc(&d)) && d.Monitor == monitor_)
            output = o;
    }
    if (!output) {
        winrt::com_ptr<IDXGIAdapter1> adapter;
        for (UINT a = 0; !elsewhere && gpu_.factory.as<IDXGIFactory1>()->EnumAdapters1(a, adapter.put()) == S_OK; ++a, adapter = nullptr) {
            DXGI_ADAPTER_DESC1 ad{};
            adapter->GetDesc1(&ad);
            for (UINT i = 0; adapter->EnumOutputs(i, o.put()) == S_OK; ++i, o = nullptr) {
                DXGI_OUTPUT_DESC d{};
                if (SUCCEEDED(o->GetDesc(&d)) && d.Monitor == monitor_) {
                    elsewhere = true;
                    break;
                }
            }
        }
    }
    if (!output) {
        why = DXGI_ERROR_NOT_FOUND;
        return false;
    }
    MonitorColorInfo color = QueryMonitorColorInfo(monitor_);
    const bool baselineAdvancedColor = color.advancedColor;
    if (auto o6 = output.try_as<IDXGIOutput6>()) {
        DXGI_OUTPUT_DESC1 d1{};
        if (SUCCEEDED(o6->GetDesc1(&d1))) {
            if (d1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) {
                color.advancedColor = true;
                color.hdr = true;
            } else if (d1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709) {
                color.advancedColor = true;
            }
        }
    }
    winrt::com_ptr<IDXGIOutputDuplication> dup;
    if (auto o5 = output.try_as<IDXGIOutput5>()) {
        if (color.advancedColor) {
            const DXGI_FORMAT formats[] = {DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_B8G8R8A8_UNORM};
            why = o5->DuplicateOutput1(gpu_.device.get(), 0, static_cast<UINT>(std::size(formats)), formats, dup.put());
        } else {
            const DXGI_FORMAT formats[] = {DXGI_FORMAT_B8G8R8A8_UNORM};
            why = o5->DuplicateOutput1(gpu_.device.get(), 0, 1, formats, dup.put());
        }
    } else {
        why = output.as<IDXGIOutput1>()->DuplicateOutput(gpu_.device.get(), dup.put());
    }
    if (FAILED(why))
        return false;
    DXGI_OUTDUPL_DESC desc{};
    dup->GetDesc(&desc);
    if (desc.Rotation != DXGI_MODE_ROTATION_IDENTITY && desc.Rotation != DXGI_MODE_ROTATION_UNSPECIFIED) {
        why = DXGI_ERROR_UNSUPPORTED;
        return false;
    }
    dup_ = std::move(dup);
    baselineAdvancedColor_ = baselineAdvancedColor;
    sdrWhiteScale_ = color.sdrWhiteScale;
    colorCheckedMs_ = GetTickCount64();
    state_ = State::Starting;
    why = S_OK;
    return true;
}

DuplicationCapture::~DuplicationCapture() { DuplicationCapture::Release(); }

void DuplicationCapture::OnFailure(HRESULT hr)
{
    dup_ = nullptr;
    MONITORINFO info{sizeof(info)};
    const bool reopen = hr == DXGI_ERROR_ACCESS_LOST && state_ == State::Streaming && gpu_.factory->IsCurrent() && GetMonitorInfoW(monitor_, &info);
    state_ = reopen ? State::Reopen : State::Lost;
}

ID3D11Texture2D* DuplicationCapture::Acquire(bool* isNewFrame)
{
    Release();
    if (paused_ || Lost())
        return nullptr;
    if (state_ == State::Reopen) {
        HRESULT why = gpu_.device->GetDeviceRemovedReason();
        bool elsewhere = false;
        if (FAILED(why) || !Open(why, elsewhere)) {
            state_ = State::Lost;
            return nullptr;
        }
    }
    if (!dup_)
        return nullptr;

    DXGI_OUTDUPL_FRAME_INFO info{};
    winrt::com_ptr<IDXGIResource> resource;
    HRESULT hr = dup_->AcquireNextFrame(16, &info, resource.put());  // 16ms timeout ~60fps
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
        if (isNewFrame) *isNewFrame = false;
        // Return cached frame if available, but mark as not new
        if (lastGoodFrame_) {
            return lastGoodFrame_.get();
        }
        return nullptr;
    }
    if (FAILED(hr)) {
        OnFailure(hr);
        return nullptr;
    }

    acquired_ = true;
    if (info.LastPresentTime.QuadPart != 0)
        texture_ = resource.try_as<ID3D11Texture2D>();
    if (!texture_) {
        Release();
        if (isNewFrame) *isNewFrame = false;
        return nullptr;
    }
    const float previousScale = sdrWhiteScale_;
    if (!RefreshCaptureColorInfo(monitor_, baselineAdvancedColor_, sdrWhiteScale_, colorCheckedMs_)) {
        state_ = State::Lost;
        Release();
        if (isNewFrame) *isNewFrame = false;
        return nullptr;
    }
    metadataBytes_ = state_ == State::Streaming && previousScale == sdrWhiteScale_ ? info.TotalMetadataBufferSize : 0;
    state_ = State::Streaming;
    // Cache this frame for reuse on timeout
    lastGoodFrame_ = texture_;
    if (isNewFrame) *isNewFrame = true;
    return texture_.get();
}

void DuplicationCapture::Release()
{
    if (!acquired_)
        return;
    texture_ = nullptr;
    acquired_ = false;
    if (!dup_)
        return;
    HRESULT hr = dup_->ReleaseFrame();
    if (FAILED(hr)) {
        OnFailure(hr);
    }
}

} // namespace island