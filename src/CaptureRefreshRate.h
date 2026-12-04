#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>

namespace desktop {
inline bool validHeadsetRefreshRate(float hz) {
    return std::isfinite(hz) && hz>=10.f && hz<=1000.f;
}

inline float effectiveCaptureFps(int configuredFps,float headsetRefreshHz) {
    if(configuredFps>0) return float(std::clamp(configuredFps,10,144));
    return validHeadsetRefreshRate(headsetRefreshHz)?headsetRefreshHz:60.f;
}

inline std::chrono::microseconds captureFrameInterval(int configuredFps,float headsetRefreshHz) {
    // Keep fractional display frequencies instead of rounding them to an integer
    // before deriving the capture cadence. All accepted rates have a positive bound.
    const auto interval=std::llround(1000000.0/double(effectiveCaptureFps(configuredFps,headsetRefreshHz)));
    return std::chrono::microseconds(interval);
}
}
