#pragma once
#include "../src/HeadsetRefreshRate.h"
#include <limits>

inline void testHeadsetRefreshRate() {
    struct Provider {
        bool connected=true;
        float frequency=90.f;
        vr::ETrackedPropertyError error=vr::TrackedProp_Success;
        int queries=0;
        bool IsTrackedDeviceConnected(vr::TrackedDeviceIndex_t device) {
            require(device==vr::k_unTrackedDeviceIndex_Hmd,"refresh query uses the headset device");
            return connected;
        }
        float GetFloatTrackedDeviceProperty(vr::TrackedDeviceIndex_t device,vr::ETrackedDeviceProperty property,vr::ETrackedPropertyError* result) {
            require(device==vr::k_unTrackedDeviceIndex_Hmd && property==vr::Prop_DisplayFrequency_Float,
                "refresh query reads the headset display frequency property");
            ++queries; *result=error; return frequency;
        }
    } provider;
    Settings settings;
    require(desktop::detectedHeadsetRefreshRate(static_cast<Provider*>(nullptr))==0.f,"uninitialized runtime has no detected refresh rate");
    settings.headsetRefreshHz=desktop::detectedHeadsetRefreshRate(&provider);
    expectNear(settings.effectiveFps(),90.f,"automatic capture follows detected 90 Hz headset");
    provider.frequency=120.f;
    settings.headsetRefreshHz=desktop::detectedHeadsetRefreshRate(&provider);
    expectNear(settings.effectiveFps(),120.f,"automatic capture follows a changed headset frequency");
    provider.connected=false;
    const auto queries=provider.queries;
    settings.headsetRefreshHz=desktop::detectedHeadsetRefreshRate(&provider);
    require(provider.queries==queries,"disconnected headset does not query stale display property");
    expectNear(settings.effectiveFps(),60.f,"disconnected headset returns to 60 Hz fallback");
    provider.connected=true;
    provider.error=vr::TrackedProp_UnknownProperty;
    settings.headsetRefreshHz=desktop::detectedHeadsetRefreshRate(&provider);
    expectNear(settings.effectiveFps(),60.f,"property errors fall back even when the API returns a positive value");
    provider.error=vr::TrackedProp_Success;
    for(float invalid:{0.f,-1.f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),1001.f}) {
        provider.frequency=invalid;
        settings.headsetRefreshHz=desktop::detectedHeadsetRefreshRate(&provider);
        require(settings.headsetRefreshHz==0.f,"invalid runtime frequency is marked as unavailable");
        expectNear(settings.effectiveFps(),60.f,"invalid runtime frequency keeps safe fallback");
    }
    provider.frequency=119.88f;
    settings.headsetRefreshHz=desktop::detectedHeadsetRefreshRate(&provider);
    expectNear(settings.effectiveFps(),119.88f,"fractional runtime frequency remains precise");
    settings.fps=72;
    expectNear(settings.effectiveFps(),72.f,"explicit capture rate takes priority over runtime detection");
}
