#pragma once
#include "InputRouting.h"
#include "PointerInteraction.h"
#include "ScreenGrab.h"

namespace desktop {
struct PanelPlacement {
    Transform pose;
    float width=1.2f;
    bool positioned=false,locked=false;
    bool canManipulate() const { return positioned && !locked; }
    bool grab(const Transform& hand,Transform& offset,Vec2 axes,float dt,float resizeSpeed,float distanceSpeed) {
        if(!canManipulate()) return false;
        adjustGrab(offset,width,axes,dt,resizeSpeed,distanceSpeed);
        pose=multiply(hand,offset); return true;
    }
    void place(const Transform& value,float size) { pose=value; width=size; positioned=true; }
    void faceUser(const Transform& head) {
        // Explicitly reopening summons even a locked panel to the user's view;
        // the lock prevents controller manipulation, not this deliberate action.
        constexpr float downwardAngle=28.f;
        const float distance=std::max(1.2f,width*.9f);
        auto local=rotation(-downwardAngle,0,0);
        local.m[1][3]=-distance*std::tan(downwardAngle*.0174532925199433f);
        local.m[2][3]=-distance;
        place(multiply(head,local),width);
    }
};

struct ToolbarLayout {
    static constexpr int ButtonCount=7,CellWidth=180,SettingsIndex=3,PointerIndex=4,RecenterIndex=5,HudIndex=6,ToggleIndex=ButtonCount;
    static constexpr int ToggleWidth=84,Width=ButtonCount*CellWidth+ToggleWidth,Height=88;
    static float height(float screenWidth) { return screenWidth*Height/Width; }
    static float width(float screenWidth,bool collapsed) { return collapsed?screenWidth*ToggleWidth/Width:screenWidth; }
    static Transform pose(const Transform& screen,float screenWidth,float screenHeight,bool collapsed) {
        Transform offset;
        offset.m[1][3]=-(screenHeight+height(screenWidth))*.5f-.015f;
        if(collapsed) offset.m[0][3]=(screenWidth-width(screenWidth,true))*.5f;
        return multiply(screen,offset);
    }
    static int button(Vec2 uv,bool collapsed) {
        if(!std::isfinite(uv.x) || !std::isfinite(uv.y) || uv.x<0 || uv.x>=1 || uv.y<0 || uv.y>=1) return -1;
        float x=uv.x*(collapsed?ToggleWidth:Width)+(collapsed?Width-ToggleWidth:0),y=uv.y*Height;
        if(y<9 || y>=78) return -1;
        if(x>=Width-ToggleWidth+7 && x<Width-7) return ToggleIndex;
        int i=int(x/CellWidth);
        if(i>=ButtonCount) return -1;
        return x>=i*CellWidth+7 && x<(i+1)*CellWidth-7?i:-1;
    }
};

// Both hands retain an independent stabilized position. The OS still has one
// mouse owner, but rendering and hit testing no longer depend on that owner.
class HandAim {
    PointerFilter filter_;
    int surface_=-1;
public:
    template<size_t N> SurfaceHit update(SurfaceHit hit,float dt,float radiusPx,float smoothing,float desktopWidth,float screenWidth,
        const std::array<InputSurface,N>& surfaces) {
        if(hit.surface<0) { reset(); return hit; }
        if(surface_!=hit.surface) { filter_.reset(); surface_=hit.surface; }
        const auto& surface=surfaces[size_t(hit.surface)];
        float pxPerMeter=desktopWidth/std::max(.01f,screenWidth);
        Vec2 size{surface.width*pxPerMeter,surface.height*pxPerMeter};
        auto pixel=filter_.update({hit.uv.x*size.x,hit.uv.y*size.y},dt,radiusPx,smoothing);
        hit.uv={std::clamp(pixel.x/size.x,0.f,1.f),std::clamp(pixel.y/size.y,0.f,1.f)};
        return hit;
    }
    void reset() { filter_.reset(); surface_=-1; }
};
inline Transform pointerPose(const InputSurface& surface,Vec2 uv) {
    Transform local;
    local.m[0][3]=(uv.x-.5f)*surface.width;
    local.m[1][3]=(.5f-uv.y)*surface.height;
    local.m[2][3]=.002f;
    return multiply(surface.pose,local);
}
}
