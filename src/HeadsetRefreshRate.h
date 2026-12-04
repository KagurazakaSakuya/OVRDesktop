#pragma once
#include "Common.h"
#include "CaptureRefreshRate.h"

namespace desktop {
// The API provider is injectable so unavailable devices and property errors
// can be tested without starting SteamVR or connecting a physical headset.
template<class System> float detectedHeadsetRefreshRate(System* system) {
    if(!system || !system->IsTrackedDeviceConnected(vr::k_unTrackedDeviceIndex_Hmd)) return 0.f;
    vr::ETrackedPropertyError error=vr::TrackedProp_Success;
    const float frequency=system->GetFloatTrackedDeviceProperty(
        vr::k_unTrackedDeviceIndex_Hmd,vr::Prop_DisplayFrequency_Float,&error);
    return error==vr::TrackedProp_Success && validHeadsetRefreshRate(frequency)?frequency:0.f;
}
}
