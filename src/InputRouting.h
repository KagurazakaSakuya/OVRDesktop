#pragma once
#include "Common.h"
#include <array>

inline std::array<vr::VRActiveActionSet_t,4> desktopActionSets(vr::VRActionSetHandle_t global,
    vr::VRActionSetHandle_t desktop,const std::array<vr::VRInputValueHandle_t,2>& hands,
    const std::array<bool,2>& capture) {
    std::array<vr::VRActiveActionSet_t,4> sets{};
    for(size_t hand=0;hand<2;++hand) {
        auto& grip=sets[hand*2]; auto& actions=sets[hand*2+1];
        grip.ulActionSet=global; actions.ulActionSet=desktop;
        grip.ulRestrictedToDevice=actions.ulRestrictedToDevice=hands[hand];
        grip.nPriority=actions.nPriority=capture[hand]?vr::k_nActionSetOverlayGlobalPriorityMin:0;
    }
    return sets;
}

namespace desktop {
struct InputSurface { Transform pose; float width,height; bool visible=true; };
struct SurfaceHit { int surface=-1; Vec2 uv; float distance=0; };
template<size_t N> inline SurfaceHit nearestSurface(const std::optional<Transform>& hand,const std::array<InputSurface,N>& surfaces) {
    SurfaceHit closest;
    if(!hand) return closest;
    for(size_t i=0;i<surfaces.size();++i) {
        const auto& s=surfaces[i];
        if(!s.visible) continue;
        auto uv=intersect(s.pose,*hand,s.width,s.height);
        if(!uv) continue;
        auto local=multiply(inverse(s.pose),*hand);
        float distance=local.m[2][3]/local.m[2][2];
        if(closest.surface<0 || distance<closest.distance) closest={int(i),*uv,distance};
    }
    return closest;
}
// Passive pose sampling remains enabled even when no surface is hit. In particular,
// holding a trigger outside the UI must never keep the game's input suppressed.
template<size_t N> inline bool capturesController(bool available,const std::optional<Transform>& hand,
    const std::array<InputSurface,N>& surfaces) {
    return available && nearestSurface(hand,surfaces).surface>=0;
}
}
