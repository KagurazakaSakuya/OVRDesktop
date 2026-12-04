#include "Localization.h"
#include "Common.h"
#include "Notifications.h"
#include "NotificationRegistration.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.UI.Notifications.h>
#include <winrt/Windows.UI.Notifications.Management.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <appmodel.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <cerrno>
#include <thread>
#include <fstream>
#include <string_view>
#include <cwchar>
#pragma comment(lib,"windowsapp.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"shell32.lib")

using namespace winrt::Windows::UI::Notifications;
using namespace winrt::Windows::UI::Notifications::Management;
namespace {
int64_t notificationTime() {
    FILETIME value{}; GetSystemTimeAsFileTime(&value);
    return (int64_t(value.dwHighDateTime)<<32)|value.dwLowDateTime;
}
bool hasNotificationIdentity() {
    UINT32 length=0;
    return GetCurrentPackageFullName(&length,nullptr)==ERROR_INSUFFICIENT_BUFFER;
}
const char* accessName(UserNotificationListenerAccessStatus value) {
    switch(value) {
    case UserNotificationListenerAccessStatus::Allowed: return "Allowed";
    case UserNotificationListenerAccessStatus::Denied: return "Denied";
    default: return "Unspecified";
    }
}
}

struct NotificationReader::Impl {
    std::mutex mutex;
    std::shared_ptr<desktop::NotificationChangeSignal> signal=std::make_shared<desktop::NotificationChangeSignal>();
    std::atomic<bool> access{false},ready{false};
    std::atomic<bool> eligible{false},pending{false};
    std::atomic<uint64_t> snapshots{0},textDecodes{0},visibleSkips{0};
    desktop::NotificationInbox inbox;
    std::thread worker;
    bool wait(int ms,bool acceptRefresh=false) {
        return signal->wait(ms,acceptRefresh);
    }
    void run() noexcept {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            struct Apartment { ~Apartment(){winrt::uninit_apartment();} } apartment;
            auto listener=UserNotificationListener::Current();
            UserNotificationListener::NotificationChanged_revoker changes;
            bool eventAttempted=false;
            while(!signal->stopped()) {
                try {
                    bool allowed=listener.GetAccessStatus()==UserNotificationListenerAccessStatus::Allowed;
                    access=allowed;
                    if(!allowed) {
                        changes.revoke(); eventAttempted=false; signal->clearChanges();
                        ready=false;
                        { std::lock_guard<std::mutex> lock(mutex); inbox.reset(); pending=false; }
                        if(wait(1000)) break;
                        continue;
                    }
                    if(!eventAttempted) {
                        eventAttempted=true;
                        try {
                            // The callback owns only the wake signal, so a
                            // concurrent callback cannot outlive reader memory.
                            changes=listener.NotificationChanged(winrt::auto_revoke,[changed=signal](const auto&,const UserNotificationChangedEventArgs& event) {
                                try {
                                    changed->request(event.UserNotificationId(),event.ChangeKind()==UserNotificationChangedKind::Added,notificationTime());
                                } catch(...) { changed->request(); }
                            });
                        } catch(const winrt::hresult_error&) {
                            // Some Windows identities do not support this
                            // event. Periodic snapshots remain the fallback.
                        }
                    }
                    // Once startup history is baselined, the visible desktop
                    // needs only the permission check. A visibility transition
                    // wakes the worker and its timestamp excludes visible-era toasts.
                    auto readGeneration=signal->beginRead();
                    if(ready && !eligible.load(std::memory_order_acquire)) {
                        ++visibleSkips;
                        if(wait(500,true)) break;
                        continue;
                    }
                    const auto observed=notificationTime();
                    auto changed=signal->changes(observed);
                    std::sort(changed.begin(),changed.end(),[](const auto& a,const auto& b) { return a.sequence>b.sequence; });
                    std::map<uint32_t,desktop::NotificationChange> hints;
                    std::set<uint32_t> liveHints;
                    {
                        std::lock_guard<std::mutex> lock(mutex);
                        for(const auto& change:changed) {
                            hints.emplace(change.id,change);
                            if(change.added && liveHints.size()<32) liveHints.insert(change.id);
                            if(change.added) inbox.invalidate(change.id,change.sequence,change.observed);
                            else inbox.remove(change.id);
                        }
                        pending=inbox.pending();
                    }
                    auto operation=listener.GetNotificationsAsync(NotificationKinds::Toast);
                    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                    bool superseded=false;
                    while(operation.Status()==winrt::Windows::Foundation::AsyncStatus::Started && !signal->stopped() && std::chrono::steady_clock::now()<deadline) {
                        if(signal->changedSince(readGeneration)) { superseded=true; break; }
                        wait(25);
                    }
                    if(superseded) { operation.Cancel(); continue; }
                    if(signal->stopped() || operation.Status()==winrt::Windows::Foundation::AsyncStatus::Started) { operation.Cancel(); if(signal->stopped()) break; }
                    else {
                        auto notifications=operation.GetResults();
                        ++snapshots;
                        std::vector<desktop::NotificationText> rows;
                        std::vector<winrt::Windows::UI::Notifications::UserNotification> sources;
                        rows.reserve(notifications.Size()); sources.reserve(notifications.Size());
                        bool metadataComplete=true;
                        std::set<uint32_t> collected;
                        for(const auto& item:notifications) {
                            try {
                                desktop::NotificationText text;
                                text.id=item.Id(); text.created=item.CreationTime().time_since_epoch().count();
                                collected.insert(text.id);
                                winrt::Windows::UI::Notifications::UserNotification source=item;
                                auto hint=hints.find(text.id);
                                if(hint!=hints.end()) {
                                    if(!hint->second.added) continue;
                                    text.changeSequence=hint->second.sequence;
                                    text.received=hint->second.observed;
                                    if(liveHints.count(text.id)) {
                                        // Collection objects can lag an Added
                                        // callback. Resolve its exact ID from
                                        // the live listener before decoding.
                                        try { source=listener.GetNotification(text.id); }
                                        catch(const winrt::hresult_error&) { source=nullptr; }
                                        if(source) text.created=source.CreationTime().time_since_epoch().count();
                                    }
                                }
                                rows.push_back(std::move(text)); sources.push_back(source);
                            } catch(const winrt::hresult_error&) { metadataComplete=false; }
                        }
                        // An Added event may precede its appearance in the
                        // asynchronous collection. Do not wait for an unrelated
                        // notification to trigger delivery of that exact ID.
                        for(uint32_t id:liveHints) if(!collected.count(id)) {
                            try {
                                auto source=listener.GetNotification(id);
                                if(!source) continue;
                                const auto& hint=hints.at(id);
                                desktop::NotificationText text;
                                text.id=id; text.created=source.CreationTime().time_since_epoch().count();
                                text.changeSequence=hint.sequence; text.received=hint.observed;
                                rows.push_back(std::move(text)); sources.push_back(source);
                            } catch(const winrt::hresult_error&) { /* Event remains pending for retry. */ }
                        }
                        std::vector<size_t> decode;
                        {
                            std::lock_guard<std::mutex> lock(mutex);
                            auto probe=inbox.probeIds();
                            // Baseline only a bounded set of recent content
                            // signatures. Windows replacement can retain both
                            // ID and CreationTime, including on systems where
                            // NotificationChanged registration is unsupported.
                            std::vector<size_t> newest(rows.size());
                            for(size_t i=0;i<rows.size();++i) newest[i]=i;
                            std::sort(newest.begin(),newest.end(),[&](size_t a,size_t b) { return rows[a].created>rows[b].created; });
                            for(size_t i=0;i<std::min<size_t>(16,newest.size());++i) probe.insert(rows[newest[i]].id);
                            for(size_t i=0;i<rows.size();++i) if(inbox.wantsText(rows[i].id,rows[i].created,rows[i].changeSequence) || probe.count(rows[i].id)) decode.push_back(i);
                            std::sort(decode.begin(),decode.end(),[&](size_t a,size_t b) {
                                if(rows[a].changeSequence!=rows[b].changeSequence) return rows[a].changeSequence>rows[b].changeSequence;
                                return rows[a].created>rows[b].created;
                            });
                            decode.resize(std::min<size_t>(32,decode.size()));
                        }
                        for(size_t i:decode) {
                            if(signal->stopped()) break;
                            try {
                                const auto& item=sources[i]; auto& text=rows[i];
                                if(!item) continue;
                                ++textDecodes;
                                text.app=item.AppInfo().DisplayInfo().DisplayName().c_str();
                                auto binding=item.Notification().Visual().GetBinding(L"ToastGeneric");
                                if(!binding) {
                                    auto bindings=item.Notification().Visual().Bindings();
                                    if(bindings.Size()) binding=bindings.GetAt(0);
                                }
                                if(binding) for(const auto& part:binding.GetTextElements()) {
                                    auto value=part.Text();
                                    if(value.empty()) continue;
                                    if(!text.body.empty()) text.body+=L"\n";
                                    text.body+=value.c_str();
                                }
                                text.app.resize(std::min<size_t>(text.app.size(),128));
                                text.body.resize(std::min<size_t>(text.body.size(),2048));
                                text.contentRead=true;
                            } catch(const winrt::hresult_error&) {
                                // Keep its metadata in the inventory and retry
                                // the content next read; failure is not removal.
                                rows[i].app.clear(); rows[i].body.clear();
                            }
                        }
                        // Recheck revocation before transferring any notification text to the renderer.
                        bool stillAllowed=listener.GetAccessStatus()==UserNotificationListenerAccessStatus::Allowed;
                        access=stillAllowed;
                        // Never publish a snapshot already superseded by an
                        // event or visibility transition. Changes remain in
                        // the bounded signal until a current read decodes them.
                        if(stillAllowed && signal->changedSince(readGeneration)) {
                            if(wait(25)) break;
                            continue;
                        }
                        std::lock_guard<std::mutex> lock(mutex);
                        if(stillAllowed) {
                            for(const auto& change:changed) {
                                const bool handled=!change.added || std::any_of(rows.begin(),rows.end(),[&](const auto& row) {
                                    return row.id==change.id && row.contentRead;
                                });
                                if(handled) signal->acknowledge(change.id,change.sequence);
                            }
                            inbox.snapshot(std::move(rows),notificationTime(),metadataComplete); pending=inbox.pending(); ready=true;
                        }
                        else { inbox.reset(); pending=false; ready=false; }
                    }
                } catch(const winrt::hresult_error&) {
                    // A transient snapshot/content error must not establish a
                    // new history baseline and swallow the next real toast.
                    bool stillAllowed=false,permissionKnown=false;
                    try {
                        stillAllowed=listener.GetAccessStatus()==UserNotificationListenerAccessStatus::Allowed;
                        permissionKnown=true;
                    } catch(...) {}
                    access=stillAllowed;
                    if(permissionKnown && !stillAllowed) {
                        ready=false; signal->clearChanges();
                        std::lock_guard<std::mutex> lock(mutex); inbox.reset(); pending=false;
                    }
                }
                if(wait(500,true)) break;
            }
        } catch(const winrt::hresult_error& error) {
            std::cerr << "Notification listener unavailable (0x" << std::hex << unsigned(error.code().value) << std::dec << "). Open notification setup in the app Settings.\n";
        } catch(...) { std::cerr << "Notification listener stopped.\n"; }
        access=false;
    }
    ~Impl() { signal->stop(); if(worker.joinable()) worker.join(); }
};
NotificationReader::NotificationReader(bool enabled) { setEnabled(enabled); }
NotificationReader::~NotificationReader()=default;
void NotificationReader::setEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(ownerMutex_);
    if(enabled_==enabled) return;
    if(!enabled) { impl_.reset(); enabled_=false; return; }
    if(!hasNotificationIdentity()) {
        enabled_=true;
        std::cout << "Notifications: enable access in the app Settings, then restart the app.\n"; return;
    }
    auto reader=std::make_unique<Impl>();
    auto implementation=reader.get();
    implementation->worker=std::thread([implementation]() { implementation->run(); });
    impl_=std::move(reader); enabled_=true;
}
void NotificationReader::eligible(bool value) {
    std::lock_guard<std::mutex> ownerLock(ownerMutex_);
    if(!impl_ || impl_->eligible.load(std::memory_order_relaxed)==value) return;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->inbox.eligible(value,notificationTime()); impl_->pending=false;
        impl_->signal->clearChanges();
        impl_->eligible.store(value,std::memory_order_release);
    }
    impl_->signal->request();
}
std::optional<desktop::NotificationText> NotificationReader::take() {
    std::lock_guard<std::mutex> ownerLock(ownerMutex_);
    if(!impl_ || !impl_->access || !impl_->pending.load(std::memory_order_acquire)) return {};
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto value=impl_->inbox.take(notificationTime()); impl_->pending=impl_->inbox.pending(); return value;
}
bool NotificationReader::allowed() const { std::lock_guard<std::mutex> lock(ownerMutex_); return impl_ && impl_->access; }
bool NotificationReader::ready() const { std::lock_guard<std::mutex> lock(ownerMutex_); return impl_ && impl_->ready; }
bool NotificationReader::current(const desktop::NotificationText& text) const {
    std::lock_guard<std::mutex> ownerLock(ownerMutex_);
    if(!impl_ || !impl_->access) return false;
    std::lock_guard<std::mutex> lock(impl_->mutex); return impl_->inbox.current(text);
}
NotificationReaderStats NotificationReader::stats() const {
    std::lock_guard<std::mutex> lock(ownerMutex_);
    if(!impl_) return {};
    return {impl_->snapshots.load(),impl_->textDecodes.load(),impl_->visibleSkips.load()};
}

int notificationSetup(bool requestAccess,bool writeReport) {
    if(!hasNotificationIdentity()) {
        std::cout << "Notifications: no package identity. Enable notification access in the app Settings.\n"; return 2;
    }
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    struct Apartment { ~Apartment(){winrt::uninit_apartment();} } apartment;
    try {
        auto listener=UserNotificationListener::Current();
        auto status=listener.GetAccessStatus();
        if(requestAccess && status==UserNotificationListenerAccessStatus::Denied) {
            // Windows remembers a refusal. An explicit retry opens the system
            // permission page rather than displaying a consent dialog that
            // cannot change the stored denial.
            const auto opened=ShellExecuteW(nullptr,L"open",L"ms-settings:privacy-notifications",nullptr,nullptr,SW_SHOWNORMAL);
            return reinterpret_cast<INT_PTR>(opened)>32?3:4;
        }
        if(requestAccess && status!=UserNotificationListenerAccessStatus::Allowed) {
            // A real, foreground UI thread pumps messages while Windows owns its consent dialog.
            HWND window=CreateWindowExW(WS_EX_APPWINDOW,L"STATIC",desktop::i18n::get(desktop::i18n::Text::PermissionTitle),WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_VISIBLE,
                CW_USEDEFAULT,CW_USEDEFAULT,720,260,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            if(!window) throw std::runtime_error("Cannot open notification setup window");
            struct Window { HWND value; ~Window(){if(IsWindow(value)) DestroyWindow(value);} } owner{window};
            CreateWindowW(L"STATIC",desktop::i18n::get(desktop::i18n::Text::PermissionBody),
                WS_CHILD|WS_VISIBLE,20,25,675,180,window,nullptr,GetModuleHandleW(nullptr),nullptr);
            SetForegroundWindow(window); UpdateWindow(window);
            auto operation=listener.RequestAccessAsync();
            while(operation.Status()==winrt::Windows::Foundation::AsyncStatus::Started) {
                MSG message{};
                while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
                if(!IsWindow(window)) { operation.Cancel(); return 3; }
                MsgWaitForMultipleObjects(0,nullptr,FALSE,30,QS_ALLINPUT);
            }
            status=operation.GetResults();
        }
        std::cout << "Notifications access: " << accessName(status) << '\n';
        if(writeReport) {
            std::ofstream statusFile(executableDirectory()/L"notification-status.txt");
            statusFile << "Notifications access: " << accessName(status) << '\n';
        }
        if(status!=UserNotificationListenerAccessStatus::Allowed)
            std::cout << "Allow OVR Desktop under Windows Settings > Privacy & security > Notifications.\n";
        return status==UserNotificationListenerAccessStatus::Allowed?0:3;
    } catch(const winrt::hresult_error& error) {
        std::cerr << "Notification setup failed: 0x" << std::hex << unsigned(error.code().value) << std::dec << '\n'; return 4;
    }
}

void notificationFirstRunSetup() {
    // Startup is deliberately quiet. Windows consent is requested only by the
    // notification button, so a VR launch cannot interrupt the user with setup.
}

int registerNotifications(const std::filesystem::path& root) noexcept {
    try {
        if(!notificationRegistrationSupported()) return NotificationUnavailable;
        registerNotificationPackage(root);
        return notificationRegistrationMatches(root)?NotificationConfigured:NotificationConfigurationFailed;
    } catch(const std::exception& error) {
        std::cerr << "Notification registration failed: " << error.what() << '\n';
    } catch(...) { std::cerr << "Notification registration failed.\n"; }
    return NotificationConfigurationFailed;
}

namespace {
std::wstring notificationOwnerArguments() {
    FILETIME created{},exited{},kernel{},user{};
    if(!GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user))
        throw std::runtime_error("Cannot identify notification setup owner");
    const auto stamp=(uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime;
    return L" --integration-owner "+std::to_wstring(GetCurrentProcessId())+L" "+std::to_wstring(stamp);
}
int elevateNotificationRegistration(const std::filesystem::path& root,HWND owner) {
    wchar_t executable[32768]{};
    const DWORD length=GetModuleFileNameW(nullptr,executable,DWORD(std::size(executable)));
    if(!length || length>=std::size(executable)) return NotificationConfigurationFailed;
    SHELLEXECUTEINFOW launch{}; launch.cbSize=sizeof(launch);
    launch.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
    launch.hwnd=owner; launch.lpVerb=L"runas"; launch.lpFile=executable;
    const auto arguments=L"--register-notifications"+notificationOwnerArguments()+applicationSettingsArguments();
    launch.lpParameters=arguments.c_str(); launch.lpDirectory=root.c_str(); launch.nShow=SW_HIDE;
    if(!ShellExecuteExW(&launch)) return GetLastError()==ERROR_CANCELLED?NotificationNeedsAuthorization:NotificationConfigurationFailed;
    if(!launch.hProcess) return NotificationConfigurationFailed;
    struct Process { HANDLE value; ~Process(){CloseHandle(value);} } process{launch.hProcess};
    if(WaitForSingleObject(process.value,INFINITE)!=WAIT_OBJECT_0) return NotificationConfigurationFailed;
    DWORD code=NotificationConfigurationFailed;
    if(!GetExitCodeProcess(process.value,&code)) return NotificationConfigurationFailed;
    if(code==NotificationUnavailable) return NotificationUnavailable;
    return code==NotificationConfigured && notificationRegistrationMatches(root)?NotificationConfigured:NotificationConfigurationFailed;
}
int normalizedNotificationAccess(int code) {
    if(code==0) return NotificationConfigured;
    if(code==2 || code==3) return NotificationNeedsAuthorization;
    return NotificationConfigurationFailed;
}
}

int configureNotifications(const std::filesystem::path& root,HWND owner) noexcept {
    try {
        struct Operations {
            const std::filesystem::path& root; HWND owner;
            bool supported() const { return notificationRegistrationSupported(); }
            bool registered() const { return notificationRegistrationMatches(root); }
            bool currentIdentity() const { return hasNotificationIdentity(); }
            int registerPackage() const { return elevateNotificationRegistration(root,owner); }
            int requestAccess() const {
                saveNotificationConsentAttempt(true);
                if(auto code=activateNotificationIdentity(L"--enable-notifications"+notificationOwnerArguments(),true)) return normalizedNotificationAccess(*code);
                return normalizedNotificationAccess(notificationSetup(true,false));
            }
        } operations{root,owner};
        return runNotificationConfiguration(operations);
    } catch(const std::exception& error) {
        std::cerr << "Notification setup failed: " << error.what() << '\n';
    } catch(...) { std::cerr << "Notification setup failed.\n"; }
    return NotificationConfigurationFailed;
}

int notificationStatusGui() noexcept {
    try {
        if(!notificationRegistrationSupported()) return NotificationUnavailable;
        if(!GetPrivateProfileIntW(L"notifications",L"enabled",1,applicationSettingsFile(executableDirectory()).c_str())) return NotificationConfigurationFailed;
        if(!hasNotificationIdentity()) {
            if(auto code=activateNotificationIdentity(L"--notification-status-gui"+notificationOwnerArguments(),true))
                return *code==NotificationConfigured?NotificationNeedsRestart:*code;
            return NotificationNeedsAuthorization;
        }
        return normalizedNotificationAccess(notificationSetup(false,false));
    } catch(...) { return NotificationUnavailable; }
}

bool notificationIdentityActive() noexcept { return hasNotificationIdentity(); }

bool notificationSetupOwnerGuard(int argc,wchar_t** argv) noexcept {
    try {
        int ownerArgument=0;
        for(int i=1;i<argc;++i) if(std::wstring_view(argv[i])==L"--integration-owner") {
            if(ownerArgument) return false;
            ownerArgument=i;
        }
        if(!ownerArgument) return true;
        if(ownerArgument+2>=argc) return false;
        auto number=[](const wchar_t* text,uint64_t& value) {
            if(!text || !*text) return false;
            for(const wchar_t* at=text;*at;++at) if(*at<L'0' || *at>L'9') return false;
            wchar_t* end=nullptr; errno=0; value=wcstoull(text,&end,10);
            return errno!=ERANGE && end && !*end && value!=0;
        };
        uint64_t pid=0,stamp=0;
        if(!number(argv[ownerArgument+1],pid) || pid>MAXDWORD || pid==GetCurrentProcessId() ||
           !number(argv[ownerArgument+2],stamp)) return false;
        HANDLE process=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,DWORD(pid));
        if(!process) return false;
        FILETIME created{},exited{},kernel{},user{};
        const bool alive=GetProcessTimes(process,&created,&exited,&kernel,&user) &&
            ((uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime)==stamp &&
            WaitForSingleObject(process,0)==WAIT_TIMEOUT;
        if(!alive) { CloseHandle(process); return false; }
        try {
            // This thread exists only in a short-lived setup/probe process.
            // Broker-launched elevated/identity helpers do not inherit our job.
            std::thread([process]() {
                const DWORD result=WaitForSingleObject(process,INFINITE);
                CloseHandle(process);
                if(result==WAIT_OBJECT_0) TerminateProcess(GetCurrentProcess(),ERROR_CANCELLED);
            }).detach();
        } catch(...) { CloseHandle(process); return false; }
        return true;
    } catch(...) { return false; }
}

std::optional<int> activateNotificationIdentity(const std::wstring& arguments,bool wait) {
    if(hasNotificationIdentity()) return {};
    constexpr wchar_t family[]=L"OVRDesktop.NotificationIdentity_0q0grhjqvsa3e";
    if(!notificationRegistrationMatches(executableDirectory())) return {};
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    struct Apartment { ~Apartment(){winrt::uninit_apartment();} } apartment;
    ComPtr<IApplicationActivationManager> manager;
    // Keep activation arguments alive even when this launcher exits immediately.
    check(CoCreateInstance(CLSID_ApplicationActivationManager,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&manager)),"Create Windows app activation manager");
    DWORD pid=0;
    auto command=arguments+L" --identity"+applicationSettingsArguments();
    check(manager->ActivateApplication((std::wstring(family)+L"!OVRDesktop").c_str(),command.c_str(),AO_NOERRORUI,&pid),"Activate notification identity");
    if(!wait) return 0;
    HANDLE process=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process) throw std::runtime_error("Cannot wait for notification setup");
    struct Process { HANDLE value; ~Process(){CloseHandle(value);} } owner{process};
    for(;;) {
        DWORD result=MsgWaitForMultipleObjects(1,&process,FALSE,100,QS_ALLINPUT);
        if(result==WAIT_OBJECT_0) break;
        if(result==WAIT_FAILED) throw std::runtime_error("Cannot wait for notification setup");
        MSG message{}; while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
    }
    DWORD exitCode=1; GetExitCodeProcess(process,&exitCode); return int(exitCode);
}

int notificationSelfTest() {
    if(!hasNotificationIdentity()) return 2;
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    struct Apartment { ~Apartment(){winrt::uninit_apartment();} } apartment;
    std::ofstream report(executableDirectory()/L"notification-test.txt");
    try {
        NotificationReader reader(true); reader.eligible(true);
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
        while(!reader.ready() && std::chrono::steady_clock::now()<deadline) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if(!reader.ready()) { report << "FAIL: notification listener baseline unavailable.\n"; return 3; }
        reader.eligible(false);
        auto beforeVisible=reader.stats();
        deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while(reader.stats().visibleSkips==beforeVisible.visibleSkips && std::chrono::steady_clock::now()<deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        beforeVisible=reader.stats();
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        auto afterVisible=reader.stats();
        if(afterVisible.visibleSkips==beforeVisible.visibleSkips || afterVisible.snapshots!=beforeVisible.snapshots ||
            afterVisible.textDecodes!=beforeVisible.textDecodes) {
            report << "FAIL: visible desktop performed notification collection/content reads.\n"; return 6;
        }
        reader.eligible(true);
        auto appId=winrt::Windows::ApplicationModel::Package::Current().Id().FamilyName()+L"!OVRDesktop";
        auto notifier=ToastNotificationManager::CreateToastNotifier(appId);
        const auto tag=winrt::hstring(L"OVR"+std::to_wstring(GetCurrentProcessId()));
        auto show=[&](const wchar_t* version) {
            winrt::Windows::Data::Xml::Dom::XmlDocument xml;
            xml.LoadXml(L"<toast><visual><binding template='ToastGeneric'><text>OVR Desktop 通知测试</text><text>OVR notification replacement "+std::wstring(version)+L"</text></binding></visual></toast>");
            ToastNotification toast(xml); toast.Tag(tag); toast.Group(L"Diagnostics");
            toast.ExpirationTime(winrt::clock::now()+std::chrono::seconds(15)); notifier.Show(toast);
        };
        struct Cleanup {
            winrt::hstring id,tag;
            ~Cleanup() { try { ToastNotificationManager::History().Remove(tag,L"Diagnostics",id); } catch(...) {} }
        } cleanup{appId,tag};
        auto receive=[&](const wchar_t* version)->std::optional<desktop::NotificationText> {
            const auto expected=L"OVR notification replacement "+std::wstring(version);
            const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            while(std::chrono::steady_clock::now()<until) {
                if(auto text=reader.take()) if(text->app==L"OVR Desktop" && text->body.find(expected)!=std::wstring::npos) return text;
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
            return {};
        };
        show(L"A"); auto first=receive(L"A");
        if(!first) { report << "FAIL: synthetic A was not received (Windows notification settings may suppress it).\n"; return 4; }
        show(L"B"); auto second=receive(L"B");
        if(!second) { report << "FAIL: same-tag B replacement was not received.\n"; return 7; }
        if(reader.current(*first)) { report << "FAIL: replacement left old A revision current.\n"; return 8; }
        show(L"C"); auto third=receive(L"C");
        if(!third) { report << "FAIL: same-tag C replacement was not received.\n"; return 9; }
        if(reader.current(*second) || !reader.current(*third)) { report << "FAIL: C inventory did not supersede B.\n"; return 10; }
        // Stable snapshots must not resurface either superseded version.
        deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(1100);
        while(std::chrono::steady_clock::now()<deadline) {
            if(auto text=reader.take()) if(text->app==L"OVR Desktop" && text->body.find(L"OVR notification replacement ")!=std::wstring::npos) {
                report << "FAIL: an unchanged/superseded synthetic version was replayed.\n"; return 11;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        ToastNotificationManager::History().Remove(tag,L"Diagnostics",appId);
        deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while(reader.current(*third) && std::chrono::steady_clock::now()<deadline) std::this_thread::sleep_for(std::chrono::milliseconds(25));
        if(reader.current(*third)) { report << "FAIL: Windows dismissal left C revision current.\n"; return 12; }
        auto counters=reader.stats();
        report << "PASS: Windows toast -> A/B/C same-tag replacements -> reader latest revision.\n"
            << "PASS: old versions never replay; removing the Windows toast invalidates the displayed revision.\n"
            << "PASS: visible desktop skips collection/content reads; hidden transition wakes the reader.\n"
            << "Synthetic IDs equal: " << (first->id==second->id && second->id==third->id)
            << "; creation timestamps equal: " << (first->created==second->created && second->created==third->created) << ".\n"
            << "Reader counters: snapshots=" << counters.snapshots << ", text decodes=" << counters.textDecodes
            << ", visible skips=" << counters.visibleSkips << ". No notification contents logged. Test toast removed.\n";
        return 0;
    } catch(const winrt::hresult_error& error) {
        report << "FAIL: Windows notification API 0x" << std::hex << unsigned(error.code().value) << '\n'; return 5;
    }
}
