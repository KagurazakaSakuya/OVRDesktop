#pragma once
#include "KeyboardInput.h"
#include "PanelPlacement.h"

namespace desktop {
inline float keyboardHeight(float width,const KeyboardLayout& layout) { return width*KeyboardLayout::Height/layout.width(); }
inline bool setKeyboardExpanded(PanelPlacement& placement,KeyboardLayout& layout,bool expanded) {
    if(placement.locked || expanded==layout.expanded() || !std::isfinite(placement.width) || placement.width<=0) return false;
    const float originalWidth=placement.width;
    const int oldPixels=layout.width();
    layout.setExpanded(expanded);
    placement.width=originalWidth*layout.width()/oldPixels;
    // Keep the main keyboard's left edge and key sizes fixed. This also works
    // for a keyboard with arbitrary controller pitch, yaw and roll.
    const float move=(placement.width-originalWidth)*.5f;
    for(int row=0;row<3;++row) placement.pose.m[row][3]+=placement.pose.m[row][0]*move;
    return true;
}
inline bool resizeKeyboard(PanelPlacement& placement,bool larger) {
    if(placement.locked || !std::isfinite(placement.width) || placement.width<=0) return false;
    const float width=std::clamp(placement.width*(larger?1.1f:1.f/1.1f),std::min(.3f,placement.width),std::max(6.f,placement.width));
    if(width==placement.width) return false;
    placement.width=width; return true;
}
}
