#include "CursorlessCapture.h"
#include <d3d11_4.h>
#include <roapi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <atomic>

#pragma comment(lib,"windowsapp.lib")

namespace {
using namespace winrt::Windows::Graphics;
using namespace winrt::Windows::Graphics::Capture;
using winrt::Windows::Graphics::DirectX::DirectXPixelFormat;
using winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice;
using DxgiInterfaceAccess=Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess;
constexpr int BufferCount=3;
constexpr auto PixelFormat=DirectXPixelFormat::B8G8R8A8UIntNormalized;

class CaptureApartment {
    DWORD thread_=GetCurrentThreadId();
    bool owned_=false;
public:
    CaptureApartment() {
        const HRESULT result=RoInitialize(RO_INIT_MULTITHREADED);
        // CreateFreeThreaded also works when the caller already owns an STA.
        // In that case leave its apartment and initialization count alone.
        if(result==RPC_E_CHANGED_MODE) return;
        winrt::check_hresult(result); owned_=true;
    }
    ~CaptureApartment() { if(owned_ && GetCurrentThreadId()==thread_) RoUninitialize(); }
    void checkThread() const {
        if(GetCurrentThreadId()!=thread_) throw winrt::hresult_error(RPC_E_WRONG_THREAD);
    }
};

bool captureSupported() {
    using winrt::Windows::Foundation::Metadata::ApiInformation;
    using winrt::Windows::Foundation::Metadata::IApiInformationStatics;
    // These factories must not enter C++/WinRT's process-wide cache: this
    // backend owns a temporary apartment and is destroyed/recreated on show.
    auto sessionFactory=winrt::get_activation_factory<IGraphicsCaptureSessionStatics>(winrt::name_of<GraphicsCaptureSession>());
    auto apiFactory=winrt::get_activation_factory<IApiInformationStatics>(winrt::name_of<ApiInformation>());
    return sessionFactory.IsSupported()
        && apiFactory.IsPropertyPresent(L"Windows.Graphics.Capture.GraphicsCaptureSession",L"IsCursorCaptureEnabled")
        && bool(winrt::get_activation_factory(winrt::name_of<GraphicsCaptureItem>()).try_as<IGraphicsCaptureItemInterop>())
        && bool(winrt::get_activation_factory(winrt::name_of<Direct3D11CaptureFramePool>()).try_as<IDirect3D11CaptureFramePoolStatics2>());
}

void closeFrame(Direct3D11CaptureFrame& frame) {
    if(frame) { frame.Close(); frame=nullptr; }
}
}

struct CursorlessCapture::Impl {
    // The apartment is destroyed last, after all WinRT objects are released.
    CaptureApartment apartment;
    IDirect3DDevice device{nullptr};
    GraphicsCaptureItem item{nullptr};
    Direct3D11CaptureFramePool pool{nullptr};
    GraphicsCaptureSession session{nullptr};
    Direct3D11CaptureFrame retained{nullptr};
    SizeInt32 size{};
    std::shared_ptr<std::atomic_bool> closed=std::make_shared<std::atomic_bool>(false);
    GraphicsCaptureItem::Closed_revoker closedEvent;

    ~Impl() {
        closedEvent.revoke();
        // Close is explicit and ordered even if initialization failed midway.
        try { closeFrame(retained); } catch(...) {}
        try { if(session) session.Close(); } catch(...) {}
        try { if(pool) pool.Close(); } catch(...) {}
        retained=nullptr; session=nullptr; pool=nullptr; item=nullptr; device=nullptr;
    }

    void start(ID3D11Device* d3dDevice,HMONITOR monitor) {
        if(!d3dDevice || !monitor) throw winrt::hresult_error(E_INVALIDARG);
        if(!captureSupported()) throw winrt::hresult_error(E_NOTIMPL);
        // WGC's worker and the renderer share this device. Protect its immediate
        // context before starting the capture producer.
        ComPtr<ID3D11DeviceContext> context; d3dDevice->GetImmediateContext(&context);
        ComPtr<ID3D11Multithread> multithread;
        winrt::check_hresult(context.As(&multithread));
        multithread->SetMultithreadProtected(TRUE);
        ComPtr<IDXGIDevice> dxgiDevice;
        winrt::check_hresult(d3dDevice->QueryInterface(IID_PPV_ARGS(&dxgiDevice)));
        winrt::Windows::Foundation::IInspectable inspectable{nullptr};
        winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.Get(),
            reinterpret_cast<IInspectable**>(winrt::put_abi(inspectable))));
        device=inspectable.as<IDirect3DDevice>();
        auto interop=winrt::get_activation_factory<IGraphicsCaptureItemInterop>(winrt::name_of<GraphicsCaptureItem>());
        winrt::check_hresult(interop->CreateForMonitor(monitor,winrt::guid_of<GraphicsCaptureItem>(),winrt::put_abi(item)));
        size=item.Size();
        if(size.Width<=0 || size.Height<=0) throw winrt::hresult_error(E_UNEXPECTED);
        closedEvent=item.Closed(winrt::auto_revoke,[signal=closed](const auto&,const auto&) {
            signal->store(true,std::memory_order_release);
        });
        auto poolFactory=winrt::get_activation_factory<IDirect3D11CaptureFramePoolStatics2>(winrt::name_of<Direct3D11CaptureFramePool>());
        pool=poolFactory.CreateFreeThreaded(device,PixelFormat,BufferCount,size);
        session=pool.CreateCaptureSession(item);
        auto cursorControl=session.try_as<IGraphicsCaptureSession2>();
        if(!cursorControl) throw winrt::hresult_error(E_NOINTERFACE);
        cursorControl.IsCursorCaptureEnabled(false);
        if(cursorControl.IsCursorCaptureEnabled()) throw winrt::hresult_error(E_ACCESSDENIED);
        // A denied borderless flag is simply ignored by Windows. No access
        // request or picker is shown; cursor exclusion needs neither one.
        auto borderControl=session.try_as<IGraphicsCaptureSession3>();
        bool borderRequired=true;
        if(borderControl) {
            try { borderControl.IsBorderRequired(false); } catch(const winrt::hresult_error&) {}
            borderRequired=borderControl.IsBorderRequired();
        }
        session.StartCapture();
        std::cout << "Windows Graphics Capture: " << size.Width << 'x' << size.Height
            << ", cursor=false, border-request=" << (borderRequired?"required":"disabled") << '\n';
    }

    ComPtr<ID3D11Texture2D> poll() {
        apartment.checkThread();
        if(closed->load(std::memory_order_acquire)) throw winrt::hresult_error(RO_E_CLOSED);
        closeFrame(retained);
        Direct3D11CaptureFrame latest{nullptr};
        // A finite drain favors the newest frame without chasing a producer
        // indefinitely or delaying input when display refresh is very high.
        for(int i=0;i<BufferCount;++i) {
            auto next=pool.TryGetNextFrame();
            if(!next) break;
            closeFrame(latest);
            latest=std::move(next);
        }
        if(closed->load(std::memory_order_acquire)) {
            closeFrame(latest);
            throw winrt::hresult_error(RO_E_CLOSED);
        }
        if(!latest) return {};
        auto content=latest.ContentSize();
        if(content.Width<=0 || content.Height<=0) {
            closeFrame(latest);
            throw winrt::hresult_error(E_UNEXPECTED);
        }
        if(content.Width!=size.Width || content.Height!=size.Height) {
            closeFrame(latest);
            pool.Recreate(device,PixelFormat,BufferCount,content);
            size=content;
            return {};
        }
        auto access=latest.Surface().as<DxgiInterfaceAccess>();
        ComPtr<ID3D11Texture2D> texture;
        winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(&texture)));
        D3D11_TEXTURE2D_DESC description{}; texture->GetDesc(&description);
        if(description.Width!=static_cast<UINT>(size.Width) || description.Height!=static_cast<UINT>(size.Height)) {
            closeFrame(latest);
            throw winrt::hresult_error(E_UNEXPECTED);
        }
        retained=std::move(latest);
        return texture;
    }
};

CursorlessCapture::CursorlessCapture(ID3D11Device* device,HMONITOR monitor):impl_(std::make_unique<Impl>()) {
    impl_->start(device,monitor);
}
CursorlessCapture::~CursorlessCapture()=default;
bool CursorlessCapture::supported() noexcept {
    try { CaptureApartment apartment; return captureSupported(); }
    catch(...) { return false; }
}
ComPtr<ID3D11Texture2D> CursorlessCapture::poll() { return impl_->poll(); }
