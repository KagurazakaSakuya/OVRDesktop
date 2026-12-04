#pragma once
#include "../src/SettingsLocation.h"
#include <iterator>
#include <thread>

inline void testSettingsLocation() {
    const auto directory=std::filesystem::temp_directory_path()/(L"ovr-settings-location-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    struct Cleanup {
        std::filesystem::path directory;
        ~Cleanup(){std::error_code error; std::filesystem::remove_all(directory,error);}
    } cleanup{directory};
    const auto first=directory/L"first",second=directory/L"second",target=directory/L"user"/L"settings.ini";
    std::filesystem::create_directories(first); std::filesystem::create_directories(second);
    const std::string original="; Keep manually written comments\r\n[input]\r\ndeadzone_px=10\r\nadministrator_helper=1\r\nadministrator_opt_in=1\r\n[custom]\r\nunknown_key=keep me\r\n";
    {std::ofstream out(first/L"settings.ini",std::ios::binary); out<<original;}
    {std::ofstream out(second/L"settings.ini",std::ios::binary); out<<"[input]\ndeadzone_px=6\nadministrator_opt_in=0\n";}
    auto bytes=[](const std::filesystem::path& file) {
        std::ifstream input(file,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>());
    };
    ensureSettingsFile(first,target);
    require(bytes(target)==original,"settings migration preserves all legacy bytes and custom keys");
    ensureSettingsFile(second,target);
    require(bytes(target)==original,"launching another directory cannot replace established user settings");
    auto changed=Settings::load(target);
    changed.deadzonePx=17; changed.smoothingMs=29; changed.touchMode=false; changed.notifications=false;
    changed.languageChoice=1; changed.fps=90; changed.resolutionHeight=1440; changed.scale=1.5f;
    require(changed.savePanel(target),"preferences save to durable file");
    ensureSettingsFile(second,target);
    const auto restored=Settings::load(target);
    expectNear(restored.deadzonePx,17,"durable deadzone survives another launch directory");
    expectNear(restored.smoothingMs,29,"durable smoothing survives restart");
    require(!restored.touchMode && !restored.notifications && restored.languageChoice==1,"mode notifications and language survive restart");
    require(restored.fps==90 && restored.resolutionHeight==1440 && restored.scale==1.5f,"capture preferences survive restart");
    require(GetPrivateProfileIntW(L"input",L"administrator_opt_in",0,target.c_str())==1,"migration and saves preserve explicit administrator consent");
    wchar_t custom[64]{}; GetPrivateProfileStringW(L"custom",L"unknown_key",L"",custom,DWORD(std::size(custom)),target.c_str());
    require(std::wstring(custom)==L"keep me","subsequent UI writes preserve manually added unknown keys");

    const auto empty=directory/L"empty"/L"settings.ini";
    ensureSettingsFile(directory/L"missing-bundle",empty);
    require(std::filesystem::is_regular_file(empty) && Settings::load(empty).deadzonePx==6,"missing bundled configuration creates durable default settings");
    changed.deadzonePx=23; require(changed.savePanel(empty),"new durable defaults can be saved");
    ensureSettingsFile(first,empty);
    expectNear(Settings::load(empty).deadzonePx,23,"legacy settings never overwrite an existing default-based user file");

    bool rejected=false;
    try {ensureSettingsFile(first,L"relative-settings.ini");} catch(const std::invalid_argument&) {rejected=true;}
    require(rejected,"relative settings destinations are rejected");
    const auto obstruction=directory/L"not-a-directory";
    {std::ofstream out(obstruction); out<<"file";}
    rejected=false;
    try {ensureSettingsFile(first,obstruction/L"settings.ini");} catch(const std::exception&) {rejected=true;}
    require(rejected && bytes(obstruction)=="file","unwritable destination reports failure without silently reverting to legacy settings");
    rejected=false;
    try {ensureSettingsFile(first,first);} catch(const std::exception&) {rejected=true;}
    require(rejected,"directory cannot be accepted as an existing settings file");

    {
        const auto readOnlyRoot=directory/L"readonly",readOnlySource=readOnlyRoot/L"settings.ini",readOnlyTarget=directory/L"readonly-user"/L"settings.ini";
        std::filesystem::create_directories(readOnlyRoot);
        {std::ofstream out(readOnlySource,std::ios::binary); out<<"[input]\ndeadzone_px=12\n";}
        struct RestoreAttributes {std::filesystem::path file; ~RestoreAttributes(){SetFileAttributesW(file.c_str(),FILE_ATTRIBUTE_NORMAL);}} restore{readOnlySource};
        require(SetFileAttributesW(readOnlySource.c_str(),FILE_ATTRIBUTE_READONLY)!=FALSE,"readonly bundle fixture configured");
        ensureSettingsFile(readOnlyRoot,readOnlyTarget);
        require((GetFileAttributesW(readOnlySource.c_str())&FILE_ATTRIBUTE_READONLY)!=0,"migration does not modify bundled source attributes");
        require((GetFileAttributesW(readOnlyTarget.c_str())&FILE_ATTRIBUTE_READONLY)==0 && changed.savePanel(readOnlyTarget),"readonly bundled configuration migrates into writable user preferences");
        require(bytes(readOnlySource)=="[input]\ndeadzone_px=12\n","migration and user saves leave readonly bundled content untouched");
    }

    const auto raced=directory/L"race"/L"settings.ini";
    std::exception_ptr errorA,errorB;
    std::thread a([&]{try{ensureSettingsFile(first,raced);}catch(...){errorA=std::current_exception();}});
    std::thread b([&]{try{ensureSettingsFile(second,raced);}catch(...){errorB=std::current_exception();}});
    a.join(); b.join();
    require(!errorA && !errorB,"simultaneous first launches migrate safely");
    require(bytes(raced)==original || bytes(raced)==bytes(second/L"settings.ini"),"simultaneous migration publishes exactly one complete legacy file");
}
