#pragma once
#include "Geometry.h"

namespace desktop {
// Capture the entire current head-to-screen transform, including side offsets
// and roll, so changing attachment mode never recenters the user's placement.
class HudAttachment {
    bool enabled_=false,anchored_=false;
    Transform headToScreen_;
public:
    explicit HudAttachment(bool enabled=false):enabled_(enabled) {}
    bool enabled() const { return enabled_; }
    std::optional<Transform> relativePose() const {
        return enabled_ && anchored_ ? std::optional<Transform>{headToScreen_} : std::nullopt;
    }
    void setEnabled(bool value) { if(enabled_!=value) { enabled_=value; anchored_=false; } }
    void resetTrackingSpace() { anchored_=false; }
    void anchor(const Transform& head,const Transform& screen) {
        if(!enabled_) return;
        headToScreen_=multiply(inverse(head),screen); anchored_=true;
    }
    void update(const std::optional<Transform>& head,Transform& screen) {
        if(!enabled_ || !head) return;
        if(!anchored_) anchor(*head,screen);
        screen=multiply(*head,headToScreen_);
    }
};
}
