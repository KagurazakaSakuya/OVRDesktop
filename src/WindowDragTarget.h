#pragma once
#include "Common.h"
#include <limits>

namespace desktop {
inline bool windowDragHit(LRESULT hit) {
    switch(hit) {
    case HTCAPTION: case HTLEFT: case HTRIGHT: case HTTOP: case HTTOPLEFT:
    case HTTOPRIGHT: case HTBOTTOM: case HTBOTTOMLEFT: case HTBOTTOMRIGHT:
        return true;
    default: return false;
    }
}

// Query only on a fresh touch press. Failed/unsupported hit tests fall back to
// the normal tap/swipe/hold gesture, without changing the target application.
template<class Query>
bool windowDragTarget(Vec2 point,Query query) {
    if(!std::isfinite(point.x) || !std::isfinite(point.y) ||
       point.x<std::numeric_limits<short>::min() || point.x>std::numeric_limits<short>::max() ||
       point.y<std::numeric_limits<short>::min() || point.y>std::numeric_limits<short>::max()) return false;
    POINT pixel{LONG(std::lround(point.x)),LONG(std::lround(point.y))};
    const auto hit=query(pixel);
    return hit && windowDragHit(*hit);
}

inline bool isWindowDragPoint(Vec2 point) {
    return windowDragTarget(point,[](POINT pixel)->std::optional<LRESULT> {
        const auto hit=WindowFromPoint(pixel);
        if(!hit) return {};
        const auto window=GetAncestor(hit,GA_ROOT);
        if(!window || !IsWindowEnabled(window)) return {};
        DWORD_PTR result=0;
        if(!SendMessageTimeoutW(window,WM_NCHITTEST,0,MAKELPARAM(short(pixel.x),short(pixel.y)),
            SMTO_ABORTIFHUNG|SMTO_BLOCK|SMTO_ERRORONEXIT,2,&result)) return {};
        return LRESULT(result);
    });
}
}
