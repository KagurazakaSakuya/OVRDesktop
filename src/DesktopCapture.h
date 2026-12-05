#pragma once
#include "Common.h"
#include "Settings.h"
#include "CaptureFrameState.h"
#include "CursorlessCapture.h"
#include <d3d11_4.h>
#include <chrono>
#include <vector>

struct CaptureStatistics {
    std::uint64_t updates=0,acquisitions=0,timeouts=0,pointerOnly=0;
    std::uint64_t sourceCopies=0,rendered=0,reused=0,copiedBytes=0;
};

struct CaptureVerification {
    int comparisons=0;
    std::uint64_t pixels=0;
    double staticLegacyMs=0,staticOptimizedMs=0;
    unsigned staticFrames=0;
};

class DesktopCapture {
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGIOutput1> output_;
    ComPtr<IDXGIOutputDuplication> duplication_;
    std::unique_ptr<CursorlessCapture> cursorless_;
    ComPtr<ID3D11Texture2D> source_, renderTarget_, target_;
    ComPtr<ID3D11ShaderResourceView> sourceView_;
    ComPtr<ID3D11RenderTargetView> targetView_;
    HANDLE sharedHandle_=nullptr;
    ComPtr<ID3D11VertexShader> vertex_;
    ComPtr<ID3D11PixelShader> pixel_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11Buffer> constants_;
    ComPtr<ID3D11RasterizerState> rasterizer_;
    ComPtr<ID3D11BlendState> blend_;
    ComPtr<ID3D11DepthStencilState> depthStencil_;
    ComPtr<ID3D11Multithread> multithread_;
    DXGI_OUTPUT_DESC desc_{};
    UINT targetWidth_{},targetHeight_{};
    std::uint64_t sourceBytes_=0;
    desktop::CaptureFrameState frameState_;
    CaptureStatistics statistics_;
    float scale_=1;
    int resolutionHeight_=0;
    bool drawCursor_=true;
    bool cursorlessRequested_=false,cursorlessUnavailable_=false,cursorlessChecked_=false;
    std::chrono::steady_clock::time_point cursorlessRetry_{};
    void initializePipeline();
    void initializeTextures(const D3D11_TEXTURE2D_DESC& sourceDesc,bool describe=true);
    void initializeTarget();
    void copySource(ID3D11Texture2D* captured);
    void render(const desktop::CaptureMarker& marker);
    bool finishFrame(bool copied,const desktop::CaptureMarker& marker);
    bool updateCursorless();
    std::vector<unsigned char> readbackPixels();
    explicit DesktopCapture(int adapterIndex);
public:
    static void listOutputs(int adapterIndex);
    DesktopCapture(int adapterIndex,const Settings& settings);
    // False while the desktop is unavailable. All previous frames must then be hidden.
    bool update();
    // Revision advances only after rendering texture(). Unchanged desktop pixels
    // reuse the revision. Callers must still hide the texture when update() is false.
    std::uint64_t revision() const { return frameState_.revision(); }
    const CaptureStatistics& statistics() const { return statistics_; }
    bool nativeCursorExcluded() const { return bool(cursorless_); }
    void resetDuplication();
    // Caller clears the submitted OpenVR reference before resizing the target.
    void configureRendering(const Settings& settings);
    ID3D11Texture2D* texture() const { return target_.Get(); }
    HANDLE sharedHandle() const { return sharedHandle_; }
    ID3D11Device* device() const { return device_.Get(); }
    void showCursorMarker(bool value) { drawCursor_=value; }
    // Exclude the native cursor from VR pixels without changing Windows mouse visibility.
    void hideNativeCursor(bool value) {
        if(cursorlessRequested_==value) return;
        resetDuplication(); cursorlessRequested_=value; cursorlessUnavailable_=cursorlessChecked_=false;
        cursorlessRetry_={};
    }
    desktop::Rect desktopRect() const { return {desc_.DesktopCoordinates.left,desc_.DesktopCoordinates.top,
        desc_.DesktopCoordinates.right-desc_.DesktopCoordinates.left,desc_.DesktopCoordinates.bottom-desc_.DesktopCoordinates.top}; }
    UINT width() const { return targetWidth_; }
    UINT height() const { return targetHeight_; }
    std::uint64_t readbackChecksum();
    static CaptureVerification verifyPipeline(int adapterIndex);
};
