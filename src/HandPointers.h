#pragma once
#include "PanelTexture.h"
#include "PanelPlacement.h"
#include "OverlayState.h"

inline std::vector<unsigned char> handPointerPixels(int hand,bool pressed) {
    constexpr int side=40;
    std::vector<unsigned char> pixels(side*side*4,0);
    for(int y=0;y<side;++y) for(int x=0;x<side;++x) {
        float r=std::hypot(float(x)-19.5f,float(y)-19.5f);
        auto* p=pixels.data()+(y*side+x)*4;
        if(r<=3 || (r>=10 && r<=16)) {
            p[3]=255;
            if(r<=3) { p[0]=p[1]=p[2]=255; }
            else if(r>=11.5f && r<=14.5f) {
                p[0]=pressed?255:(hand?191:82); p[1]=pressed?204:(hand?148:255); p[2]=pressed?102:235;
            } else { p[0]=5; p[1]=10; p[2]=16; }
        }
    }
    return pixels;
}
class HandPointer {
    vr::VROverlayHandle_t handle_=0;
    PanelTexture texture_;
    OverlayPlacementCache placement_;
    std::array<std::vector<unsigned char>,2> pixels_;
    bool visible_=false,pressed_=false;
public:
    HandPointer(ID3D11Device* device,int hand):texture_(device,40,40),pixels_{handPointerPixels(hand,false),handPointerPixels(hand,true)} {
        auto key=std::string("local.ovrdesktop.pointer.")+std::to_string(hand);
        checkOverlay(vr::VROverlay()->CreateOverlay(key.c_str(),"OVR Desktop pointer",&handle_),"Create hand pointer");
        vr::VROverlay()->SetOverlayInputMethod(handle_,vr::VROverlayInputMethod_None);
        vr::VROverlay()->SetOverlaySortOrder(handle_,10);
        texture_.upload(pixels_[0]); texture_.submit(handle_);
    }
    ~HandPointer() { hide(); if(handle_) { vr::VROverlay()->ClearOverlayTexture(handle_); vr::VROverlay()->DestroyOverlay(handle_); } }
    vr::VROverlayHandle_t handle() const { return handle_; }
    void hide() { if(visible_) vr::VROverlay()->HideOverlay(handle_); visible_=false; }
    template<size_t N> void update(const desktop::SurfaceHit& hit,const std::array<desktop::InputSurface,N>& surfaces,bool pressed,
        const std::optional<desktop::Transform>& hudHead={},const std::optional<desktop::Transform>& directSurfaceRelative={}) {
        if(hit.surface<0 || !surfaces[size_t(hit.surface)].visible) { hide(); return; }
        if(pressed_!=pressed) { pressed_=pressed; texture_.upload(pixels_[pressed?1:0]); texture_.submit(handle_); }
        const auto& surface=surfaces[size_t(hit.surface)];
        std::optional<desktop::Transform> directPointerRelative;
        if(hudHead && directSurfaceRelative) {
            auto relativeSurface=surface; relativeSurface.pose=*directSurfaceRelative;
            directPointerRelative=desktop::pointerPose(relativeSurface,hit.uv);
        }
        placement_.position(handle_,desktop::pointerPose(surface,hit.uv),directSurfaceRelative?hudHead:std::nullopt,"Position hand pointer",directPointerRelative);
        placement_.width(handle_,std::clamp(surface.width*.019f,.012f,.04f),"Size hand pointer");
        if(!visible_) { checkOverlay(vr::VROverlay()->ShowOverlay(handle_),"Show hand pointer"); visible_=true; }
    }
};
