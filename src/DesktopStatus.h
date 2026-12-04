#pragma once
#include "Common.h"
#include <chrono>

namespace desktop {
struct DesktopStatusSnapshot {
    std::wstring time;
    std::optional<int> batteryPercent;
    bool operator==(const DesktopStatusSnapshot& other) const {
        return time==other.time && batteryPercent==other.batteryPercent;
    }
    bool operator!=(const DesktopStatusSnapshot& other) const { return !(*this==other); }
};

inline std::wstring desktopClockText(const SYSTEMTIME& localTime) {
    if(localTime.wHour>23 || localTime.wMinute>59) return L"--:--";
    wchar_t text[]{wchar_t(L'0'+localTime.wHour/10),wchar_t(L'0'+localTime.wHour%10),L':',
        wchar_t(L'0'+localTime.wMinute/10),wchar_t(L'0'+localTime.wMinute%10),L'\0'};
    return text;
}

// Check both support and the property error: a failed query returning 0 must
// never invent a drained battery. A successful, supported 0% is legitimate.
template<class System> std::optional<int> detectedHeadsetBatteryPercent(System* system) {
    if(!system || !system->IsTrackedDeviceConnected(vr::k_unTrackedDeviceIndex_Hmd)) return {};
    vr::ETrackedPropertyError error=vr::TrackedProp_Success;
    const bool supported=system->GetBoolTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd,
        vr::Prop_DeviceProvidesBatteryStatus_Bool,&error);
    if(error!=vr::TrackedProp_Success || !supported) return {};
    const float fraction=system->GetFloatTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd,
        vr::Prop_DeviceBatteryPercentage_Float,&error);
    if(error!=vr::TrackedProp_Success || !std::isfinite(fraction) || fraction<0.f || fraction>1.f) return {};
    return int(std::lround(fraction*100.f));
}

class DesktopStatusState {
public:
    using Clock=std::chrono::steady_clock;
    static constexpr auto BatteryPollInterval=std::chrono::seconds(5);
private:
    DesktopStatusSnapshot snapshot_;
    int clockHour_=-1,clockMinute_=-1;
    Clock::time_point nextBatteryPoll_{};
    bool batterySampled_=false;
public:
    template<class System> const DesktopStatusSnapshot& sample(System* system,const SYSTEMTIME& localTime,
        Clock::time_point now=Clock::now()) {
        if(clockHour_!=localTime.wHour || clockMinute_!=localTime.wMinute) {
            snapshot_.time=desktopClockText(localTime);
            clockHour_=localTime.wHour; clockMinute_=localTime.wMinute;
        }
        if(!batterySampled_ || now>=nextBatteryPoll_) {
            snapshot_.batteryPercent=detectedHeadsetBatteryPercent(system);
            batterySampled_=true;
            nextBatteryPoll_=now+BatteryPollInterval;
        }
        return snapshot_;
    }
    void reset() {
        snapshot_={}; clockHour_=clockMinute_=-1;
        batterySampled_=false; nextBatteryPoll_={};
    }
};

struct DesktopStatusLayout {
    static constexpr int Width=1344,Height=72;
    static constexpr float Gap=.015f;
    static float height(float screenWidth) { return screenWidth*Height/Width; }
    static Transform pose(const Transform& screen,float screenWidth,float screenHeight) {
        Transform offset;
        // Both surfaces lie in the desktop's plane and remain separate even
        // after rolling, grabbing, resizing or switching to a head-locked HUD.
        offset.m[1][3]=(screenHeight+height(screenWidth))*.5f+Gap;
        return multiply(screen,offset);
    }
};
}
