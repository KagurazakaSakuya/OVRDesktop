#pragma once
#include "Common.h"

// The pointer uses the same filtered panel pixels as the button hit test. It is
// visible over the whole panel, including captions and gaps between buttons.
struct PanelPointer {
    int x=-1,y=-1;
    bool down=false;
    bool visible() const { return x>=0 && y>=0; }
    bool operator==(const PanelPointer& other) const { return x==other.x && y==other.y && down==other.down; }
    bool operator!=(const PanelPointer& other) const { return !(*this==other); }
    static PanelPointer at(std::optional<desktop::Vec2> pixel,int width,int height,bool pressed=false) {
        if(!pixel || width<=0 || height<=0 || !std::isfinite(pixel->x) || !std::isfinite(pixel->y) ||
            pixel->x<0 || pixel->y<0 || pixel->x>width || pixel->y>height) return {};
        return {std::clamp(int(std::lround(pixel->x)),0,width-1),std::clamp(int(std::lround(pixel->y)),0,height-1),pressed};
    }
};

inline void drawPanelPointer(HDC dc,const PanelPointer& pointer) {
    if(!pointer.visible()) return;
    int saved=SaveDC(dc);
    SelectObject(dc,GetStockObject(NULL_BRUSH));
    HPEN outline=CreatePen(PS_SOLID,5,RGB(5,10,16));
    HPEN ring=CreatePen(PS_SOLID,2,pointer.down?RGB(255,204,102):RGB(82,255,235));
    HBRUSH center=CreateSolidBrush(pointer.down?RGB(255,204,102):RGB(255,255,255));
    auto circle=[&]() { Ellipse(dc,pointer.x-7,pointer.y-7,pointer.x+8,pointer.y+8); };
    SelectObject(dc,outline); circle();
    SelectObject(dc,ring); circle();
    SelectObject(dc,GetStockObject(NULL_PEN)); SelectObject(dc,center);
    int radius=pointer.down?3:2;
    Ellipse(dc,pointer.x-radius,pointer.y-radius,pointer.x+radius+1,pointer.y+radius+1);
    RestoreDC(dc,saved);
    DeleteObject(outline); DeleteObject(ring); DeleteObject(center);
}
