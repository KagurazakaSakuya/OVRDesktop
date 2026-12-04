#pragma once
#include "Common.h"

namespace desktop {
inline float acceleratedScrollAxis(float normalized) {
    if(!std::isfinite(normalized)) return 0;
    const float axis=std::clamp(normalized,-1.f,1.f);
    // Keep fine control near the deadzone; a full push is three times faster.
    return axis*(1+2*axis*axis);
}

class StickScroll {
    double remainder_=0;
public:
    void reset() { remainder_=0; }
    int update(float normalized,float notchesPerSecond,float dt) {
        const double axis=acceleratedScrollAxis(normalized);
        if(axis==0 || !std::isfinite(notchesPerSecond) || notchesPerSecond<=0 || !std::isfinite(dt) || dt<=0) {
            reset(); return 0;
        }
        // Discard the old fraction so reversing immediately follows the new direction.
        if((axis>0 && remainder_<0) || (axis<0 && remainder_>0)) reset();
        remainder_+=axis*std::min(double(notchesPerSecond),30.)*WHEEL_DELTA*std::min(double(dt),.05);
        const int delta=int(remainder_);
        remainder_-=delta;
        return delta;
    }
};
}
