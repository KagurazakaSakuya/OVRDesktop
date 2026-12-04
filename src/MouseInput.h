#pragma once
#include "Common.h"
#include "AdministratorInput.h"
#include <atomic>
#include <functional>

struct MouseExitState {
    std::atomic<DWORD> pendingUps{0};
    // Used only by the shutdown deadline if the render thread cannot unwind.
    void release() const {
        DWORD flags=pendingUps.load();
        if(flags) { INPUT input{}; input.type=INPUT_MOUSE; input.mi.dwFlags=flags; sendDesktopInput(1,&input,sizeof(input)); }
    }
};

inline bool onApplicationDesktop() {
    HDESK input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
    if (!input) return false;
    wchar_t inputName[256]{},appName[256]{}; DWORD needed=0;
    bool ok=GetUserObjectInformationW(input,UOI_NAME,inputName,sizeof(inputName),&needed)
        && GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,appName,sizeof(appName),&needed)
        && wcscmp(inputName,appName)==0;
    CloseDesktop(input);
    return ok;
}

class MouseInput {
    desktop::ClickLatch left_,right_;
    bool leftInjected_=false,rightInjected_=false,warned_=false;
    std::optional<desktop::Vec2> cursor_,pressOrigin_;
    std::optional<POINT> completedClick_;
    bool movedDuringPress_=false;
    const std::atomic<bool>* running_=nullptr;
    MouseExitState* exitState_=nullptr;
    std::function<bool(unsigned)> physicallyHeld_;
    std::function<UINT(UINT,INPUT*,int)> sendInput_;
    bool send(DWORD flags,DWORD data=0,LONG x=0,LONG y=0) {
        const DWORD ups=flags&(MOUSEEVENTF_LEFTUP|MOUSEEVENTF_RIGHTUP);
        // Defer our up while a real button owns the shared Windows state.
        if(physicallyHeld_ && ((ups&MOUSEEVENTF_LEFTUP && physicallyHeld_(VK_LBUTTON)) ||
            (ups&MOUSEEVENTF_RIGHTUP && physicallyHeld_(VK_RBUTTON)))) return false;
        if(running_ && !running_->load() && !ups) return false;
        DWORD pending=(flags&MOUSEEVENTF_LEFTDOWN?MOUSEEVENTF_LEFTUP:0)|(flags&MOUSEEVENTF_RIGHTDOWN?MOUSEEVENTF_RIGHTUP:0);
        if(exitState_ && pending) exitState_->pendingUps.fetch_or(pending);
        INPUT input{}; input.type=INPUT_MOUSE;
        input.mi.dwFlags=flags; input.mi.mouseData=data; input.mi.dx=x; input.mi.dy=y;
        if (sendInput_(1,&input,sizeof(input))==1) {
            if(exitState_ && ups) exitState_->pendingUps.fetch_and(~ups);
            return true;
        }
        if(exitState_ && pending) exitState_->pendingUps.fetch_and(~pending);
        if (!warned_) {
            std::cerr << "SendInput failed. Elevated target windows require matching integrity. Error=" << GetLastError() << '\n';
            warned_=true;
        }
        return false;
    }
    void button(desktop::ClickLatch& latch,bool eligible,bool pressed,bool& injected,DWORD down,DWORD up) {
        // Keep retrying an up that was blocked during a desktop or integrity transition.
        if (injected && !eligible) { if(send(up)) injected=false; }
        auto edge=latch.update(eligible,pressed);
        if (edge==desktop::ClickLatch::Edge::Down && !injected) injected=send(down);
        if (edge==desktop::ClickLatch::Edge::Up && injected && send(up)) injected=false;
        if (injected && !pressed && send(up)) injected=false;
    }
public:
    explicit MouseInput(const std::atomic<bool>* running=nullptr,MouseExitState* exitState=nullptr,
        std::function<bool(unsigned)> physicallyHeld={},std::function<UINT(UINT,INPUT*,int)> sendInput=sendDesktopInput):
        running_(running),exitState_(exitState),physicallyHeld_(std::move(physicallyHeld)),sendInput_(std::move(sendInput)){}
    ~MouseInput() { release(); }
    bool inputReleased() const { return !leftInjected_ && !rightInjected_; }
    void armForFreshPress(bool left,bool right) {
        if(left) left_.update(true,false);
        if(right) right_.update(true,false);
    }
    bool move(desktop::Vec2 pixel) {
        POINT current{};
        auto remember=[&]() {
            cursor_=pixel;
            if(pressOrigin_) {
                float dx=pixel.x-pressOrigin_->x,dy=pixel.y-pressOrigin_->y;
                movedDuringPress_=movedDuringPress_ || dx*dx+dy*dy>64.f;
            }
        };
        if(GetCursorPos(&current) && current.x==LONG(std::lround(pixel.x)) && current.y==LONG(std::lround(pixel.y))) { remember(); return true; }
        desktop::Rect virtualRect{GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN),
            GetSystemMetrics(SM_CXVIRTUALSCREEN),GetSystemMetrics(SM_CYVIRTUALSCREEN)};
        auto p=desktop::absoluteMouse(pixel,virtualRect);
        bool sent=send(MOUSEEVENTF_MOVE|MOUSEEVENTF_ABSOLUTE|MOUSEEVENTF_VIRTUALDESK,0,LONG(std::lround(p.x)),LONG(std::lround(p.y)));
        if(sent) remember();
        return sent;
    }
    void buttons(bool eligible,std::optional<bool> left,std::optional<bool> right) {
        const bool wasDown=leftInjected_;
        button(left_,eligible && left.has_value(),left.value_or(false),leftInjected_,MOUSEEVENTF_LEFTDOWN,MOUSEEVENTF_LEFTUP);
        if(!wasDown && leftInjected_) { pressOrigin_=cursor_; movedDuringPress_=false; }
        if(wasDown && !leftInjected_) {
            if(eligible && left.has_value() && !*left && !movedDuringPress_ && pressOrigin_ && cursor_)
                completedClick_=POINT{LONG(std::lround(cursor_->x)),LONG(std::lround(cursor_->y))};
            pressOrigin_.reset();
        }
        if(!eligible || !left.has_value()) pressOrigin_.reset();
        button(right_,eligible && right.has_value(),right.value_or(false),rightInjected_,MOUSEEVENTF_RIGHTDOWN,MOUSEEVENTF_RIGHTUP);
    }
    void wheel(int delta) { if(delta) send(MOUSEEVENTF_WHEEL,DWORD(delta)); }
    bool click(bool right=false) {
        release();
        bool& injected=right?rightInjected_:leftInjected_;
        DWORD down=right?MOUSEEVENTF_RIGHTDOWN:MOUSEEVENTF_LEFTDOWN;
        DWORD up=right?MOUSEEVENTF_RIGHTUP:MOUSEEVENTF_LEFTUP;
        if(injected || !send(down)) return false;
        injected=true;
        if(send(up)) {
            injected=false;
            if(!right && cursor_) completedClick_=POINT{LONG(std::lround(cursor_->x)),LONG(std::lround(cursor_->y))};
            return true;
        }
        return false; // A later release() retries the matching up.
    }
    void release() { buttons(false,false,false); completedClick_.reset(); }
    std::optional<POINT> takeLeftClick() { auto click=completedClick_; completedClick_.reset(); return click; }
};
