#pragma once
#include "Common.h"
#include "InputRouting.h"
#include <array>

class ControllerInput {
    vr::VRActionSetHandle_t global_{},desktop_{};
    vr::VRActionHandle_t grip_{},pose_{},left_{},right_{},scroll_{},recenter_{},touchMode_{},keyboard_{};
    std::array<vr::VRInputValueHandle_t,2> hands_{};
    vr::VRActionHandle_t action(const char* path) {
        vr::VRActionHandle_t handle{};
        checkInput(vr::VRInput()->GetActionHandle(path,&handle),path); return handle;
    }
public:
    explicit ControllerInput(const std::filesystem::path& manifest) {
        checkInput(vr::VRInput()->SetActionManifestPath(manifest.u8string().c_str()),"Load SteamVR action manifest");
        checkInput(vr::VRInput()->GetActionSetHandle("/actions/global",&global_),"Global action set");
        checkInput(vr::VRInput()->GetActionSetHandle("/actions/desktop",&desktop_),"Desktop action set");
        grip_=action("/actions/global/in/grip"); pose_=action("/actions/desktop/in/pose");
        left_=action("/actions/desktop/in/left_click"); right_=action("/actions/desktop/in/right_click");
        scroll_=action("/actions/desktop/in/scroll");
        recenter_=action("/actions/desktop/in/recenter");
        touchMode_=action("/actions/desktop/in/touch_mode"); keyboard_=action("/actions/desktop/in/keyboard");
        checkInput(vr::VRInput()->GetInputSourceHandle("/user/hand/left",&hands_[0]),"Left input source");
        checkInput(vr::VRInput()->GetInputSourceHandle("/user/hand/right",&hands_[1]),"Right input source");
    }
    bool update(const std::array<bool,2>& capture={false,false}) {
        auto sets=desktopActionSets(global_,desktop_,hands_,capture);
        // Priority zero observes controls without overriding scene applications.
        // The optional SteamVR override only applies to a hand currently over our UI.
        return vr::VRInput()->UpdateActionState(sets.data(),sizeof(sets[0]),uint32_t(sets.size()))==vr::VRInputError_None;
    }
    vr::InputDigitalActionData_t digital(vr::VRActionHandle_t handle,int hand) {
        vr::InputDigitalActionData_t data{};
        if(vr::VRInput()->GetDigitalActionData(handle,&data,sizeof(data),hands_[size_t(hand)])!=vr::VRInputError_None) return {};
        return data;
    }
    std::optional<bool> state(vr::VRActionHandle_t handle,int hand) {
        auto d=digital(handle,hand);
        if(!d.bActive) return std::nullopt; // Unknown/inactive is not a physical release.
        return d.bState;
    }
    std::optional<bool> left(int hand) { return state(left_,hand); }
    std::optional<bool> right(int hand) { return state(right_,hand); }
    std::optional<bool> grip(int hand) { return state(grip_,hand); }
    std::optional<bool> touchMode(int hand) { return state(touchMode_,hand); }
    std::optional<bool> keyboard(int hand) { return state(keyboard_,hand); }
    std::optional<bool> recenter(int hand) { return state(recenter_,hand); }
    std::optional<desktop::Vec2> stick(int hand) {
        vr::InputAnalogActionData_t data{};
        if(vr::VRInput()->GetAnalogActionData(scroll_,&data,sizeof(data),hands_[size_t(hand)])!=vr::VRInputError_None || !data.bActive) return {};
        if(!std::isfinite(data.x) || !std::isfinite(data.y)) return {};
        return desktop::Vec2{data.x,data.y};
    }
    std::optional<desktop::Transform> pose(int hand) {
        vr::InputPoseActionData_t data{};
        if(vr::VRInput()->GetPoseActionDataRelativeToNow(pose_,vr::TrackingUniverseStanding,0,&data,sizeof(data),hands_[size_t(hand)])!=vr::VRInputError_None
            || !data.bActive || !data.pose.bPoseIsValid || !data.pose.bDeviceIsConnected) return {};
        return fromVR(data.pose.mDeviceToAbsoluteTracking);
    }
};
