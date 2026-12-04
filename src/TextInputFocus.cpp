#include "TextInputFocus.h"
#include <objbase.h>
#include <oleauto.h>
#include <UIAutomationClient.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"oleaut32.lib")
#pragma comment(lib,"uiautomationcore.lib")

namespace {
using Microsoft::WRL::ComPtr;
using Clock=std::chrono::steady_clock;
struct ClickRequest {
    POINT point{};
    HWND root=nullptr;
    DWORD process=0;
    unsigned long long generation=0;
    Clock::time_point started{},expires{};
};

bool currentRequest(const ClickRequest& request,unsigned long long generation,
    Clock::time_point now,HWND foreground,DWORD process) {
    return request.root && request.generation==generation && now<request.expires &&
        request.root==foreground && request.process && request.process==process;
}
bool validRequest(const ClickRequest& request,unsigned long long generation) {
    DWORD process=0;
    GetWindowThreadProcessId(request.root,&process);
    return currentRequest(request,generation,Clock::now(),GetForegroundWindow(),process);
}

std::optional<bool> cachedBool(IUIAutomationElement* element,PROPERTYID property) {
    VARIANT value{};
    const HRESULT hr=element->GetCachedPropertyValueEx(property,TRUE,&value);
    std::optional<bool> result;
    if(SUCCEEDED(hr) && value.vt==VT_BOOL) result=value.boolVal!=VARIANT_FALSE;
    VariantClear(&value);
    return result;
}
bool cachedTrue(IUIAutomationElement* element,PROPERTYID property) {
    return cachedBool(element,property).value_or(false);
}
bool focusedClick(bool hasFocus,bool focusable,RECT bounds,POINT clicked) {
    if(!hasFocus || !focusable || bounds.right<=bounds.left || bounds.bottom<=bounds.top) return false;
    InflateRect(&bounds,4,4);
    return PtInRect(&bounds,clicked)!=FALSE;
}

// Query only the read-only attribute. Never request a control's value, name,
// selection text, or document text (including password controls).
std::optional<bool> textReadOnly(IUIAutomationElement* element) {
    ComPtr<IUIAutomationTextPattern> pattern;
    if(FAILED(element->GetCurrentPatternAs(UIA_TextPatternId,IID_PPV_ARGS(&pattern)))) return {};
    ComPtr<IUIAutomationTextRange> range;
    if(FAILED(pattern->get_DocumentRange(&range)) || !range) return {};
    VARIANT value{};
    const HRESULT hr=range->GetAttributeValue(UIA_IsReadOnlyAttributeId,&value);
    std::optional<bool> result;
    if(SUCCEEDED(hr) && value.vt==VT_BOOL) result=value.boolVal!=VARIANT_FALSE;
    VariantClear(&value);
    return result;
}
bool editable(IUIAutomationElement* element) {
    if(!cachedTrue(element,UIA_IsEnabledPropertyId)) return false;
    CONTROLTYPEID kind=0;
    if(FAILED(element->get_CachedControlType(&kind))) return false;
    if(kind!=UIA_EditControlTypeId && kind!=UIA_DocumentControlTypeId &&
        kind!=UIA_ComboBoxControlTypeId && kind!=UIA_CustomControlTypeId) return false;
    if(cachedTrue(element,UIA_IsValuePatternAvailablePropertyId)) {
        if(auto readOnly=cachedBool(element,UIA_ValueIsReadOnlyPropertyId)) return !*readOnly;
    }
    if(cachedTrue(element,UIA_IsTextPatternAvailablePropertyId)) {
        if(auto readOnly=textReadOnly(element)) return !*readOnly;
    }
    // TextPattern alone also describes web pages and read-only documents.
    // Unknown editability must not make a keyboard cover the user's view.
    return false;
}

struct Automation {
    ComPtr<IUIAutomation> client;
    ComPtr<IUIAutomationCacheRequest> cache;
    Automation() {
        HRESULT hr=CoCreateInstance(CLSID_CUIAutomation8,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&client));
        if(FAILED(hr)) hr=CoCreateInstance(CLSID_CUIAutomation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&client));
        if(FAILED(hr)) return;
        ComPtr<IUIAutomation2> bounded;
        if(SUCCEEDED(client.As(&bounded))) {
            bounded->put_ConnectionTimeout(250);
            bounded->put_TransactionTimeout(250);
        }
        if(FAILED(client->CreateCacheRequest(&cache))) { client.Reset(); return; }
        cache->put_TreeScope(TreeScope_Element);
        constexpr PROPERTYID properties[]={UIA_ControlTypePropertyId,UIA_IsEnabledPropertyId,
            UIA_IsKeyboardFocusablePropertyId,UIA_HasKeyboardFocusPropertyId,UIA_BoundingRectanglePropertyId,
            UIA_IsValuePatternAvailablePropertyId,UIA_ValueIsReadOnlyPropertyId,UIA_IsTextPatternAvailablePropertyId};
        for(PROPERTYID property:properties) {
            if(FAILED(cache->AddProperty(property))) { client.Reset(); cache.Reset(); return; }
        }
    }
    bool focusedEditable(POINT clicked) {
        if(!client) return false;
        ComPtr<IUIAutomationElement> element;
        if(FAILED(client->GetFocusedElementBuildCache(cache.Get(),&element)) || !element) return false;
        RECT bounds{};
        if(FAILED(element->get_CachedBoundingRectangle(&bounds))) return false;
        if(!focusedClick(cachedTrue(element.Get(),UIA_HasKeyboardFocusPropertyId),
            cachedTrue(element.Get(),UIA_IsKeyboardFocusablePropertyId),bounds,clicked)) return false;
        return editable(element.Get());
    }
    bool windowEditable(HWND window) {
        ComPtr<IUIAutomationElement> element;
        return client && SUCCEEDED(client->ElementFromHandleBuildCache(window,cache.Get(),&element)) &&
            element && editable(element.Get());
    }
};
struct ComApartment {
    HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~ComApartment() { if(SUCCEEDED(result)) CoUninitialize(); }
};
}

struct TextInputFocus::Impl {
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic<unsigned long long> generation{0};
    std::atomic<bool> resultReady{false};
    std::atomic<bool> armed{false};
    bool stopping=false,workerStarted=false;
    std::optional<ClickRequest> pending;
    ClickRequest result;

    // Called with mutex held. Starting on the first click avoids a thread and
    // its stack at startup, while all later probes reuse the same sleeping worker.
    bool startWorker(const std::shared_ptr<Impl>& state) {
        if(workerStarted) return false;
        // Shared state outlives the owner if an accessibility provider ignores
        // its timeout; shutdown must never join a stalled foreign COM call.
        std::thread([state] {
            try { state->work(); }
            catch(...) { state->workerFailed(); }
        }).detach();
        workerStarted=true;
        return true;
    }

    void workerFailed() {
        std::lock_guard<std::mutex> lock(mutex);
        // Keep failure optional and allow the next click to retry. A failed
        // worker cannot service a newer pending click or publish a stale result.
        workerStarted=false;
        pending.reset();
        resultReady.store(false,std::memory_order_release);
        armed.store(false,std::memory_order_release);
    }

    void finishProbe(const ClickRequest& request) {
        std::lock_guard<std::mutex> lock(mutex);
        if(generation.load()==request.generation && !resultReady.load(std::memory_order_acquire))
            armed.store(false,std::memory_order_release);
    }

    void work() {
        // Do not load UI Automation until a real click requests it.
        std::optional<ComApartment> apartment;
        std::unique_ptr<Automation> automation;
        for(;;) {
            ClickRequest request;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock,[&]{return stopping || pending.has_value();});
                if(stopping) return;
                request=*pending;
                pending.reset();
            }
            if(!apartment) apartment.emplace();
            if(FAILED(apartment->result)) { finishProbe(request); continue; }
            if(!automation) automation=std::make_unique<Automation>();
            // Click delivery and focus changes can lag the mouse-up packet.
            for(int delay:{60,180,360}) {
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    const bool interrupted=wake.wait_until(lock,request.started+std::chrono::milliseconds(delay),[&]{
                        return stopping || generation.load()!=request.generation;
                    });
                    if(stopping) return;
                    if(interrupted) break;
                }
                if(!validRequest(request,generation.load())) break;
                const bool shouldOpen=automation->focusedEditable(request.point);
                if(!shouldOpen) continue;
                if(!validRequest(request,generation.load())) break;
                std::lock_guard<std::mutex> lock(mutex);
                if(!stopping && generation.load()==request.generation) {
                    result=request;
                    resultReady.store(true,std::memory_order_release);
                }
                break;
            }
            finishProbe(request);
        }
    }
};

TextInputFocus::TextInputFocus():impl_(std::make_shared<Impl>()) {}
TextInputFocus::~TextInputFocus() {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->stopping=true;
        impl_->generation.fetch_add(1);
        impl_->pending.reset();
        impl_->resultReady.store(false,std::memory_order_release);
        impl_->armed.store(false,std::memory_order_release);
    }
    impl_->wake.notify_one();
}
void TextInputFocus::requestClick(POINT desktopPoint) {
    HWND hit=WindowFromPoint(desktopPoint);
    HWND root=hit?GetAncestor(hit,GA_ROOT):nullptr;
    DWORD process=0;
    if(root) GetWindowThreadProcessId(root,&process);
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        const auto generation=impl_->generation.fetch_add(1)+1;
        impl_->resultReady.store(false,std::memory_order_release);
        impl_->pending.reset();
        impl_->armed.store(root && process,std::memory_order_release);
        if(root && process) {
            const auto now=Clock::now();
            impl_->pending=ClickRequest{desktopPoint,root,process,generation,now,now+std::chrono::milliseconds(1200)};
            try { impl_->startWorker(impl_); }
            catch(...) {
                // Resource pressure must not unwind the render loop. A later
                // click can retry worker creation; manual input stays available.
                impl_->pending.reset();
                impl_->armed.store(false,std::memory_order_release);
            }
        }
    }
    impl_->wake.notify_one();
}
void TextInputFocus::cancel() {
    if(!impl_->armed.load(std::memory_order_acquire)) return;
    if(!impl_->armed.exchange(false,std::memory_order_acq_rel)) return;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->generation.fetch_add(1);
        impl_->pending.reset();
        impl_->resultReady.store(false,std::memory_order_release);
    }
    impl_->wake.notify_one();
}
bool TextInputFocus::consumeOpenRequest() {
    if(!impl_->resultReady.load(std::memory_order_acquire)) return false;
    ClickRequest result;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if(!impl_->resultReady.exchange(false,std::memory_order_acq_rel)) return false;
        impl_->armed.store(false,std::memory_order_release);
        result=impl_->result;
    }
    return validRequest(result,impl_->generation.load());
}

namespace {
class EditFixture {
    HANDLE ready_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    std::thread thread_;
    DWORD threadId_=0;
public:
    HWND frame=nullptr;
    std::array<HWND,5> controls{};
    EditFixture() {
        if(!ready_) throw std::runtime_error("Cannot create text focus test event");
        thread_=std::thread([this] {
            threadId_=GetCurrentThreadId();
            frame=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"OVR Desktop text focus fixture",WS_OVERLAPPED,
                -12000,-12000,420,300,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            if(frame) {
                controls[0]=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP,10,10,300,30,frame,nullptr,nullptr,nullptr);
                controls[1]=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_READONLY,10,50,300,30,frame,nullptr,nullptr,nullptr);
                controls[2]=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_PASSWORD,10,90,300,30,frame,nullptr,nullptr,nullptr);
                controls[3]=CreateWindowExW(0,L"BUTTON",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP,10,130,300,30,frame,nullptr,nullptr,nullptr);
                controls[4]=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_DISABLED,10,170,300,30,frame,nullptr,nullptr,nullptr);
            }
            SetEvent(ready_);
            MSG message{};
            while(GetMessageW(&message,nullptr,0,0)>0) { TranslateMessage(&message); DispatchMessageW(&message); }
            if(frame) DestroyWindow(frame);
        });
        WaitForSingleObject(ready_,5000);
    }
    ~EditFixture() {
        if(threadId_) PostThreadMessageW(threadId_,WM_QUIT,0,0);
        if(thread_.joinable()) thread_.join();
        CloseHandle(ready_);
    }
};
}
int textInputFocusSelfTest() {
    try {
        EditFixture fixture;
        ComApartment apartment;
        if(FAILED(apartment.result)) throw std::runtime_error("Cannot initialize text focus test COM");
        Automation automation;
        if(!automation.client) throw std::runtime_error("UI Automation unavailable");
        for(HWND control:fixture.controls) if(!control) throw std::runtime_error("Cannot create text focus fixture control");
        constexpr bool expected[]={true,false,true,false,false};
        for(size_t index=0;index<fixture.controls.size();++index) {
            if(automation.windowEditable(fixture.controls[index])!=expected[index])
                throw std::runtime_error("Editable/readonly/password/button/disabled classification failed at index "+std::to_string(index));
        }
        const auto now=Clock::now();
        ClickRequest request{{0,0},fixture.frame,GetCurrentProcessId(),3,now,now+std::chrono::milliseconds(1200)};
        if(!currentRequest(request,3,now,fixture.frame,GetCurrentProcessId()) ||
            currentRequest(request,4,now,fixture.frame,GetCurrentProcessId()) ||
            currentRequest(request,3,now+std::chrono::seconds(2),fixture.frame,GetCurrentProcessId()) ||
            currentRequest(request,3,now,nullptr,GetCurrentProcessId()) ||
            currentRequest(request,3,now,fixture.frame,GetCurrentProcessId()+1))
            throw std::runtime_error("Text focus stale result guard failed");
        TextInputFocus detector;
        if(detector.impl_->workerStarted)
            throw std::runtime_error("Idle text focus detector started a worker");
        const auto initialGeneration=detector.impl_->generation.load();
        for(int index=0;index<10000;++index) detector.cancel();
        if(detector.impl_->generation.load()!=initialGeneration || detector.impl_->workerStarted)
            throw std::runtime_error("Idle text focus cancellation did not use the sleeping fast path");
        detector.impl_->workerStarted=true;
        detector.impl_->pending=request;
        detector.impl_->armed.store(true);
        detector.impl_->resultReady.store(true);
        detector.impl_->workerFailed();
        if(detector.impl_->workerStarted || detector.impl_->pending || detector.impl_->armed.load() ||
            detector.impl_->resultReady.load())
            throw std::runtime_error("Text focus worker failure left a stale request or prevented retry");
        {
            std::lock_guard<std::mutex> lock(detector.impl_->mutex);
            if(!detector.impl_->startWorker(detector.impl_) || detector.impl_->startWorker(detector.impl_))
                throw std::runtime_error("Text focus detector did not reuse its single worker");
        }
        detector.impl_->result=request;
        detector.impl_->resultReady.store(true);
        detector.impl_->armed.store(true);
        if(detector.consumeOpenRequest()) throw std::runtime_error("Background fixture consumed as a focused result");
        detector.impl_->resultReady.store(true);
        detector.impl_->armed.store(true);
        detector.cancel();
        if(detector.consumeOpenRequest()) throw std::runtime_error("Cancelled detector requested keyboard");
        const RECT bounds{10,10,100,50};
        if(!focusedClick(true,true,bounds,{20,20}) || focusedClick(false,true,bounds,{20,20}) ||
            focusedClick(true,false,bounds,{20,20}) || focusedClick(true,true,bounds,{120,20}) ||
            focusedClick(true,true,RECT{0,0,0,0},{0,0}))
            throw std::runtime_error("Text focus click position/focus guard failed");
        auto disposable=std::make_unique<TextInputFocus>();
        {
            std::lock_guard<std::mutex> lock(disposable->impl_->mutex);
            disposable->impl_->startWorker(disposable->impl_);
        }
        const auto retainedWorkerState=disposable->impl_;
        const auto deletionStarted=Clock::now();
        disposable.reset();
        if(Clock::now()-deletionStarted>std::chrono::milliseconds(200) || !retainedWorkerState->stopping)
            throw std::runtime_error("Text focus disposal blocked on worker lifetime");
        std::cout << "TEXT FOCUS PASS: editable/password accepted; readonly/button/disabled rejected; focus/position/stale/expiry/window/cancel guards passed; lazy single worker, idle fast path and nonblocking disposal passed. No input sent.\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr << "TEXT FOCUS FAIL: " << error.what() << '\n';
        return 1;
    }
}
