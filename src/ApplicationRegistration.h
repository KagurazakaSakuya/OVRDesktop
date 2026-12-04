#pragma once
#include "Common.h"
#include <fstream>
#include <regex>

inline constexpr const char* ApplicationKey="local.ovrdesktop";
inline void checkApplication(vr::EVRApplicationError error,const char* operation) {
    if(error!=vr::VRApplicationError_None)
        throw std::runtime_error(std::string(operation)+": "+vr::VRApplications()->GetApplicationsErrorNameFromEnum(error));
}
inline void setAutoLaunch(bool enabled) {
    checkApplication(vr::VRApplications()->SetApplicationAutoLaunch(ApplicationKey,enabled),"Set SteamVR auto-launch");
    if(vr::VRApplications()->GetApplicationAutoLaunch(ApplicationKey)!=enabled)
        throw std::runtime_error("SteamVR auto-launch verification failed");
}
inline std::string applicationProperty(vr::EVRApplicationProperty property) {
    char text[32768]{}; vr::EVRApplicationError error{};
    vr::VRApplications()->GetApplicationPropertyString(ApplicationKey,property,text,DWORD(std::size(text)),&error);
    if(error==vr::VRApplicationError_PropertyNotSet && property==vr::VRApplicationProperty_Arguments_String) return {};
    checkApplication(error,"Read registered application property");
    return text;
}
inline void registerApplication(const std::filesystem::path& root) {
    auto* apps=vr::VRApplications();
    const auto manifest=std::filesystem::absolute(root/L"application.vrmanifest");
    const auto executable=std::filesystem::absolute(root/L"OVRDesktop.exe").lexically_normal();
    auto add=[&]() { checkApplication(apps->AddApplicationManifest(manifest.u8string().c_str(),false),"Register permanent SteamVR application"); };
    add();
    bool autoLaunch=apps->GetApplicationAutoLaunch(ApplicationKey);
    for(int attempt=0;attempt<8;++attempt) {
        auto registered=std::filesystem::u8path(applicationProperty(vr::VRApplicationProperty_BinaryPath_String)).lexically_normal();
        // SteamVR can return success while preferring an older temporary manifest with the same key.
        if(_wcsicmp(registered.c_str(),executable.c_str())==0 && applicationProperty(vr::VRApplicationProperty_Arguments_String)=="--background") {
            if(apps->GetApplicationAutoLaunch(ApplicationKey)!=autoLaunch) setAutoLaunch(autoLaunch);
            return;
        }
        auto stale=registered.parent_path()/L"application.vrmanifest";
        std::ifstream input(stale);
        std::string contents{std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
        const std::string field="\"app_key\"";
        auto first=contents.find(field);
        if(_wcsicmp(registered.filename().c_str(),L"OVRDesktop.exe")!=0 || first==std::string::npos ||
           contents.find(field,first+field.size())!=std::string::npos ||
           !std::regex_search(contents,std::regex(R"re("app_key"\s*:\s*"local\.ovrdesktop")re")))
            throw std::runtime_error("Conflicting OVR Desktop registration cannot be safely replaced: "+stale.u8string());
        checkApplication(apps->RemoveApplicationManifest(stale.u8string().c_str()),"Remove old OVR Desktop registration");
        add();
    }
    throw std::runtime_error("SteamVR still reports an old OVR Desktop executable after registration");
}
inline void printStartupStatus() {
    auto* apps=vr::VRApplications();
    bool installed=apps->IsApplicationInstalled(ApplicationKey);
    std::cout << "SteamVR registered: " << (installed?"yes":"no")
        << " | Auto-launch: " << (installed && apps->GetApplicationAutoLaunch(ApplicationKey)?"ON":"OFF") << '\n';
    if(installed) {
        std::cout << "Registered executable: " << applicationProperty(vr::VRApplicationProperty_BinaryPath_String)
            << "\nLaunch arguments: " << applicationProperty(vr::VRApplicationProperty_Arguments_String) << '\n';
    }
}
