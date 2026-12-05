#include "DesktopCapture.h"
#include "DesktopCaptureVertex.h"
#include "DesktopCapturePixel.h"
#include <d3d11_4.h>
#include <chrono>
#include <cstring>

namespace {
ComPtr<IDXGIAdapter1> adapterAt(int index) {
    ComPtr<IDXGIFactory1> factory;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"Create DXGI factory");
    ComPtr<IDXGIAdapter1> adapter;
    check(factory->EnumAdapters1(UINT(index),&adapter),"Find graphics adapter");
    return adapter;
}

}

void DesktopCapture::listOutputs(int adapterIndex) {
    auto adapter=adapterAt(adapterIndex);
    DXGI_ADAPTER_DESC1 adapterDesc{};
    check(adapter->GetDesc1(&adapterDesc),"Read adapter description");
    std::wcout << L"GPU " << adapterIndex << L": " << adapterDesc.Description << L'\n';
    UINT attached=0;
    for (UINT i=0;;++i) {
        ComPtr<IDXGIOutput> output;
        HRESULT hr=adapter->EnumOutputs(i,&output);
        if (hr==DXGI_ERROR_NOT_FOUND) break;
        check(hr,"Enumerate monitor");
        DXGI_OUTPUT_DESC desc{}; check(output->GetDesc(&desc),"Read monitor description");
        if (!desc.AttachedToDesktop) continue;
        auto r=desc.DesktopCoordinates;
        std::wcout << L"  monitor=" << attached++ << L" " << desc.DeviceName << L" " << r.right-r.left << L'x'
            << r.bottom-r.top << L" at (" << r.left << L"," << r.top << L"), rotation=" << desc.Rotation << L'\n';
    }
}

DesktopCapture::DesktopCapture(int adapterIndex) {
    auto adapter=adapterAt(adapterIndex);
    check(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,0,D3D11_SDK_VERSION,&device_,nullptr,&context_),"Create D3D11 device");
    context_.As(&multithread_);
}

DesktopCapture::DesktopCapture(int adapterIndex,const Settings& settings):DesktopCapture(adapterIndex) {
    scale_=settings.scale; resolutionHeight_=settings.resolutionHeight; drawCursor_=settings.cursor;
    // Enumerate outputs on the device's adapter without another DXGI factory.
    ComPtr<IDXGIDevice> dxgiDevice; ComPtr<IDXGIAdapter> adapter;
    check(device_.As(&dxgiDevice),"Query graphics device");
    check(dxgiDevice->GetAdapter(&adapter),"Read graphics adapter");
    int attached=0;
    for (UINT i=0;;++i) {
        ComPtr<IDXGIOutput> output;
        HRESULT hr=adapter->EnumOutputs(i,&output);
        if (hr==DXGI_ERROR_NOT_FOUND) break;
        check(hr,"Enumerate desktop monitors");
        DXGI_OUTPUT_DESC desc{}; check(output->GetDesc(&desc),"Read output");
        if (!desc.AttachedToDesktop) continue;
        if (attached++==settings.monitor) { check(output.As(&output_),"Query IDXGIOutput1"); desc_=desc; break; }
    }
    if (!output_) throw std::runtime_error("Selected monitor is not connected to the SteamVR GPU. Run --diagnose and select an attached monitor.");
}

void DesktopCapture::initializePipeline() {
    // FXC builds the unchanged shader once; startup and first show do not load
    // the compiler DLL or compile HLSL in the application process.
    check(device_->CreateVertexShader(DesktopCaptureVertex,sizeof(DesktopCaptureVertex),nullptr,&vertex_),"Create vertex shader");
    check(device_->CreatePixelShader(DesktopCapturePixel,sizeof(DesktopCapturePixel),nullptr,&pixel_),"Create pixel shader");
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxLOD=D3D11_FLOAT32_MAX;
    check(device_->CreateSamplerState(&sampler,&sampler_),"Create sampler");
    D3D11_BUFFER_DESC buffer{}; buffer.ByteWidth=32; buffer.Usage=D3D11_USAGE_DEFAULT; buffer.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    check(device_->CreateBuffer(&buffer,nullptr,&constants_),"Create shader constants");
    D3D11_RASTERIZER_DESC raster{}; raster.FillMode=D3D11_FILL_SOLID; raster.CullMode=D3D11_CULL_NONE; raster.DepthClipEnable=TRUE;
    check(device_->CreateRasterizerState(&raster,&rasterizer_),"Create rasterizer");
    D3D11_BLEND_DESC blend{};
    blend.RenderTarget[0].BlendEnable=FALSE;
    blend.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    check(device_->CreateBlendState(&blend,&blend_),"Create opaque blend state");
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable=FALSE;
    depth.StencilEnable=FALSE;
    check(device_->CreateDepthStencilState(&depth,&depthStencil_),"Create depth-stencil state");
}

void DesktopCapture::initializeTextures(const D3D11_TEXTURE2D_DESC& sourceDesc,bool describe) {
    // Metadata and the shared panel device exist while the desktop is hidden.
    // Allocate capture-specific GPU state only when a frame is available.
    if(!rasterizer_) initializePipeline();
    sourceView_.Reset(); source_.Reset(); targetSrv_.Reset(); targetView_.Reset(); target_.Reset();
    sourceBytes_=std::uint64_t(sourceDesc.Width)*sourceDesc.Height*4;
    D3D11_TEXTURE2D_DESC tex{};
    tex.Width=sourceDesc.Width; tex.Height=sourceDesc.Height; tex.MipLevels=1; tex.ArraySize=1;
    tex.Format=sourceDesc.Format; tex.SampleDesc.Count=1; tex.Usage=D3D11_USAGE_DEFAULT; tex.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    check(device_->CreateTexture2D(&tex,nullptr,&source_),"Create desktop source texture");
    check(device_->CreateShaderResourceView(source_.Get(),nullptr,&sourceView_),"Create desktop source view");
    initializeTarget();
    auto rect=desktopRect();
    if(describe) std::cout << "Capture: " << rect.width << 'x' << rect.height << " -> " << targetWidth_ << 'x' << targetHeight_ << '\n';
}

void DesktopCapture::initializeTarget() {
    auto rect=desktopRect();
    Settings rendering; rendering.scale=scale_; rendering.resolutionHeight=resolutionHeight_;
    auto size=rendering.renderSize(rect.width,rect.height);
    D3D11_TEXTURE2D_DESC tex{};
    tex.MipLevels=0; tex.ArraySize=1; tex.SampleDesc.Count=1; tex.Usage=D3D11_USAGE_DEFAULT;
    tex.Width=UINT(size.x); tex.Height=UINT(size.y); tex.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    tex.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    tex.MiscFlags=D3D11_RESOURCE_MISC_SHARED|D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ComPtr<ID3D11Texture2D> nextTarget; ComPtr<ID3D11RenderTargetView> nextView; ComPtr<ID3D11ShaderResourceView> nextSrv;
    HRESULT hr=device_->CreateTexture2D(&tex,nullptr,&nextTarget);
    if(FAILED(hr)) {
        // Fallback for drivers that disallow shared mipmapped textures.
        tex.MipLevels=1;
        tex.MiscFlags=D3D11_RESOURCE_MISC_SHARED;
        check(device_->CreateTexture2D(&tex,nullptr,&nextTarget),"Create overlay texture");
    }
    D3D11_TEXTURE2D_DESC actualDesc{}; nextTarget->GetDesc(&actualDesc);
    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
    rtvDesc.Format=actualDesc.Format;
    rtvDesc.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
    rtvDesc.Texture2D.MipSlice=0;
    check(device_->CreateRenderTargetView(nextTarget.Get(),&rtvDesc,&nextView),"Create overlay target view");
    if(actualDesc.MipLevels>1 && (actualDesc.MiscFlags&D3D11_RESOURCE_MISC_GENERATE_MIPS)) {
        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format=actualDesc.Format;
        srvDesc.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MostDetailedMip=0;
        srvDesc.Texture2D.MipLevels=UINT(-1);
        check(device_->CreateShaderResourceView(nextTarget.Get(),&srvDesc,&nextSrv),"Create overlay mipmap view");
    }
    target_=std::move(nextTarget); targetView_=std::move(nextView); targetSrv_=std::move(nextSrv);
    targetWidth_=actualDesc.Width; targetHeight_=actualDesc.Height;
}

void DesktopCapture::configureRendering(const Settings& settings) {
    if(scale_==settings.scale && resolutionHeight_==settings.resolutionHeight) return;
    float oldScale=scale_; int oldResolution=resolutionHeight_;
    scale_=settings.scale; resolutionHeight_=settings.resolutionHeight;
    if(!source_ || !frameState_.valid()) return;
    try { initializeTarget(); }
    catch(...) { scale_=oldScale; resolutionHeight_=oldResolution; throw; }
    // Reuse the existing source even on a static desktop: no capture restart,
    // shader compilation or CPU readback is needed for a quality adjustment.
    render({});
}

void DesktopCapture::resetDuplication() {
    cursorless_.reset(); duplication_.Reset(); frameState_.invalidate();
    // render() unbinds both views and flushes its work. OpenVR owns its submitted
    // reference until ClearOverlayTexture; callers hide/clear it before reuse.
    sourceView_.Reset(); source_.Reset(); targetSrv_.Reset(); targetView_.Reset(); target_.Reset();
    sourceBytes_=0; targetWidth_=targetHeight_=0;
}

bool DesktopCapture::updateCursorless() {
    if(!cursorless_) {
        if(FAILED(output_->GetDesc(&desc_)) || !desc_.AttachedToDesktop) return false;
        cursorless_=std::make_unique<CursorlessCapture>(device_.Get(),desc_.Monitor);
        std::cout << "VR capture excludes the Windows mouse cursor.\n";
    }
    auto captured=cursorless_->poll();
    if(!captured) { ++statistics_.timeouts; return finishFrame(false,{}); }
    ++statistics_.acquisitions;
    D3D11_TEXTURE2D_DESC captureDesc{}; captured->GetDesc(&captureDesc);
    D3D11_TEXTURE2D_DESC sourceDesc{}; if(source_) source_->GetDesc(&sourceDesc);
    if(!source_ || sourceDesc.Width!=captureDesc.Width || sourceDesc.Height!=captureDesc.Height) {
        check(output_->GetDesc(&desc_),"Read cursorless capture monitor");
        initializeTextures(captureDesc);
    }
    copySource(captured.Get());
    return finishFrame(true,{});
}

bool DesktopCapture::update() {
    ++statistics_.updates;
    if(cursorlessRequested_ && !cursorlessUnavailable_) {
        if(!cursorlessChecked_) {
            cursorlessChecked_=true;
            cursorlessUnavailable_=!CursorlessCapture::supported();
            if(cursorlessUnavailable_) std::cerr << "This Windows version cannot exclude the native cursor; using desktop duplication.\n";
        }
        if(!cursorlessUnavailable_) {
            if(std::chrono::steady_clock::now()<cursorlessRetry_) return false;
            try { return updateCursorless(); }
            catch(const std::exception& error) {
                // Invalidate old desktop pixels while Windows recreates a session.
                // Never silently reintroduce its cursor after a temporary failure.
                resetDuplication(); cursorlessRetry_=std::chrono::steady_clock::now()+std::chrono::seconds(1);
                std::cerr << "Cursorless capture will retry: " << error.what() << '\n';
                return false;
            }
        }
    }
    if (!duplication_) {
        frameState_.invalidate();
        HRESULT hr=output_->GetDesc(&desc_);
        if (FAILED(hr) || !desc_.AttachedToDesktop) return false;
        hr=output_->DuplicateOutput(device_.Get(),&duplication_);
        if (hr==E_ACCESSDENIED || hr==DXGI_ERROR_NOT_CURRENTLY_AVAILABLE || hr==DXGI_ERROR_UNSUPPORTED || hr==DXGI_ERROR_SESSION_DISCONNECTED) return false;
        check(hr,"Start desktop duplication");
        source_.Reset(); sourceView_.Reset();
    }
    DXGI_OUTDUPL_FRAME_INFO frame{};
    ComPtr<IDXGIResource> resource;
    HRESULT hr=duplication_->AcquireNextFrame(0,&frame,&resource);
    if (hr==DXGI_ERROR_ACCESS_LOST || hr==DXGI_ERROR_SESSION_DISCONNECTED || hr==E_ACCESSDENIED) { resetDuplication(); return false; }
    bool copied=false;
    if (hr!=DXGI_ERROR_WAIT_TIMEOUT) {
        check(hr,"Acquire desktop frame");
        struct Release { IDXGIOutputDuplication* p; ~Release(){p->ReleaseFrame();} } release{duplication_.Get()};
        ++statistics_.acquisitions;
        // DXGI documents LastPresentTime == 0 for pointer-only frames. Their
        // desktop surface is unchanged; the first acquisition still seeds it.
        bool desktopChanged=frame.LastPresentTime.QuadPart!=0;
        if(!desktopChanged) ++statistics_.pointerOnly;
        if(frameState_.needsCopy(true,desktopChanged)) {
            ComPtr<ID3D11Texture2D> captured;
            check(resource.As(&captured),"Read desktop texture");
            if (!source_) {
                D3D11_TEXTURE2D_DESC captureDesc{}; captured->GetDesc(&captureDesc);
                initializeTextures(captureDesc);
            }
            copySource(captured.Get()); copied=true;
        }
    } else ++statistics_.timeouts;
    if(!copied && !frameState_.valid()) return false;
    auto rect=desktopRect();
    POINT cursor{};
    // VR games often hide the native cursor. Keep our aiming marker visible anyway.
    bool cursorShown=drawCursor_ && GetCursorPos(&cursor)
        && cursor.x>=rect.left && cursor.x<rect.left+rect.width
        && cursor.y>=rect.top && cursor.y<rect.top+rect.height;
    return finishFrame(copied,{int(cursor.x)-rect.left,int(cursor.y)-rect.top,cursorShown});
}

void DesktopCapture::copySource(ID3D11Texture2D* captured) {
    struct ContextLock {
        ID3D11Multithread* lock;
        explicit ContextLock(ID3D11Multithread* value):lock(value) { if(lock) lock->Enter(); }
        ~ContextLock() { if(lock) lock->Leave(); }
    } guard{multithread_.Get()};
    context_->CopyResource(source_.Get(),captured);
    ++statistics_.sourceCopies;
    statistics_.copiedBytes+=sourceBytes_;
}

bool DesktopCapture::finishFrame(bool copied,const desktop::CaptureMarker& marker) {
    if(frameState_.needsRender(copied,marker)) render(marker);
    else if(frameState_.valid()) ++statistics_.reused;
    return frameState_.valid();
}

void DesktopCapture::render(const desktop::CaptureMarker& marker) {
    struct ContextLock {
        ID3D11Multithread* lock;
        explicit ContextLock(ID3D11Multithread* value):lock(value) { if(lock) lock->Enter(); }
        ~ContextLock() { if(lock) lock->Leave(); }
    } guard{multithread_.Get()};
    auto rect=desktopRect();
    float params[8]{float(rect.width),float(rect.height),float(marker.x),float(marker.y),
        float(targetWidth_),float(targetHeight_),float(cursorless_?DXGI_MODE_ROTATION_IDENTITY:desc_.Rotation),marker.visible?1.f:0.f};
    context_->UpdateSubresource(constants_.Get(),0,nullptr,params,0,0);
    // Keep the entire draw self-contained: Windows Graphics Capture shares this
    // D3D11 device, so never inherit blend, depth, scissor or extra shader state.
    auto* targetView=targetView_.Get(); context_->OMSetRenderTargets(1,&targetView,nullptr);
    const float blendFactor[4]{1.f,1.f,1.f,1.f};
    context_->OMSetBlendState(blend_.Get(),blendFactor,0xffffffffu);
    context_->OMSetDepthStencilState(depthStencil_.Get(),0);
    D3D11_VIEWPORT viewport{0,0,float(targetWidth_),float(targetHeight_),0,1}; context_->RSSetViewports(1,&viewport);
    context_->RSSetScissorRects(0,nullptr);
    context_->RSSetState(rasterizer_.Get());
    context_->IASetInputLayout(nullptr); context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->VSSetShader(vertex_.Get(),nullptr,0); context_->PSSetShader(pixel_.Get(),nullptr,0);
    context_->GSSetShader(nullptr,nullptr,0); context_->HSSetShader(nullptr,nullptr,0); context_->DSSetShader(nullptr,nullptr,0);
    auto* view=sourceView_.Get(); auto* sampler=sampler_.Get(); auto* constants=constants_.Get();
    context_->PSSetShaderResources(0,1,&view); context_->PSSetSamplers(0,1,&sampler); context_->PSSetConstantBuffers(0,1,&constants);
    context_->Draw(3,0);
    ID3D11ShaderResourceView* nullView=nullptr; context_->PSSetShaderResources(0,1,&nullView);
    context_->OMSetRenderTargets(0,nullptr,nullptr);
    // Populate all mipmap levels before SteamVR samples the overlay at distance.
    if(targetSrv_) context_->GenerateMips(targetSrv_.Get());
    context_->Flush();
    frameState_.rendered(marker); ++statistics_.rendered;
}

std::vector<unsigned char> DesktopCapture::readbackPixels() {
    if (!frameState_.valid()) throw std::runtime_error("No captured frame to verify");
    D3D11_TEXTURE2D_DESC desc{}; target_->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.MiscFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(device_->CreateTexture2D(&desc,nullptr,&staging),"Create readback texture");
    context_->CopyResource(staging.Get(),target_.Get());
    std::vector<unsigned char> pixels(size_t(desc.Width)*desc.Height*4);
    D3D11_MAPPED_SUBRESOURCE mapped{}; check(context_->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Read captured pixels");
    for (UINT y=0;y<desc.Height;++y) {
        auto* row=static_cast<const unsigned char*>(mapped.pData)+size_t(y)*mapped.RowPitch;
        std::memcpy(pixels.data()+size_t(y)*desc.Width*4,row,size_t(desc.Width)*4);
    }
    context_->Unmap(staging.Get(),0);
    return pixels;
}

std::uint64_t DesktopCapture::readbackChecksum() {
    auto pixels=readbackPixels();
    std::uint64_t hash=14695981039346656037ull;
    for(auto byte:pixels) { hash^=byte; hash*=1099511628211ull; }
    return hash;
}

CaptureVerification DesktopCapture::verifyPipeline(int adapterIndex) {
    // Two independent pipelines make an erroneous skipped copy visible: forcing
    // the reference draw can never repair the optimized pipeline's cached pixels.
    DesktopCapture optimized(adapterIndex),legacy(adapterIndex);
    if(optimized.vertex_ || optimized.pixel_ || optimized.sampler_ || optimized.constants_ || optimized.rasterizer_
        || optimized.blend_ || optimized.depthStencil_ || optimized.source_ || optimized.target_ || optimized.targetSrv_)
        throw std::runtime_error("Hidden capture allocated its rendering pipeline before the first frame");
    CaptureVerification result;
    D3D11_TEXTURE2D_DESC input{};
    input.Width=97; input.Height=61; input.MipLevels=1; input.ArraySize=1;
    input.Format=DXGI_FORMAT_B8G8R8A8_UNORM; input.SampleDesc.Count=1;
    input.Usage=D3D11_USAGE_DEFAULT;
    std::vector<unsigned char> pixels(size_t(input.Width)*input.Height*4);
    auto fill=[&](int phase) {
        for(UINT y=0;y<input.Height;++y) for(UINT x=0;x<input.Width;++x) {
            size_t i=(size_t(y)*input.Width+x)*4;
            pixels[i]=static_cast<unsigned char>((x*37+y*17+phase*11)&255);
            pixels[i+1]=static_cast<unsigned char>((x*3+y*53+phase*29)&255);
            pixels[i+2]=static_cast<unsigned char>((x*71+y*5+phase*7)&255);
            // Desktop alpha is deliberately not assumed to be opaque. The
            // established shader still forces every output alpha byte to 255.
            pixels[i+3]=static_cast<unsigned char>((x+y*7+phase*3)&255);
        }
    };
    for(int rotation=1;rotation<=4;++rotation) for(float scale:{.5f,1.f,1.37f,2.f}) {
        ComPtr<ID3D11Texture2D> optimizedInput,legacyInput;
        check(optimized.device_->CreateTexture2D(&input,nullptr,&optimizedInput),"Create optimized test source");
        check(legacy.device_->CreateTexture2D(&input,nullptr,&legacyInput),"Create reference test source");
        bool swapped=rotation==2 || rotation==4;
        for(auto* capture:{&optimized,&legacy}) {
            capture->desc_.DesktopCoordinates={-120,80,-120+LONG(swapped?input.Height:input.Width),80+LONG(swapped?input.Width:input.Height)};
            capture->desc_.Rotation=DXGI_MODE_ROTATION(rotation);
            capture->scale_=scale;
            capture->resolutionHeight_=0;
            capture->frameState_.invalidate();
            capture->initializeTextures(input,false);
        }
        fill(0);
        optimized.context_->UpdateSubresource(optimizedInput.Get(),0,nullptr,pixels.data(),input.Width*4,0);
        legacy.context_->UpdateSubresource(legacyInput.Get(),0,nullptr,pixels.data(),input.Width*4,0);
        auto step=[&](bool acquired,bool desktopChanged,const desktop::CaptureMarker& marker) {
            bool copy=optimized.frameState_.needsCopy(acquired,desktopChanged);
            auto beforeRevision=optimized.revision();
            bool shouldRender=optimized.frameState_.needsRender(copy,marker);
            if(copy) {
                if(!optimized.source_) optimized.initializeTextures(input,false);
                optimized.copySource(optimizedInput.Get());
            }
            bool available=optimized.finishFrame(copy,marker);
            if(acquired) {
                if(!legacy.source_) legacy.initializeTextures(input,false);
                legacy.copySource(legacyInput.Get());
            }
            if(acquired || legacy.frameState_.valid()) legacy.render(marker);
            if(available!=legacy.frameState_.valid()) throw std::runtime_error("Capture reuse changed desktop availability");
            if(optimized.revision()!=beforeRevision+(shouldRender?1u:0u))
                throw std::runtime_error("Capture reuse published an unexpected texture revision");
            if(!available) return;
            auto actual=optimized.readbackPixels(),expected=legacy.readbackPixels();
            if(actual!=expected) throw std::runtime_error("Capture reuse differs from legacy GPU output");
            for(size_t i=3;i<actual.size();i+=4)
                if(actual[i]!=255) throw std::runtime_error("Capture optimization changed opaque alpha");
            ++result.comparisons; result.pixels+=actual.size()/4;
        };
        step(false,false,{}); // No valid output before the first acquisition.
        step(true,false,{});  // The first frame can arrive as pointer-only.
        step(false,false,{}); step(true,false,{});
        step(false,false,{80,40,false}); // Hidden marker coordinates are irrelevant.
        step(false,false,{23,18,true}); step(false,false,{23,18,true});
        step(false,false,{24,19,true}); step(true,false,{40,30,true});
        step(false,false,{}); // Cursor off must remove the old ring.
        for(int phase=1;phase<=3;++phase) {
            fill(phase);
            optimized.context_->UpdateSubresource(optimizedInput.Get(),0,nullptr,pixels.data(),input.Width*4,0);
            legacy.context_->UpdateSubresource(legacyInput.Get(),0,nullptr,pixels.data(),input.Width*4,0);
            step(true,true,{phase*5,phase*9,phase%2==0});
            step(false,false,{phase*5,phase*9,phase%2==0});
        }
        // Exercise the production live quality path on an unchanged desktop.
        // It must preserve source pixels and avoid another source copy.
        auto sourceBefore=optimized.source_.Get(); auto copiesBefore=optimized.statistics_.sourceCopies;
        auto revisionBefore=optimized.revision();
        Settings quality; quality.scale=.75f; quality.resolutionHeight=160;
        optimized.configureRendering(quality);
        if(optimized.source_.Get()!=sourceBefore || optimized.statistics_.sourceCopies!=copiesBefore || optimized.revision()!=revisionBefore+1)
            throw std::runtime_error("Live quality adjustment restarted capture or failed to publish a static desktop");
        legacy.scale_=quality.scale; legacy.resolutionHeight_=quality.resolutionHeight;
        legacy.initializeTextures(input,false); legacy.copySource(legacyInput.Get()); legacy.render({});
        auto changed=optimized.readbackPixels();
        if(changed!=legacy.readbackPixels()) throw std::runtime_error("Live quality adjustment changed sampled desktop pixels");
        ++result.comparisons; result.pixels+=changed.size()/4;
        optimized.configureRendering(quality);
        if(optimized.revision()!=revisionBefore+1) throw std::runtime_error("Unchanged quality recreated the target");
        optimized.resetDuplication(); legacy.resetDuplication();
        if(optimized.texture() || optimized.source_ || optimized.sourceView_ || optimized.targetView_ || optimized.targetSrv_
            || optimized.width()!=0 || optimized.height()!=0)
            throw std::runtime_error("Hidden capture retained its desktop textures");
        // Contents can change while duplication is unavailable. A pointer-only
        // first frame after recovery must replace every stale source pixel.
        fill(9);
        optimized.context_->UpdateSubresource(optimizedInput.Get(),0,nullptr,pixels.data(),input.Width*4,0);
        legacy.context_->UpdateSubresource(legacyInput.Get(),0,nullptr,pixels.data(),input.Width*4,0);
        step(false,false,{50,40,true});
        step(true,false,{50,40,true}); step(false,false,{});
    }

    // Equal synthetic 1080p static workloads, with the original behavior forcing
    // the unchanged target through the shader. A GPU completion query includes
    // actual rendering time; this is not an HMD or game-frame-rate measurement.
    input.Width=1920; input.Height=1080;
    pixels.assign(size_t(input.Width)*input.Height*4,127);
    for(auto* capture:{&optimized,&legacy}) {
        capture->desc_.DesktopCoordinates={0,0,LONG(input.Width),LONG(input.Height)};
        capture->desc_.Rotation=DXGI_MODE_ROTATION_IDENTITY; capture->scale_=1; capture->resolutionHeight_=0;
        capture->initializeTextures(input,false);
        capture->context_->UpdateSubresource(capture->source_.Get(),0,nullptr,pixels.data(),input.Width*4,0);
        capture->render({});
    }
    auto benchmark=[&](DesktopCapture& capture,bool force) {
        ComPtr<ID3D11Query> completed;
        D3D11_QUERY_DESC query{D3D11_QUERY_EVENT,0};
        check(capture.device_->CreateQuery(&query,&completed),"Create capture benchmark completion query");
        auto drain=[&] {
            capture.context_->End(completed.Get()); capture.context_->Flush();
            HRESULT hr=S_FALSE;
            while((hr=capture.context_->GetData(completed.Get(),nullptr,0,0))==S_FALSE) Sleep(0);
            check(hr,"Wait for capture benchmark GPU work");
        };
        drain();
        auto begin=std::chrono::steady_clock::now();
        for(unsigned i=0;i<result.staticFrames;++i) {
            if(force) capture.render({}); else capture.finishFrame(false,{});
        }
        drain();
        return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
    };
    result.staticFrames=600;
    result.staticLegacyMs=benchmark(legacy,true);
    result.staticOptimizedMs=benchmark(optimized,false);
    if(optimized.readbackPixels()!=legacy.readbackPixels())
        throw std::runtime_error("Static capture benchmark output changed");
    // Verify polluted D3D11 blend state on the shared context cannot make desktop pixels translucent.
    {
        D3D11_BLEND_DESC polluted{};
        polluted.RenderTarget[0].BlendEnable=TRUE;
        polluted.RenderTarget[0].SrcBlend=D3D11_BLEND_BLEND_FACTOR;
        polluted.RenderTarget[0].DestBlend=D3D11_BLEND_INV_BLEND_FACTOR;
        polluted.RenderTarget[0].BlendOp=D3D11_BLEND_OP_ADD;
        polluted.RenderTarget[0].SrcBlendAlpha=D3D11_BLEND_BLEND_FACTOR;
        polluted.RenderTarget[0].DestBlendAlpha=D3D11_BLEND_ZERO;
        polluted.RenderTarget[0].BlendOpAlpha=D3D11_BLEND_OP_ADD;
        polluted.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
        ComPtr<ID3D11BlendState> pollutedBlend;
        check(optimized.device_->CreateBlendState(&polluted,&pollutedBlend),"Create polluted test blend state");
        const float halfFactor[4]{.5f,.5f,.5f,.5f};
        const float transparentClear[4]{0.f,0.f,0.f,0.f};
        optimized.context_->ClearRenderTargetView(optimized.targetView_.Get(),transparentClear);
        optimized.context_->OMSetBlendState(pollutedBlend.Get(),halfFactor,0xffffffffu);
        optimized.render({});
        auto recovered=optimized.readbackPixels();
        if(recovered!=legacy.readbackPixels())
            throw std::runtime_error("Shared D3D11 blend state polluted rendered desktop pixels");
        for(size_t i=3;i<recovered.size();i+=4)
            if(recovered[i]!=255) throw std::runtime_error("Shared D3D11 blend state leaked translucent desktop alpha");
        // Verify lower mip levels are populated (non-black and opaque) so distant VR views do not fade to black.
        D3D11_TEXTURE2D_DESC mipDesc{}; optimized.target_->GetDesc(&mipDesc);
        if(mipDesc.MipLevels>1) {
            D3D11_TEXTURE2D_DESC stgDesc=mipDesc;
            stgDesc.Usage=D3D11_USAGE_STAGING; stgDesc.BindFlags=0; stgDesc.MiscFlags=0; stgDesc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            ComPtr<ID3D11Texture2D> mipStaging;
            check(optimized.device_->CreateTexture2D(&stgDesc,nullptr,&mipStaging),"Create mipmap readback texture");
            optimized.context_->CopyResource(mipStaging.Get(),optimized.target_.Get());
            D3D11_MAPPED_SUBRESOURCE mipMap{};
            check(optimized.context_->Map(mipStaging.Get(),1,D3D11_MAP_READ,0,&mipMap),"Map mip 1 readback");
            const auto* p=static_cast<const unsigned char*>(mipMap.pData);
            const bool mipOk=(p[0]>100 && p[1]>100 && p[2]>100 && p[3]==255);
            optimized.context_->Unmap(mipStaging.Get(),1);
            if(!mipOk) throw std::runtime_error("Overlay mipmap level 1 was unpopulated or translucent");
        }
        ++result.comparisons; result.pixels+=recovered.size()/4;
    }
    ++result.comparisons; result.pixels+=std::uint64_t(input.Width)*input.Height;
    return result;
}
