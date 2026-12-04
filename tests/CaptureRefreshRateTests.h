#pragma once
#include "../src/CaptureRefreshRate.h"
#include <limits>

inline void testCaptureRefreshRate() {
    using namespace desktop;
    Settings settings;
    require(settings.fps==0,"new installations select automatic headset capture rate");
    expectNear(settings.effectiveFps(),60,"automatic capture uses 60 Hz before headset detection");
    require(captureFrameInterval(0,0).count()==16667,"unknown headset rate has safe 60 Hz cadence");
    for(const float hz:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),
                       -std::numeric_limits<float>::infinity(),0.f,-90.f,9.99f,1000.01f}) {
        require(!validHeadsetRefreshRate(hz),"invalid or implausible headset rates are rejected");
        expectNear(effectiveCaptureFps(0,hz),60,"invalid headset rates fall back to 60 Hz");
        require(captureFrameInterval(0,hz).count()==16667,"invalid headset rates cannot divide by zero or create invalid cadence");
        expectNear(effectiveCaptureFps(90,hz),90,"manual rate remains independent of failed headset detection");
    }
    for(const float hz:{10.f,59.94f,72.f,90.f,119.88f,144.f,165.f,1000.f}) {
        require(validHeadsetRefreshRate(hz),"plausible headset rate is accepted");
        settings.headsetRefreshHz=hz;
        expectNear(settings.effectiveFps(),hz,"automatic capture keeps the headset frequency including its fraction");
        require(captureFrameInterval(0,hz).count()==std::llround(1000000.0/double(hz)),"capture interval is rounded in microseconds without integer Hz truncation");
        expectNear(effectiveCaptureFps(72,hz),72,"manual capture selection takes priority over headset detection");
    }
    require(captureFrameInterval(0,59.94f).count()==16683,"59.94 Hz maintains fractional cadence");
    require(captureFrameInterval(0,119.88f).count()==8342,"119.88 Hz maintains fractional cadence");
    require(captureFrameInterval(90,120.f).count()==11111,"manual capture cadence uses the configured rate");
    require(captureFrameInterval(1,0).count()==100000 && captureFrameInterval(10000,0).count()==6944,"unexpected manual values remain safely bounded");

    const auto path=std::filesystem::temp_directory_path()/(L"ovr-capture-refresh-test-"+
        std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".ini");
    struct Cleanup {std::filesystem::path path; ~Cleanup(){std::error_code error; std::filesystem::remove(path,error);}} cleanup{path};
    require(Settings::load(path).fps==0,"missing settings file selects automatic rate");
    {std::ofstream out(path); out<<"[capture]\nscale=1\n";}
    require(Settings::load(path).fps==0,"missing fps key selects automatic rate");
    auto store=[&](const wchar_t* value) {
        require(WritePrivateProfileStringW(L"capture",L"fps",value,path.c_str())!=FALSE,"write fps parse fixture");
        WritePrivateProfileStringW(nullptr,nullptr,nullptr,path.c_str());
        return Settings::load(path);
    };
    for(const wchar_t* value:{L"",L"0",L"-1",L"nan",L"inf",L"garbage",L"60hz"})
        require(store(value).fps==0,"missing or invalid persisted fps selects automatic rate");
    for(const auto entry:{std::pair{L"1",10},std::pair{L"0.5",10},std::pair{L"59.94",59},
                         std::pair{L"60",60},std::pair{L"90",90},std::pair{L"144",144},std::pair{L"999",144}})
        require(store(entry.first).fps==entry.second,"positive persisted fps retains the existing bounded manual selection");
    settings={}; settings.headsetRefreshHz=119.88f;
    require(settings.savePanel(path),"automatic selection saves successfully after headset detection");
    require(GetPrivateProfileIntW(L"capture",L"fps",-1,path.c_str())==0,"saving detected headset rate persists automatic choice instead of a manual rate");
    auto restored=Settings::load(path);
    require(restored.fps==0 && restored.headsetRefreshHz==0,"automatic choice survives restart and transient detection is reset");
    expectNear(restored.effectiveFps(),60,"restarted automatic capture waits for a fresh headset reading");
    restored.headsetRefreshHz=59.94f;
    expectNear(restored.effectiveFps(),59.94f,"automatic preference follows a different headset after restart");
    restored.fps=90;
    require(restored.savePanel(path) && Settings::load(path).fps==90,"manual selection remains persistent with detected headset rate");
}
