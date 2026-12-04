#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wrl/client.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <openvr.h>
#include <filesystem>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include "Geometry.h"

template<class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
inline void check(HRESULT hr, const char* what) {
    if (FAILED(hr)) { std::ostringstream s; s << what << " (HRESULT 0x" << std::hex << unsigned(hr) << ')'; throw std::runtime_error(s.str()); }
}
inline void checkOverlay(vr::EVROverlayError error, const char* what) {
    if (error!=vr::VROverlayError_None) throw std::runtime_error(std::string(what)+": "+vr::VROverlay()->GetOverlayErrorNameFromEnum(error));
}
inline void checkInput(vr::EVRInputError error, const char* what) {
    if (error!=vr::VRInputError_None) throw std::runtime_error(std::string(what)+": SteamVR Input error "+std::to_string(int(error)));
}
inline std::filesystem::path executableDirectory() {
    wchar_t buffer[32768]{};
    DWORD n=GetModuleFileNameW(nullptr,buffer,DWORD(std::size(buffer)));
    if (!n || n>=std::size(buffer)) throw std::runtime_error("Cannot resolve executable directory");
    return std::filesystem::path(buffer).parent_path();
}
inline desktop::Transform fromVR(const vr::HmdMatrix34_t& matrix) {
    desktop::Transform out; std::memcpy(out.m,matrix.m,sizeof(out.m)); return out;
}
inline vr::HmdMatrix34_t toVR(const desktop::Transform& matrix) {
    vr::HmdMatrix34_t out; std::memcpy(out.m,matrix.m,sizeof(out.m)); return out;
}
// HUD rendering uses SteamVR's tracked-device transform. Interaction still uses
// the equivalent world-space pose from the same sampled head pose this frame.
inline void positionOverlay(vr::VROverlayHandle_t handle,const desktop::Transform& world,
    const std::optional<desktop::Transform>& head,const char* operation) {
    if(head) {
        auto relative=toVR(desktop::multiply(desktop::inverse(*head),world));
        checkOverlay(vr::VROverlay()->SetOverlayTransformTrackedDeviceRelative(handle,vr::k_unTrackedDeviceIndex_Hmd,&relative),operation);
    } else {
        auto absolute=toVR(world);
        checkOverlay(vr::VROverlay()->SetOverlayTransformAbsolute(handle,vr::TrackingUniverseStanding,&absolute),operation);
    }
}
