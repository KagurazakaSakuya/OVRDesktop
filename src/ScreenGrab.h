#pragma once
#include "Geometry.h"

namespace desktop {
inline float stickAxis(float value,float deadzone) {
    if(!std::isfinite(value)) return 0;
    deadzone=std::clamp(deadzone,0.f,.95f);
    if(std::abs(value)<=deadzone) return 0;
    return std::copysign((std::min(1.f,std::abs(value))-deadzone)/(1-deadzone),value);
}

struct StickCommand { Vec2 grab{}; float scroll=0; };
class ScreenStick {
    bool scrollBlocked_=false;
public:
    void reset() { scrollBlocked_=true; }
    void armForFreshMovement() { scrollBlocked_=false; }
    StickCommand update(bool grabbing,std::optional<Vec2> raw,float grabDeadzone) {
        if(!raw || !std::isfinite(raw->x) || !std::isfinite(raw->y)) { reset(); return {}; }
        if(grabbing) {
            scrollBlocked_=true;
            return {{stickAxis(raw->x,grabDeadzone),stickAxis(raw->y,grabDeadzone)},0};
        }
        // Releasing the grip while still pushing the stick must not scroll the desktop.
        if(scrollBlocked_) {
            if(std::abs(raw->x)>.2f || std::abs(raw->y)>.2f) return {};
            scrollBlocked_=false;
        }
        return {{},stickAxis(raw->y,.2f)};
    }
};

inline void adjustGrab(Transform& handToScreen,float& width,Vec2 axes,float dt,float resizeSpeed,float distanceSpeed) {
    if(!std::isfinite(dt) || dt<=0) return;
    dt=std::min(dt,.05f); // Avoid jumps after a stalled frame.
    auto step=[](float current,float delta,float lo,float hi) {
        // A manually placed screen can start outside the stick's normal range.
        // Allow moving back in, but never snap to a limit or move farther out.
        return std::clamp(current+delta,std::min(current,lo),std::max(current,hi));
    };
    if(std::isfinite(axes.x) && axes.x!=0)
        width=step(width,std::clamp(axes.x,-1.f,1.f)*resizeSpeed*dt,.3f,6.f);
    if(std::isfinite(axes.y) && axes.y!=0) {
        float depth=-handToScreen.m[2][3];
        depth=step(depth,std::clamp(axes.y,-1.f,1.f)*distanceSpeed*dt,.25f,10.f);
        // Translate along the aim direction in controller space. Retain roll, pitch,
        // yaw and the lateral grab offset, including when the user is side-lying.
        handToScreen.m[2][3]=-depth;
    }
}
}
