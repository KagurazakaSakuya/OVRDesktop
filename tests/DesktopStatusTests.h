#pragma once
#include "../src/DesktopStatus.h"
#include <array>
#include <limits>

inline void testDesktopStatus() {
    using namespace desktop;
    struct Provider {
        bool connected=true,supported=true;
        float fraction=.72f;
        vr::ETrackedPropertyError supportError=vr::TrackedProp_Success,batteryError=vr::TrackedProp_Success;
        int supportQueries=0,batteryQueries=0;
        bool IsTrackedDeviceConnected(vr::TrackedDeviceIndex_t device) {
            require(device==vr::k_unTrackedDeviceIndex_Hmd,"battery query uses the headset device");
            return connected;
        }
        bool GetBoolTrackedDeviceProperty(vr::TrackedDeviceIndex_t device,vr::ETrackedDeviceProperty property,vr::ETrackedPropertyError* result) {
            require(device==vr::k_unTrackedDeviceIndex_Hmd && property==vr::Prop_DeviceProvidesBatteryStatus_Bool,
                "battery query checks headset battery support");
            ++supportQueries; *result=supportError; return supported;
        }
        float GetFloatTrackedDeviceProperty(vr::TrackedDeviceIndex_t device,vr::ETrackedDeviceProperty property,vr::ETrackedPropertyError* result) {
            require(device==vr::k_unTrackedDeviceIndex_Hmd && property==vr::Prop_DeviceBatteryPercentage_Float,
                "battery query reads headset battery fraction");
            ++batteryQueries; *result=batteryError; return fraction;
        }
    } provider;
    require(!detectedHeadsetBatteryPercent(static_cast<Provider*>(nullptr)),"uninitialized runtime has no headset battery");
    require(detectedHeadsetBatteryPercent(&provider)==72,"supported headset reports its battery percentage");
    provider.connected=false;
    const auto supportQueries=provider.supportQueries,batteryQueries=provider.batteryQueries;
    require(!detectedHeadsetBatteryPercent(&provider),"disconnected headset hides battery status");
    require(provider.supportQueries==supportQueries && provider.batteryQueries==batteryQueries,"disconnected headset never queries stale properties");
    provider.connected=true; provider.supported=false;
    require(!detectedHeadsetBatteryPercent(&provider),"unsupported wired headset has no invented battery indicator");
    require(provider.batteryQueries==batteryQueries,"unsupported headset does not query battery level");
    provider.supported=true; provider.supportError=vr::TrackedProp_UnknownProperty;
    require(!detectedHeadsetBatteryPercent(&provider),"battery support property error hides the indicator");
    provider.supportError=vr::TrackedProp_Success; provider.batteryError=vr::TrackedProp_UnknownProperty;
    require(!detectedHeadsetBatteryPercent(&provider),"battery percentage error hides the indicator");
    provider.batteryError=vr::TrackedProp_Success;
    for(float invalid:{-.01f,1.01f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
        provider.fraction=invalid;
        require(!detectedHeadsetBatteryPercent(&provider),"invalid battery fraction is unavailable");
    }
    for(const auto& valid:std::array<std::pair<float,int>,6>{{{0.f,0},{1.f,100},{.004f,0},{.006f,1},{.724f,72},{.726f,73}}}) {
        provider.fraction=valid.first;
        require(detectedHeadsetBatteryPercent(&provider)==valid.second,"battery percentage rounds supported fractions including 0 percent");
    }
    SYSTEMTIME local{}; local.wHour=9; local.wMinute=7;
    require(desktopClockText(local)==L"09:07","local clock has zero-padded hour and minute");
    local.wHour=23; local.wMinute=59;
    require(desktopClockText(local)==L"23:59","local clock handles the last minute of the day");
    local.wHour=0; local.wMinute=0;
    require(desktopClockText(local)==L"00:00","local clock wraps at midnight");
    local.wMinute=60;
    require(desktopClockText(local)==L"--:--","invalid clock sample cannot form misleading time");
    local.wHour=9; local.wMinute=7;
    DesktopStatusState state;
    const auto start=DesktopStatusState::Clock::time_point{};
    provider.fraction=.72f;
    auto initial=state.sample(&provider,local,start);
    require(initial.time==L"09:07" && initial.batteryPercent==72,"first status sample contains local time and live battery");
    const auto firstQueries=provider.batteryQueries;
    provider.fraction=.71f; local.wSecond=59;
    require(state.sample(&provider,local,start+std::chrono::milliseconds(4999))==initial,"seconds and unsampled battery changes do not repaint status");
    require(provider.batteryQueries==firstQueries,"battery queries are throttled for five seconds");
    auto changed=state.sample(&provider,local,start+std::chrono::seconds(5));
    require(changed.batteryPercent==71 && changed!=initial,"battery refresh occurs at its polling deadline");
    require(provider.batteryQueries==firstQueries+1,"battery polling deadline performs one query");
    local.wMinute=8;
    auto nextMinute=state.sample(&provider,local,start+std::chrono::seconds(6));
    require(nextMinute.time==L"09:08" && nextMinute.batteryPercent==71,"clock advances without querying battery each frame");
    require(provider.batteryQueries==firstQueries+1,"clock minute change does not trigger early battery polling");
    provider.connected=false;
    require(!state.sample(&provider,local,start+std::chrono::seconds(10)).batteryPercent,"tracking disconnection clears battery at the next poll");
    provider.connected=true; provider.fraction=0.f; state.reset();
    require(state.sample(&provider,local,start+std::chrono::seconds(11)).batteryPercent==0,"state reset performs a fresh query and preserves zero percent");
    state.reset();
    require(!state.sample(static_cast<Provider*>(nullptr),local,start).batteryPercent,"no runtime still provides the clock without battery");

    for(float width:{.6f,1.6f,3.2f}) {
        const float screenHeight=width*9.f/16.f,statusHeight=DesktopStatusLayout::height(width);
        const auto identityPose=DesktopStatusLayout::pose(Transform{},width,screenHeight);
        expectNear(identityPose.m[1][3]-statusHeight*.5f,screenHeight*.5f+DesktopStatusLayout::Gap,
            "status lower edge remains above the captured desktop with a fixed gap");
        for(auto rotationAngles:std::array<Vec3,3>{{{0,0,0},{17,-42,98},{-32,160,-170}}}) {
            auto screen=rotation(rotationAngles.x,rotationAngles.y,rotationAngles.z);
            screen.m[0][3]=1.4f; screen.m[1][3]=.2f; screen.m[2][3]=-2.1f;
            const auto status=DesktopStatusLayout::pose(screen,width,screenHeight);
            const auto relative=multiply(inverse(screen),status);
            for(int r=0;r<3;++r) for(int c=0;c<3;++c)
                expectNear(status.m[r][c],screen.m[r][c],"status preserves all desktop orientation axes");
            expectNear(relative.m[0][3],0,"clock status follows the horizontal center after desktop rotation");
            expectNear(relative.m[1][3],identityPose.m[1][3],"status follows desktop top edge after resizing and roll");
            expectNear(relative.m[2][3],0,"status is outside rather than in front of captured desktop pixels");
        }
        auto head=rotation(-15,23,36); head.m[0][3]=.7f; head.m[1][3]=1.4f; head.m[2][3]=-.2f;
        auto screenRelative=rotation(4,-8,-24); screenRelative.m[1][3]=-.2f; screenRelative.m[2][3]=-1.4f;
        auto directRelative=DesktopStatusLayout::pose(screenRelative,width,screenHeight);
        auto worldStatus=DesktopStatusLayout::pose(multiply(head,screenRelative),width,screenHeight);
        auto composed=multiply(head,directRelative);
        for(int r=0;r<3;++r) for(int c=0;c<4;++c)
            expectNear(worldStatus.m[r][c],composed.m[r][c],"direct HUD status anchor matches the desktop's full tracked transform");
    }
}
