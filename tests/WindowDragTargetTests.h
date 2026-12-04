#pragma once
#include "../src/WindowDragTarget.h"

inline void testWindowDragTargets() {
    using namespace desktop;
    for(auto hit:{HTCAPTION,HTLEFT,HTRIGHT,HTTOP,HTTOPLEFT,HTTOPRIGHT,HTBOTTOM,HTBOTTOMLEFT,HTBOTTOMRIGHT})
        require(windowDragHit(hit),"window title and resize edges use touch drag");
    for(auto hit:{HTCLIENT,HTCLOSE,HTMINBUTTON,HTMAXBUTTON,HTSYSMENU,HTHSCROLL,HTVSCROLL,HTMENU,HTNOWHERE,HTTRANSPARENT,HTERROR})
        require(!windowDragHit(hit),"window controls and content retain ordinary touch gestures");
    int queries=0; POINT queried{};
    std::optional<LRESULT> hit=HTCAPTION;
    auto query=[&](POINT point) { ++queries; queried=point; return hit; };
    require(windowDragTarget({-1280.4f,210.6f},query),"title hit supports negative monitor coordinates");
    require(queries==1 && queried.x==-1280 && queried.y==211,"hit test uses rounded signed screen coordinates");
    hit=HTCLIENT;
    require(!windowDragTarget({100,200},query),"content hit falls back to swipe and hold");
    hit.reset();
    require(!windowDragTarget({100,200},query),"failed or timed-out query falls back to swipe and hold");
    const auto before=queries;
    for(auto point:{Vec2{NAN,1},Vec2{1,INFINITY},Vec2{40000,1},Vec2{1,-40000}})
        require(!windowDragTarget(point,query),"invalid hit coordinates cannot target another window");
    require(queries==before,"invalid points never query foreign windows");
}
