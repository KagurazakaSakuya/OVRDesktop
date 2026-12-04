#pragma once
#include "Common.h"

// OpenVR retains placement until it is changed. Compare exact transforms: even
// the smallest real movement must still reach the compositor.
class OverlayPlacementCache {
    desktop::Transform transform_;
    bool positioned_=false,relative_=false,sized_=false;
    float width_=0;
public:
    void invalidate() { positioned_=sized_=false; }
    bool needsPosition(const desktop::Transform& transform,bool relative) const {
        if(!positioned_ || relative_!=relative) return true;
        for(int row=0;row<3;++row) for(int col=0;col<4;++col)
            if(transform_.m[row][col]!=transform.m[row][col]) return true;
        return false;
    }
    void rememberPosition(const desktop::Transform& transform,bool relative) {
        transform_=transform; relative_=relative; positioned_=true;
    }
    bool needsWidth(float width) const { return !sized_ || width_!=width; }
    void rememberWidth(float width) { width_=width; sized_=true; }
    void position(vr::VROverlayHandle_t handle,const desktop::Transform& world,
        const std::optional<desktop::Transform>& head,const char* operation,
        const std::optional<desktop::Transform>& directRelative={}) {
        const bool relative=head.has_value();
        auto transform=relative?(directRelative?*directRelative:desktop::multiply(desktop::inverse(*head),world)):world;
        if(!needsPosition(transform,relative)) return;
        auto pose=toVR(transform);
        checkOverlay(relative?
            vr::VROverlay()->SetOverlayTransformTrackedDeviceRelative(handle,vr::k_unTrackedDeviceIndex_Hmd,&pose):
            vr::VROverlay()->SetOverlayTransformAbsolute(handle,vr::TrackingUniverseStanding,&pose),operation);
        rememberPosition(transform,relative);
    }
    void width(vr::VROverlayHandle_t handle,float value,const char* operation) {
        if(!needsWidth(value)) return;
        checkOverlay(vr::VROverlay()->SetOverlayWidthInMeters(handle,value),operation);
        rememberWidth(value);
    }
};
