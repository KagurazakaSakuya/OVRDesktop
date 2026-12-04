#pragma once
#include "Common.h"
#include "SettingsLocation.h"
#include <appmodel.h>
#include <shlwapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.h>
#include <vector>
#include <winrt/Windows.Management.Deployment.h>
#pragma comment(lib,"shlwapi.lib")
#pragma comment(lib,"windowsapp.lib")

inline bool notificationRegistrationSupported() {
    using Version=LONG(WINAPI*)(OSVERSIONINFOW*);
    auto query=reinterpret_cast<Version>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));
    OSVERSIONINFOW version{}; version.dwOSVersionInfoSize=sizeof(version);
    return query && query(&version)==0 && version.dwMajorVersion>=10 && version.dwBuildNumber>=22000;
}
inline bool notificationRegistrationMatches(const std::filesystem::path& root) {
    constexpr wchar_t family[]=L"OVRDesktop.NotificationIdentity_0q0grhjqvsa3e";
    UINT32 count=0,length=0;
    if(GetPackagesByPackageFamily(family,&count,nullptr,&length,nullptr)!=ERROR_INSUFFICIENT_BUFFER) return false;
    std::vector<PWSTR> names(count); std::vector<wchar_t> buffer(length);
    if(GetPackagesByPackageFamily(family,&count,names.data(),&length,buffer.data())!=ERROR_SUCCESS) return false;
    for(UINT32 i=0;i<count;++i) {
        UINT32 size=0;
        if(GetPackagePathByFullName2(names[i],PackagePathType_EffectiveExternal,&size,nullptr)!=ERROR_INSUFFICIENT_BUFFER) continue;
        std::vector<wchar_t> path(size);
        if(GetPackagePathByFullName2(names[i],PackagePathType_EffectiveExternal,&size,path.data())!=ERROR_SUCCESS) continue;
        std::error_code error;
        if(std::filesystem::equivalent(path.data(),root,error) && !error) return true;
    }
    return false;
}
inline winrt::Windows::Foundation::Uri packageFileUri(const std::filesystem::path& path) {
    wchar_t url[32768]{}; DWORD length=DWORD(std::size(url));
    check(UrlCreateFromPathW(path.c_str(),url,&length,0),"Create notification package URI");
    std::wstring escaped(url);
    // UrlCreateFromPath leaves # unescaped; WinRT would treat the rest as a
    // fragment instead of part of a valid Windows directory name.
    for(size_t at=0;(at=escaped.find(L'#',at))!=std::wstring::npos;at+=3) escaped.replace(at,1,L"%23");
    return winrt::Windows::Foundation::Uri(escaped);
}
inline constexpr wchar_t NotificationSetupKey[]=L"Software\\OVRDesktop\\Setup";
inline bool notificationConsentAttempted(const wchar_t* path=NotificationSetupKey) {
    DWORD requested=0,size=sizeof(requested);
    return RegGetValueW(HKEY_CURRENT_USER,path,L"NotificationConsentRequested",RRF_RT_REG_DWORD,nullptr,&requested,&size)==ERROR_SUCCESS && requested!=0;
}
inline void saveNotificationConsentAttempt(bool attempted,const wchar_t* path=NotificationSetupKey) {
    HKEY key=nullptr;
    if(RegCreateKeyExW(HKEY_CURRENT_USER,path,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)==ERROR_SUCCESS) {
        DWORD requested=attempted?1:0;
        RegSetValueExW(key,L"NotificationConsentRequested",0,REG_DWORD,reinterpret_cast<const BYTE*>(&requested),sizeof(requested));
        RegCloseKey(key);
    }
}
// Called by the authorized helper in the same user account as the main app.
// The caller supplies an initialized COM apartment. No script or consent is fabricated.
inline void registerNotificationPackage(const std::filesystem::path& root) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    struct Apartment {~Apartment(){winrt::uninit_apartment();}} apartment;
    if(!notificationRegistrationSupported() || !GetPrivateProfileIntW(L"notifications",L"enabled",1,applicationSettingsFile(root).c_str()) || notificationRegistrationMatches(root)) return;
    const auto package=root/L"Notifications.msix";
    if(!std::filesystem::is_regular_file(package)) throw std::runtime_error("Notification component missing from the application directory");
    using namespace winrt::Windows::Management::Deployment;
    PackageManager manager;
    // An identity already registered against another portable directory must
    // be replaced before rebinding its external executable location.
    for(const auto& installed:manager.FindPackagesForUser(L"")) {
        if(installed.Id().FamilyName()==L"OVRDesktop.NotificationIdentity_0q0grhjqvsa3e") {
            auto removal=manager.RemovePackageAsync(installed.Id().FullName()).get();
            check(removal.ExtendedErrorCode(),"Replace stale notification identity");
        }
    }
    AddPackageOptions options; options.ExternalLocationUri(packageFileUri(root)); options.AllowUnsigned(true);
    auto operation=manager.AddPackageByUriAsync(packageFileUri(package),options);
    auto result=operation.get();
    if(FAILED(result.ExtendedErrorCode())) {
        std::wcerr << L"Notification component registration: " << result.ErrorText().c_str() << L'\n';
        check(result.ExtendedErrorCode(),"Register notification component");
    }
    if(!notificationRegistrationMatches(root)) throw std::runtime_error("Notification registration did not match this application directory");
    saveNotificationConsentAttempt(false);
}
