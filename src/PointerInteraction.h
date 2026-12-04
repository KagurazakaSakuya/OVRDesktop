#pragma once
#include "Geometry.h"

namespace desktop {
// Radius is measured in source-desktop pixels, independent of texture scaling.
// Inside the circle the pointer stays exactly still. Outside, follow continuously.
class PointerFilter {
    std::optional<Vec2> position_;
public:
    void reset() { position_.reset(); }
    Vec2 update(Vec2 raw,float dt,float radius,float smoothingMs) {
        if(!position_ || radius<=0) { position_=raw; return raw; }
        Vec2 delta{raw.x-position_->x,raw.y-position_->y};
        float distance=std::hypot(delta.x,delta.y);
        if(distance<=radius) return *position_;
        float fraction=(distance-radius)/distance;
        // Large intentional movements reduce smoothing delay.
        float response=std::max(1.f,distance/std::max(1.f,4.f*radius));
        float alpha=smoothingMs<=0 ? 1.f : 1-std::exp(-std::max(0.f,dt)*1000.f*response/smoothingMs);
        position_->x+=delta.x*fraction*alpha;
        position_->y+=delta.y*fraction*alpha;
        return *position_;
    }
};

struct TouchResult {
    Vec2 cursor{};
    Vec2 wheelTarget{};
    int wheel=0;
    bool tap=false,held=false,scrolling=false,dragging=false,dragStarted=false;
};

class TouchGesture {
    ClickLatch latch_;
    Vec2 start_{},last_{};
    bool held_=false,moved_=false,scrolling_=false,dragging_=false;
    float age_=0,remainder_=0;
public:
    void reset() {
        latch_.update(false,false); held_=moved_=scrolling_=dragging_=false; age_=remainder_=0;
    }
    void armForFreshPress() { latch_.update(true,false); }
    TouchResult update(bool eligible,std::optional<bool> pressed,Vec2 point,float dt,
                       float threshold,float pixelsPerNotch,bool natural,float maxTapMs,float holdToDragMs=350,
                       bool(*dragTarget)(Vec2)=nullptr) {
        TouchResult result; result.cursor=point; result.wheelTarget=point;
        if(!eligible || !pressed.has_value()) { reset(); return result; }
        auto edge=latch_.update(true,*pressed);
        if(edge==ClickLatch::Edge::Down) {
            start_=last_=point; held_=true; moved_=scrolling_=dragging_=false; age_=remainder_=0;
            // Probe only a fresh press. Native title bars/resize edges need an
            // immediate mouse-down, before motion could be mistaken for scroll.
            if(dragTarget && dragTarget(point)) dragging_=result.dragStarted=true;
        }
        if(!held_) return result;
        if(edge!=ClickLatch::Edge::Down) age_+=std::max(0.f,dt);
        result.wheelTarget=start_; // Wheel target is independent of the moving visible/OS pointer.
        result.held=true;
        float dx=point.x-start_.x,dy=point.y-start_.y;
        if(std::hypot(dx,dy)>threshold) moved_=true;
        // A slight drift cancels a tap, but must not permanently disable holding
        // to drag. Once a drag starts it owns this press until release/cancel.
        if(*pressed && !scrolling_ && !dragging_ && age_*1000.f>=holdToDragMs) {
            dragging_=true; result.dragStarted=true;
        }
        float movement=0;
        // Require clear vertical intent rather than letting the first noisy
        // sample just outside the tap radius lock the entire press into scroll.
        const float scrollThreshold=std::max(1.f,threshold)*2.f;
        if(*pressed && !dragging_ && !scrolling_ && std::abs(dy)>scrollThreshold && std::abs(dy)>std::abs(dx)) {
            scrolling_=true;
            movement=dy-std::copysign(threshold,dy);
        } else if(scrolling_) movement=point.y-last_.y;
        last_=point;
        if(scrolling_ && *pressed) {
            remainder_+=movement*120.f/std::max(1.f,pixelsPerNotch)*(natural?1.f:-1.f);
            result.wheel=int(remainder_); remainder_-=float(result.wheel);
        }
        result.scrolling=scrolling_;
        result.dragging=dragging_ && *pressed;
        if(edge==ClickLatch::Edge::Up) {
            result.tap=!dragging_ && !scrolling_ && !moved_ && age_*1000.f<=maxTapMs;
            held_=dragging_=false; result.held=false; remainder_=0;
        }
        return result;
    }
};

}
