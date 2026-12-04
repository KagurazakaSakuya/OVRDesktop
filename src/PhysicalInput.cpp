#include "PhysicalInput.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <bitset>
#include <iostream>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace {
constexpr wchar_t ObserverClass[]=L"OVRDesktop.PhysicalInput.Observer";
constexpr DWORD ObserverFlags=RIDEV_INPUTSINK|RIDEV_DEVNOTIFY;

unsigned normalizedKey(const RAWKEYBOARD& key) noexcept {
    if(key.VKey==0 || key.VKey>=255 || key.MakeCode==0xff) return 0;
    if(key.VKey==VK_SHIFT) {
        const UINT mapped=MapVirtualKeyW(key.MakeCode,MAPVK_VSC_TO_VK_EX);
        return mapped==VK_RSHIFT?VK_RSHIFT:VK_LSHIFT;
    }
    if(key.VKey==VK_CONTROL) return key.Flags&RI_KEY_E0?VK_RCONTROL:VK_LCONTROL;
    if(key.VKey==VK_MENU) return key.Flags&RI_KEY_E0?VK_RMENU:VK_LMENU;
    return key.VKey;
}

struct DeviceState {
    std::bitset<256> keys;
    LONG absoluteX=0,absoluteY=0;
    bool absoluteKnown=false;
};

class ObservedState {
    mutable std::mutex mutex_;
    std::map<HANDLE,DeviceState> devices_;
    std::array<unsigned,256> keyCounts_{};
    std::bitset<256> seededKeys_;
    std::array<std::atomic<std::uint64_t>,4> keyBits_{};
    unsigned heldCount_=0;
    std::atomic<std::uint64_t> sequence_{0},generation_{0},lastActivityMs_{0};
    std::atomic<bool> held_{false},ready_{false};

    void key(DeviceState& device,unsigned code,bool down) noexcept {
        if(code>=256) return;
        const std::uint64_t bit=std::uint64_t{1}<<(code%64);
        // A key already held at startup has no device identity until its first
        // packet. Transfer or release that provisional state on a real event.
        if(seededKeys_[code]) {
            seededKeys_[code]=false;
            --heldCount_;
            if(--keyCounts_[code]==0) keyBits_[code/64].fetch_and(~bit,std::memory_order_relaxed);
        }
        if(device.keys[code]==down) return;
        device.keys[code]=down;
        if(down) {
            ++heldCount_;
            if(++keyCounts_[code]==1) keyBits_[code/64].fetch_or(bit,std::memory_order_relaxed);
        } else {
            --heldCount_;
            if(--keyCounts_[code]==0) keyBits_[code/64].fetch_and(~bit,std::memory_order_relaxed);
        }
    }
    void publish(bool activity,std::uint64_t now) noexcept {
        held_.store(heldCount_!=0,std::memory_order_relaxed);
        if(activity) {
            lastActivityMs_.store(now,std::memory_order_relaxed);
            generation_.fetch_add(1,std::memory_order_relaxed);
        }
    }
    struct Update {
        std::atomic<std::uint64_t>& sequence;
        explicit Update(std::atomic<std::uint64_t>& value):sequence(value) {
            sequence.fetch_add(1,std::memory_order_acq_rel);
        }
        ~Update() { sequence.fetch_add(1,std::memory_order_release); }
    };
public:
    void process(const RAWINPUT& input,std::uint64_t now) {
        if(input.header.dwType!=RIM_TYPEMOUSE && input.header.dwType!=RIM_TYPEKEYBOARD) return;
        if((input.header.dwType==RIM_TYPEMOUSE && input.data.mouse.ulExtraInformation==PhysicalInputOwnEventTag) ||
           (input.header.dwType==RIM_TYPEKEYBOARD && input.data.keyboard.ExtraInformation==PhysicalInputOwnEventTag)) return;
        const unsigned code=input.header.dwType==RIM_TYPEKEYBOARD?normalizedKey(input.data.keyboard):0;
        if(input.header.dwType==RIM_TYPEKEYBOARD && code==0) return;
        std::lock_guard<std::mutex> lock(mutex_);
        // Do any allocation before publishing an in-progress snapshot.
        DeviceState* device=nullptr;
        if(input.header.dwType==RIM_TYPEKEYBOARD || input.data.mouse.usButtonFlags ||
           (input.data.mouse.usFlags&MOUSE_MOVE_ABSOLUTE)) device=&devices_[input.header.hDevice];
        Update update(sequence_);
        if(input.header.dwType==RIM_TYPEKEYBOARD) {
            key(*device,code,(input.data.keyboard.Flags&RI_KEY_BREAK)==0);
            // Pause is an impulse on PC keyboards and need not deliver a break packet.
            if(code==VK_PAUSE) key(*device,code,false);
            publish(true,now);
            return;
        }
        const RAWMOUSE& mouse=input.data.mouse;
        bool moved=mouse.lLastX!=0 || mouse.lLastY!=0;
        if(mouse.usFlags&MOUSE_MOVE_ABSOLUTE) {
            moved=!device->absoluteKnown || device->absoluteX!=mouse.lLastX || device->absoluteY!=mouse.lLastY;
            device->absoluteKnown=true;
            device->absoluteX=mouse.lLastX;
            device->absoluteY=mouse.lLastY;
        }
        constexpr std::array<USHORT,5> downFlags{{RI_MOUSE_LEFT_BUTTON_DOWN,RI_MOUSE_RIGHT_BUTTON_DOWN,
            RI_MOUSE_MIDDLE_BUTTON_DOWN,RI_MOUSE_BUTTON_4_DOWN,RI_MOUSE_BUTTON_5_DOWN}};
        constexpr std::array<USHORT,5> upFlags{{RI_MOUSE_LEFT_BUTTON_UP,RI_MOUSE_RIGHT_BUTTON_UP,
            RI_MOUSE_MIDDLE_BUTTON_UP,RI_MOUSE_BUTTON_4_UP,RI_MOUSE_BUTTON_5_UP}};
        constexpr std::array<unsigned,5> codes{{VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2}};
        bool buttons=false;
        for(size_t i=0;i<codes.size();++i) {
            if(mouse.usButtonFlags&downFlags[i]) { key(*device,codes[i],true); buttons=true; }
            if(mouse.usButtonFlags&upFlags[i]) { key(*device,codes[i],false); buttons=true; }
        }
        const bool wheel=(mouse.usButtonFlags&(RI_MOUSE_WHEEL|RI_MOUSE_HWHEEL)) && mouse.usButtonData!=0;
        publish(moved || buttons || wheel,now);
    }
    void remove(HANDLE handle,std::uint64_t now) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found=devices_.find(handle);
        if(found==devices_.end()) return;
        Update update(sequence_);
        const bool released=found->second.keys.any();
        for(unsigned code=0;code<256;++code) if(found->second.keys[code]) key(found->second,code,false);
        devices_.erase(found);
        publish(released,now);
    }
    void resetHeld() {
        std::lock_guard<std::mutex> lock(mutex_);
        Update update(sequence_);
        for(auto& device:devices_) device.second.keys.reset();
        seededKeys_.reset();
        keyCounts_.fill(0);
        for(auto& bits:keyBits_) bits.store(0,std::memory_order_relaxed);
        heldCount_=0;
        publish(false,0);
    }
    template<class IsDown> void reconcileHeld(IsDown isDown) {
        std::lock_guard<std::mutex> lock(mutex_);
        Update update(sequence_);
        for(unsigned code=1;code<255;++code) {
            if(!keyCounts_[code] || isDown(code)) continue;
            for(auto& device:devices_) if(device.second.keys[code]) key(device.second,code,false);
            if(seededKeys_[code]) {
                seededKeys_[code]=false;
                --heldCount_;
                --keyCounts_[code];
                keyBits_[code/64].fetch_and(~(std::uint64_t{1}<<(code%64)),std::memory_order_relaxed);
            }
        }
        publish(false,0);
    }
    void seedHeld(const std::bitset<256>& keys,std::uint64_t now) {
        std::lock_guard<std::mutex> lock(mutex_);
        Update update(sequence_);
        for(unsigned code=1;code<255;++code) {
            if(!keys[code] || seededKeys_[code]) continue;
            seededKeys_[code]=true;
            ++heldCount_;
            if(++keyCounts_[code]==1) keyBits_[code/64].fetch_or(std::uint64_t{1}<<(code%64),std::memory_order_relaxed);
        }
        publish(keys.any(),now);
    }
    void setReady(bool ready) {
        std::lock_guard<std::mutex> lock(mutex_);
        Update update(sequence_);
        ready_.store(ready,std::memory_order_relaxed);
    }
    PhysicalInputSnapshot snapshot() const noexcept {
        PhysicalInputSnapshot result;
        for(;;) {
            const auto before=sequence_.load(std::memory_order_acquire);
            if(before&1) continue;
            result={generation_.load(std::memory_order_relaxed),lastActivityMs_.load(std::memory_order_relaxed),
                held_.load(std::memory_order_relaxed),ready_.load(std::memory_order_relaxed)};
            std::atomic_thread_fence(std::memory_order_acquire);
            if(sequence_.load(std::memory_order_relaxed)==before) return result;
        }
    }
    bool keyHeld(unsigned code) const noexcept {
        if(code==VK_CONTROL) return keyHeld(VK_LCONTROL) || keyHeld(VK_RCONTROL);
        if(code==VK_SHIFT) return keyHeld(VK_LSHIFT) || keyHeld(VK_RSHIFT);
        if(code==VK_MENU) return keyHeld(VK_LMENU) || keyHeld(VK_RMENU);
        return code<256 && (keyBits_[code/64].load(std::memory_order_relaxed)&(std::uint64_t{1}<<(code%64)))!=0;
    }
};

bool observerRegistered(HWND target=nullptr) {
    UINT count=0;
    if(GetRegisteredRawInputDevices(nullptr,&count,sizeof(RAWINPUTDEVICE))==UINT(-1)) return false;
    std::vector<RAWINPUTDEVICE> devices(count);
    if(count && GetRegisteredRawInputDevices(devices.data(),&count,sizeof(RAWINPUTDEVICE))==UINT(-1)) return false;
    bool mouse=false,keyboard=false;
    for(const auto& device:devices) {
        // Some Windows versions omit DEVNOTIFY when reporting registration.
        if(device.usUsagePage!=1 || (target && device.hwndTarget!=target) ||
           (device.dwFlags&~RIDEV_DEVNOTIFY)!=RIDEV_INPUTSINK) continue;
        if(device.usUsage==2) mouse=true;
        if(device.usUsage==6) keyboard=true;
    }
    return mouse && keyboard;
}
}

struct PhysicalInput::Impl {
    ObservedState state;
    HANDLE stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    HANDLE started=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    std::thread worker;
    std::atomic<bool> warned{false};

    ~Impl() {
        if(stop) SetEvent(stop);
        if(worker.joinable()) worker.join();
        if(started) CloseHandle(started);
        if(stop) CloseHandle(stop);
    }
    void fail(const char* operation,DWORD error) noexcept {
        state.setReady(false);
        if(!warned.exchange(true)) std::cerr<<"Physical input observer failed ("<<operation<<"): "<<error<<'\n';
    }
    static LRESULT CALLBACK windowProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam) {
        auto* self=reinterpret_cast<Impl*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if(message==WM_NCCREATE) {
            self=static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
            SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(self) {
            try {
                if(message==WM_INPUT) {
                    RAWINPUT input{};
                    UINT bytes=sizeof(input);
                    const UINT read=GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam),RID_INPUT,&input,&bytes,sizeof(RAWINPUTHEADER));
                    if(read!=UINT(-1) && read>=sizeof(RAWINPUTHEADER)) self->state.process(input,GetTickCount64());
                    else self->fail("read",GetLastError());
                } else if(message==WM_INPUT_DEVICE_CHANGE && wParam==GIDC_REMOVAL) {
                    self->state.remove(reinterpret_cast<HANDLE>(lParam),GetTickCount64());
                }
            } catch(...) { self->fail("event",ERROR_NOT_ENOUGH_MEMORY); }
        }
        // WM_INPUT foreground messages require the default cleanup path.
        return DefWindowProcW(window,message,wParam,lParam);
    }
    void run() noexcept {
        HWND window=nullptr;
        bool registered=false;
        try {
            const HINSTANCE instance=GetModuleHandleW(nullptr);
            WNDCLASSW type{}; type.lpfnWndProc=windowProc; type.hInstance=instance; type.lpszClassName=ObserverClass;
            if(!RegisterClassW(&type) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) {
                fail("class",GetLastError()); SetEvent(started); return;
            }
            window=CreateWindowExW(0,ObserverClass,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,instance,this);
            if(!window) { fail("window",GetLastError()); SetEvent(started); return; }
            RAWINPUTDEVICE devices[]={{1,2,ObserverFlags,window},{1,6,ObserverFlags,window}};
            registered=RegisterRawInputDevices(devices,2,sizeof(RAWINPUTDEVICE))!=FALSE;
            if(!registered) { fail("registration",GetLastError()); SetEvent(started); DestroyWindow(window); return; }
            // Seed only before overlay input is enabled. Later GetAsyncKeyState
            // also includes our injected keys and must not invent physical holds.
            std::bitset<256> initialKeys;
            for(unsigned code=1;code<255;++code) {
                if(code==VK_CONTROL || code==VK_SHIFT || code==VK_MENU || code==VK_PAUSE) continue;
                if(GetAsyncKeyState(static_cast<int>(code))&0x8000) initialKeys.set(code);
            }
            state.seedHeld(initialKeys,GetTickCount64());
            state.setReady(true);
            SetEvent(started);
            bool done=false;
            while(!done) {
                const DWORD wait=MsgWaitForMultipleObjectsEx(1,&stop,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
                if(wait==WAIT_OBJECT_0) break;
                if(wait!=WAIT_OBJECT_0+1) { fail("message wait",GetLastError()); break; }
                MSG message{};
                // A saturated high-polling mouse must not postpone the stop event.
                for(unsigned count=0;count<256 && PeekMessageW(&message,nullptr,0,0,PM_REMOVE);++count) {
                    if(message.message==WM_QUIT) { done=true; break; }
                    DispatchMessageW(&message);
                }
            }
        } catch(...) { fail("startup",ERROR_NOT_ENOUGH_MEMORY); SetEvent(started); }
        state.setReady(false);
        if(registered) {
            RAWINPUTDEVICE devices[]={{1,2,RIDEV_REMOVE,nullptr},{1,6,RIDEV_REMOVE,nullptr}};
            RegisterRawInputDevices(devices,2,sizeof(RAWINPUTDEVICE));
        }
        if(window) DestroyWindow(window);
        state.resetHeld();
    }
    bool start() {
        if(!stop || !started) { fail("event handle",GetLastError()); return false; }
        worker=std::thread([this] { run(); });
        if(WaitForSingleObject(started,5000)!=WAIT_OBJECT_0) {
            fail("startup timeout",ERROR_TIMEOUT);
            SetEvent(stop);
            return false;
        }
        return state.snapshot().ready;
    }
};

PhysicalInput::PhysicalInput() noexcept {
    try {
        impl_=std::make_unique<Impl>();
        impl_->start();
    } catch(...) { std::cerr<<"Physical input observer could not start.\n"; impl_.reset(); }
}
PhysicalInput::~PhysicalInput()=default;
PhysicalInputSnapshot PhysicalInput::snapshot() const noexcept { return impl_?impl_->state.snapshot():PhysicalInputSnapshot{}; }
bool PhysicalInput::keyHeld(unsigned virtualKey) const noexcept { return impl_ && impl_->state.keyHeld(virtualKey); }
void PhysicalInput::resetHeld() noexcept {
    if(impl_) impl_->state.reconcileHeld([](unsigned code) { return (GetAsyncKeyState(static_cast<int>(code))&0x8000)!=0; });
}

int physicalInputSelfTest() {
    unsigned checks=0;
    auto require=[&](bool value,const char* message) {
        ++checks;
        if(!value) { std::cerr<<"Physical input test failed: "<<message<<'\n'; return false; }
        return true;
    };
    ObservedState state;
    RAWINPUT input{}; input.header.dwType=RIM_TYPEMOUSE; input.header.hDevice=reinterpret_cast<HANDLE>(std::uintptr_t{1});
    state.setReady(true);
    state.process(input,1);
    if(!require(state.snapshot().generation==0,"empty packets are idle")) return 1;
    input.data.mouse.lLastX=1; state.process(input,2);
    if(!require(state.snapshot().generation==1 && state.snapshot().lastActivityMs==2,"movement is observed")) return 1;
    input.data.mouse.lLastX=0; input.data.mouse.usButtonFlags=RI_MOUSE_LEFT_BUTTON_DOWN; state.process(input,3);
    if(!require(state.snapshot().held && state.keyHeld(VK_LBUTTON),"left button held")) return 1;
    input.header.hDevice=reinterpret_cast<HANDLE>(std::uintptr_t{2}); state.process(input,4);
    input.header.hDevice=reinterpret_cast<HANDLE>(std::uintptr_t{1}); input.data.mouse.usButtonFlags=RI_MOUSE_LEFT_BUTTON_UP; state.process(input,5);
    if(!require(state.keyHeld(VK_LBUTTON),"another mouse remains held")) return 1;
    state.remove(reinterpret_cast<HANDLE>(std::uintptr_t{2}),6);
    if(!require(!state.snapshot().held && !state.keyHeld(VK_LBUTTON),"unplug releases only that device")) return 1;
    input.data.mouse.usButtonFlags=RI_MOUSE_WHEEL; input.data.mouse.usButtonData=WHEEL_DELTA; state.process(input,7);
    if(!require(state.snapshot().lastActivityMs==7,"wheel is observed")) return 1;
    input={}; input.header.dwType=RIM_TYPEKEYBOARD; input.header.hDevice=reinterpret_cast<HANDLE>(std::uintptr_t{3});
    input.data.keyboard.VKey=VK_CONTROL; input.data.keyboard.Flags=RI_KEY_E0; state.process(input,8);
    if(!require(state.keyHeld(VK_RCONTROL) && state.keyHeld(VK_CONTROL) && !state.keyHeld(VK_LCONTROL),"right modifier normalization")) return 1;
    input.data.keyboard.Flags=RI_KEY_E0|RI_KEY_BREAK; state.process(input,9);
    if(!require(!state.keyHeld(VK_CONTROL),"modifier break")) return 1;
    input.data.keyboard.VKey=VK_SHIFT; input.data.keyboard.MakeCode=0x36; input.data.keyboard.Flags=0; state.process(input,10);
    if(!require(state.keyHeld(VK_RSHIFT) && state.keyHeld(VK_SHIFT),"right shift normalization")) return 1;
    const auto beforeReset=state.snapshot(); state.resetHeld();
    if(!require(!state.snapshot().held && state.snapshot().generation==beforeReset.generation &&
        state.snapshot().lastActivityMs==beforeReset.lastActivityMs,"desktop reset does not fabricate activity")) return 1;
    input.data.keyboard.VKey=VK_PAUSE; input.data.keyboard.MakeCode=0x45; state.process(input,11);
    if(!require(!state.snapshot().held,"Pause impulse cannot stick")) return 1;
    input.data.keyboard.VKey=255; state.process(input,12);
    if(!require(state.snapshot().lastActivityMs==11,"unmapped key ignored")) return 1;
    input={}; input.header.dwType=RIM_TYPEMOUSE; input.data.mouse.usFlags=MOUSE_MOVE_ABSOLUTE;
    input.data.mouse.lLastX=123; input.data.mouse.lLastY=456; state.process(input,13); state.process(input,14);
    if(!require(state.snapshot().lastActivityMs==13,"unchanged absolute position is idle")) return 1;
    input.data.mouse.lLastX=124; input.data.mouse.ulExtraInformation=PhysicalInputOwnEventTag; state.process(input,15);
    if(!require(state.snapshot().lastActivityMs==13,"own mouse injection ignored")) return 1;
    input={}; input.header.dwType=RIM_TYPEKEYBOARD; input.data.keyboard.VKey='A';
    input.data.keyboard.ExtraInformation=PhysicalInputOwnEventTag; state.process(input,16);
    if(!require(state.snapshot().lastActivityMs==13 && !state.keyHeld('A'),"own keyboard injection ignored")) return 1;
    std::bitset<256> initial; initial.set(VK_LBUTTON); initial.set(VK_LCONTROL); state.seedHeld(initial,17);
    if(!require(state.keyHeld(VK_LBUTTON) && state.keyHeld(VK_CONTROL),"keys already held at startup")) return 1;
    input.data.keyboard.ExtraInformation=0; input.data.keyboard.VKey=VK_CONTROL; input.data.keyboard.Flags=RI_KEY_BREAK;
    state.process(input,18);
    if(!require(!state.keyHeld(VK_CONTROL) && state.keyHeld(VK_LBUTTON),"real release clears startup modifier")) return 1;
    input={}; input.header.dwType=RIM_TYPEMOUSE; input.data.mouse.usButtonFlags=RI_MOUSE_LEFT_BUTTON_DOWN; state.process(input,19);
    input.data.mouse.usButtonFlags=RI_MOUSE_LEFT_BUTTON_UP; state.process(input,20);
    if(!require(!state.snapshot().held,"startup key transfers to device without a stuck duplicate")) return 1;
    input.data.mouse.usButtonFlags=RI_MOUSE_LEFT_BUTTON_DOWN|RI_MOUSE_RIGHT_BUTTON_DOWN; state.process(input,21);
    state.reconcileHeld([](unsigned code) { return code==VK_LBUTTON; });
    if(!require(state.keyHeld(VK_LBUTTON) && !state.keyHeld(VK_RBUTTON),"desktop return preserves current physical drag")) return 1;
    state.reconcileHeld([](unsigned) { return false; });
    if(!require(!state.snapshot().held && state.snapshot().lastActivityMs==21,"desktop return clears only missed releases")) return 1;
    for(unsigned round=0;round<2;++round) {
        PhysicalInput observer;
        if(!require(observer.snapshot().ready && observerRegistered(),"passive mouse/keyboard registration")) return 1;
    }
    if(!require(!observerRegistered(),"observer unregisters on shutdown")) return 1;
    std::cout<<"Physical input observer: PASS ("<<checks<<" checks; no input injected).\n";
    return 0;
}
