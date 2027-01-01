// Renders the liquid glass pill via DirectComposition swap chain.
#pragma once

#include "gpu.h"
#include "glass_panel.h"

#include <d2d1_3.h>
#include <dcomp.h>
#include <dwrite_3.h>

#include <functional>
#include <optional>
#include <span>
#include <vector>
#include <deque>

namespace island {

struct GlassParams {
    float sizeX, sizeY;
    float roiOriginX, roiOriginY;
    float roiSizeX, roiSizeY;
    float radius, edge;
    float refract, dispersion, blurLod, tintMix;
    float tintR, tintG, tintB, tintA;
    float highlight, shadow, lightX, lightY;
    float inset, blurMix, fade, rotate;
    float shapeL, shapeT, shapeR, shapeB;
    float rippleX, rippleY, rippleR, rippleA;
    float parts[10][4];
    float partRadii[10][4];
    float partCount, melt, partMix, pad1;
    float tailX, tailHalfWidth, tailHeight, tailInset;
    float waveX, waveWidth, waveHeight, wavePad;
    D2D1_MATRIX_3X2_F fromArea{1, 0, 0, 1, 0, 0};
    float fromAreaPad[2]{};
};

struct Readback {
    bool changed = false;
    POINT origin{64, 64};
    std::vector<float> luma;
    int gridW = 0, gridH = 0;
    float cellX = 1, cellY = 1;
    float RegionLuma(float x0, float y0, float x1, float y1) const;
};

class GlassRenderer {
public:
    static constexpr int kPad = 64;
    struct Offscreen {};

    GlassRenderer(Gpu gpu, HWND hwnd, int width, int height, bool topmost = true, bool overlay = true, bool alignedBackdrop = false);
    GlassRenderer(Offscreen, Gpu gpu, int width, int height, bool overlay = true, bool alignedBackdrop = false);
    ~GlassRenderer();

    GlassRenderer(const GlassRenderer&) = delete;
    GlassRenderer& operator=(const GlassRenderer&) = delete;

    void Resize(int width, int height);
    void Commit();
    void SetOffset(POINT offset);
    int Width() const { return w_; }
    int Height() const { return h_; }

    void UpdateBackdrop(ID3D11Texture2D* monitorFrame, int x, int y, float sdrWhiteScale = 1.0f);
    bool HasPresented() const { return hasPresented_; }
    bool HasBackdrop() const { return hasBackdrop_; }

    bool Present(const GlassParams& params, const std::function<void(ID2D1DeviceContext2*)>& overlay = {},
                 bool backdropDirty = true, const std::function<bool(ID3D11RenderTargetView*, int, int)>& midLayer = {});
    bool Present(const std::vector<GlassParams>& shapes, const std::function<void(ID2D1DeviceContext2*)>& overlay = {},
                 bool backdropDirty = true, const std::function<bool(ID3D11RenderTargetView*, int, int)>& midLayer = {});
    std::optional<Readback> Poll();
    bool Ready();

    ID2D1DeviceContext2* D2D() const { return d2d_.get(); }
    IDWriteFactory3* DWrite() const { return dwrite_.get(); }

private:
    void InitPipeline(bool overlay);
    void CreateOffscreenTarget();
    void CreateSizeDependent();
    void PrepareBackdrop();
    void ExtendBackdropEdges(ID3D11Texture2D* frame, const D3D11_TEXTURE2D_DESC& source, int x, int y);
    void ConvertHdrBackdrop(ID3D11Texture2D* frame, const D3D11_TEXTURE2D_DESC& source, int x0, int y0, float sdrWhiteScale);
    void EnsureBackBufferRtv();
    void EnsureGlassCache();
    void NormalizeShapes(std::span<const GlassParams> shapes);
    void RenderGlassShapes(ID3D11RenderTargetView* target, std::span<const GlassParams> shapes);
    bool DrawOverlay(const std::function<void(ID2D1DeviceContext2*)>& overlay);
    bool PresentSpan(std::span<const GlassParams> shapes, const std::function<void(ID2D1DeviceContext2*)>& overlay, bool backdropDirty,
                     const std::function<bool(ID3D11RenderTargetView*, int, int)>& midLayer);

    bool QueueComparison();
    bool ReadSlot(int slot, Readback& out);

    struct HdrBackdropParams {
        int dstX, dstY, srcW, srcH;
        float sdrWhiteScale;
        float pad[3];
    };
    static constexpr int kCompareGroup = 32;
    static constexpr int kSlots = 3;

    struct Slot {
        winrt::com_ptr<ID3D11Buffer> counters;
        winrt::com_ptr<ID3D11Texture2D> grid;
        POINT origin{};
    };

    Gpu gpu_;
    int w_, h_;
    bool alignedBackdrop_ = false;
    UINT roiW_ = 0, roiH_ = 0;
    POINT roiOrigin_{kPad, kPad};

    winrt::com_ptr<IDXGISwapChain1> swap_;
    winrt::com_ptr<ID3D11Texture2D> offscreenBack_;
    winrt::com_ptr<ID3D11RenderTargetView> rtv_;
    winrt::com_ptr<ID2D1Bitmap1> overlayTarget_;
    winrt::com_ptr<IDCompositionDevice> dcomp_;
    winrt::com_ptr<IDCompositionTarget> target_;
    winrt::com_ptr<IDCompositionVisual> visual_;
    winrt::com_ptr<ID3D11VertexShader> vs_;
    winrt::com_ptr<ID3D11PixelShader> ps_, basicPs_;
    winrt::com_ptr<ID3D11PixelShader> edgePs_;
    winrt::com_ptr<ID3D11Buffer> edgeCb_;
    winrt::com_ptr<ID3D11RenderTargetView> roiRtv_;
    winrt::com_ptr<ID3D11Texture2D> edgeRows_, edgeColumns_;
    winrt::com_ptr<ID3D11ShaderResourceView> edgeRowsSrv_, edgeColumnsSrv_;
    winrt::com_ptr<ID3D11PixelShader> hdrPs_;
    winrt::com_ptr<ID3D11Buffer> hdrCb_;
    winrt::com_ptr<ID3D11Texture2D> hdrSource_;
    winrt::com_ptr<ID3D11ShaderResourceView> hdrSourceSrv_;
    bool hdrFormatWarned_ = false;
    winrt::com_ptr<ID3D11ComputeShader> cs_;
    Slot slots_[kSlots];
    std::deque<int> inFlight_;
    int nextSlot_ = 0;
    UINT gridMip_ = 0;
    int gridW_ = 1, gridH_ = 1;
    bool comparisonPending_ = false;
    bool mipsDirty_ = false;
    winrt::com_ptr<ID3D11Buffer> cb_, cmpOut_;
    winrt::com_ptr<ID3D11UnorderedAccessView> cmpUav_;
    winrt::com_ptr<ID3D11SamplerState> sampler_;
    winrt::com_ptr<ID3D11BlendState> blend_;
    winrt::com_ptr<ID3D11RasterizerState> scissor_;
    winrt::com_ptr<ID3D11Texture2D> roi_, presented_;
    winrt::com_ptr<ID3D11ShaderResourceView> roiSrv_, presentedSrv_;
    winrt::com_ptr<ID3D11Texture2D> glassCache_;
    winrt::com_ptr<ID3D11RenderTargetView> glassCacheRtv_;
    std::vector<GlassParams> normParams_, cachedGlassParams_;
    bool glassCacheValid_ = false;
    bool lastGlassDrawn_ = false;
    bool lastPresentBusy_ = false;
    bool hasPresented_ = false;
    UINT sync_ = 1;
    bool hasBackdrop_ = false;
    winrt::handle waitable_;
    bool ready_ = false;

    winrt::com_ptr<ID2D1Factory3> d2dFactory_;
    winrt::com_ptr<ID2D1Device2> d2dDevice_;
    winrt::com_ptr<ID2D1DeviceContext2> d2d_;
    winrt::com_ptr<IDWriteFactory3> dwrite_;
};

} // namespace island