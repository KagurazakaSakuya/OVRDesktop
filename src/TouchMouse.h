#pragma once
#include "PointerInteraction.h"

// Mouse is injected in tests so drag event ordering and cancellation can be
// checked without sending input to the user's desktop.
template<class Mouse>
bool applyTouchMouse(Mouse& mouse,const desktop::TouchResult& gesture,std::optional<bool> right) {
    auto move=[&](desktop::Vec2 point) {
        if(mouse.move(point)) return true;
        mouse.release(); return false;
    };
    if(gesture.dragStarted) {
        if(!move(gesture.wheelTarget)) return false;
        mouse.armForFreshPress(true,false);
        mouse.buttons(true,true,right);
    }
    if(!move(gesture.cursor)) return false;
    mouse.buttons(true,gesture.dragging,right);
    if(gesture.tap && !mouse.click()) { mouse.release(); return false; }
    if(gesture.wheel) {
        if(!move(gesture.wheelTarget)) return false;
        mouse.wheel(gesture.wheel);
        if(!move(gesture.cursor)) return false;
    }
    return true;
}
