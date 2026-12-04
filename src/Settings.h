#pragma once
#include "Common.h"
#include "Localization.h"
#include "CaptureRefreshRate.h"

struct Settings {
    int monitor=0, fps=0, resolutionHeight=0;
    // The persisted choice is 0 for automatic. Runtime detection is never saved.
    float headsetRefreshHz=0;
    int languageChoice=0;
    float scale=1.f, width=1.6f, distance=1.2f, pitch=0, yaw=0, roll=0, scrollSpeed=5.f;
    bool headLocked=false, showOnStart=false, cursor=true, flipPointerY=false;
    bool touchMode=true,stabilization=true,naturalScroll=true,notifications=true;
    float deadzonePx=6,smoothingMs=18,swipeThresholdPx=12,swipePixelsPerNotch=60,tapMaxMs=500;
    float holdToDragMs=350;
    float grabStickDeadzone=.2f,grabResizeSpeed=.8f,grabDistanceSpeed=1.2f;
    UINT hotkeyModifiers=MOD_CONTROL|MOD_ALT, toggleKey='D';
    float effectiveFps() const {return desktop::effectiveCaptureFps(fps,headsetRefreshHz);}
    bool saveInteraction(const std::filesystem::path& path) const {
        // Only UI-editable input preferences; preserve capture settings and other keys.
        bool ok=WritePrivateProfileStringW(L"input",L"touch_mode",touchMode?L"1":L"0",path.c_str())!=FALSE;
        ok=(WritePrivateProfileStringW(L"input",L"stabilization",stabilization?L"1":L"0",path.c_str())!=FALSE) && ok;
        ok=(WritePrivateProfileStringW(L"input",L"deadzone_px",std::to_wstring(deadzonePx).c_str(),path.c_str())!=FALSE) && ok;
        ok=(WritePrivateProfileStringW(L"input",L"smoothing_ms",std::to_wstring(smoothingMs).c_str(),path.c_str())!=FALSE) && ok;
        if(ok) WritePrivateProfileStringW(nullptr,nullptr,nullptr,path.c_str());
        return ok;
    }
    bool savePanel(const std::filesystem::path& path) const {
        bool ok=saveInteraction(path);
        ok=(WritePrivateProfileStringW(L"notifications",L"enabled",notifications?L"1":L"0",path.c_str())!=FALSE) && ok;
        ok=(WritePrivateProfileStringW(L"capture",L"fps",std::to_wstring(fps).c_str(),path.c_str())!=FALSE) && ok;
        ok=(WritePrivateProfileStringW(L"capture",L"resolution_height",std::to_wstring(resolutionHeight).c_str(),path.c_str())!=FALSE) && ok;
        ok=(WritePrivateProfileStringW(L"capture",L"scale",std::to_wstring(scale).c_str(),path.c_str())!=FALSE) && ok;
        ok=(WritePrivateProfileStringW(L"interface",L"language",desktop::i18n::languageCode(languageChoice),path.c_str())!=FALSE) && ok;
        // Flushing the profile cache returns zero by contract; only the field
        // writes above determine success. A following process reads this file.
        if(ok) WritePrivateProfileStringW(nullptr,nullptr,nullptr,path.c_str());
        return ok;
    }
    desktop::Vec2 renderSize(int desktopWidth,int desktopHeight) const {
        const float base=resolutionHeight>0?float(resolutionHeight)/std::max(1,desktopHeight):1.f;
        const float ratio=std::min(base*scale,8192.f/std::max(1,std::max(desktopWidth,desktopHeight)));
        return {float(std::max(1,int(std::lround(desktopWidth*ratio)))),float(std::max(1,int(std::lround(desktopHeight*ratio))))};
    }
    static Settings load(const std::filesystem::path& path) {
        Settings s;
        wchar_t language[128]{};
        GetPrivateProfileStringW(L"interface",L"language",L"auto",language,DWORD(std::size(language)),path.c_str());
        s.languageChoice=desktop::i18n::languageChoiceFromCode(language);
        auto number=[&](const wchar_t* section,const wchar_t* key,float fallback,float lo,float hi) {
            wchar_t text[128]{};
            GetPrivateProfileStringW(section,key,L"",text,DWORD(std::size(text)),path.c_str());
            wchar_t* end=nullptr;
            float value=wcstof(text,&end);
            if (end==text || *end!=L'\0' || !std::isfinite(value)) return fallback;
            return std::clamp(value,lo,hi);
        };
        s.monitor=int(number(L"capture",L"monitor",0,0,32));
        const float configuredFps=number(L"capture",L"fps",0,0,144);
        s.fps=configuredFps>0?int(std::clamp(configuredFps,10.f,144.f)):0;
        s.scale=number(L"capture",L"scale",1,.25f,2);
        s.resolutionHeight=int(number(L"capture",L"resolution_height",0,0,4320));
        s.cursor=number(L"capture",L"cursor",1,0,1)!=0;
        s.width=number(L"screen",L"width_m",1.6f,.3f,6);
        s.distance=number(L"screen",L"distance_m",1.2f,.25f,10);
        s.pitch=number(L"screen",L"pitch_deg",0,-180,180);
        s.yaw=number(L"screen",L"yaw_deg",0,-180,180);
        s.roll=number(L"screen",L"roll_deg",0,-180,180);
        s.headLocked=number(L"screen",L"head_locked",0,0,1)!=0;
        s.showOnStart=number(L"screen",L"show_on_start",0,0,1)!=0;
        s.scrollSpeed=number(L"input",L"scroll_notches_per_second",5,.1f,30);
        s.flipPointerY=number(L"input",L"flip_pointer_y",0,0,1)!=0;
        s.touchMode=number(L"input",L"touch_mode",1,0,1)!=0;
        s.notifications=number(L"notifications",L"enabled",1,0,1)!=0;
        s.stabilization=number(L"input",L"stabilization",1,0,1)!=0;
        s.deadzonePx=number(L"input",L"deadzone_px",6,0,40);
        s.smoothingMs=number(L"input",L"smoothing_ms",18,0,100);
        s.swipeThresholdPx=number(L"input",L"swipe_threshold_px",12,2,100);
        s.swipePixelsPerNotch=number(L"input",L"swipe_pixels_per_notch",60,5,500);
        s.naturalScroll=number(L"input",L"natural_scroll",1,0,1)!=0;
        s.tapMaxMs=number(L"input",L"tap_max_ms",500,100,1500);
        s.holdToDragMs=number(L"input",L"hold_to_drag_ms",350,150,1500);
        s.grabStickDeadzone=number(L"input",L"grab_stick_deadzone",.2f,0,.8f);
        s.grabResizeSpeed=number(L"input",L"grab_resize_m_per_second",.8f,.05f,4);
        s.grabDistanceSpeed=number(L"input",L"grab_distance_m_per_second",1.2f,.05f,5);
        s.hotkeyModifiers=UINT(number(L"hotkeys",L"modifiers",MOD_CONTROL|MOD_ALT,0,15));
        s.toggleKey=UINT(number(L"hotkeys",L"toggle_vk",'D',1,254));
        return s;
    }
};
