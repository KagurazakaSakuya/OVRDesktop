#pragma once
#include "Common.h"
#include <vector>

// The GDI backing store and RGBA conversion survive hover changes. Only changed
// rectangles need conversion and upload; untouched text remains bit-identical.
class PanelPixels {
    int width_,height_;
    mutable std::vector<unsigned char> rgba_;
    std::vector<RECT> regions_;
    mutable bool pending_=false;
public:
    PanelPixels(int width,int height):width_(width),height_(height),rgba_(size_t(width)*height*4) { regions_.reserve(3); }
    void begin(const void* bits) { rgba(bits); regions_.clear(); pending_=false; }
    void changed(RECT rect) {
        rect.left=std::clamp<LONG>(rect.left,0,width_); rect.right=std::clamp<LONG>(rect.right,0,width_);
        rect.top=std::clamp<LONG>(rect.top,0,height_); rect.bottom=std::clamp<LONG>(rect.bottom,0,height_);
        if(rect.left<rect.right && rect.top<rect.bottom) { regions_.push_back(rect); pending_=true; }
    }
    void full() { regions_.clear(); changed({0,0,width_,height_}); }
    const std::vector<RECT>& regions() const { return regions_; }
    const std::vector<unsigned char>& rgba(const void* bits) const {
        if(pending_) {
            auto* src=static_cast<const unsigned char*>(bits);
            for(const auto& rect:regions_) for(LONG y=rect.top;y<rect.bottom;++y) {
                size_t index=(size_t(y)*width_+rect.left)*4,end=(size_t(y)*width_+rect.right)*4;
                for(;index<end;index+=4) {
                    rgba_[index]=src[index+2]; rgba_[index+1]=src[index+1]; rgba_[index+2]=src[index]; rgba_[index+3]=255;
                }
            }
            pending_=false;
        }
        return rgba_;
    }
};

inline void fillPanelRect(HDC dc,const RECT& rect,COLORREF color) {
    SetDCBrushColor(dc,color); FillRect(dc,&rect,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
