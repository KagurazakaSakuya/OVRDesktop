#pragma once
#include "Common.h"
#include <tlhelp32.h>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class WinHandle {
    HANDLE value_=nullptr;
public:
    explicit WinHandle(HANDLE value=nullptr):value_(value){}
    ~WinHandle(){ if(value_ && value_!=INVALID_HANDLE_VALUE) CloseHandle(value_); }
    WinHandle(const WinHandle&)=delete;
    WinHandle& operator=(const WinHandle&)=delete;
    WinHandle(WinHandle&& other) noexcept:value_(other.value_){ other.value_=nullptr; }
    HANDLE get() const { return value_; }
};

// Keep handles to this runtime instance: a new process with a reused PID must not keep us alive.
inline std::vector<WinHandle> steamVrProcesses(const std::filesystem::path& runtimePath,bool required=true) {
    WinHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    if(snapshot.get()==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot enumerate SteamVR processes");
    DWORD session=0;
    if(!ProcessIdToSessionId(GetCurrentProcessId(),&session)) throw std::runtime_error("Cannot determine Windows session");
    std::vector<WinHandle> result;
    bool foundServer=false;
    PROCESSENTRY32W entry{}; entry.dwSize=sizeof(entry);
    if(Process32FirstW(snapshot.get(),&entry)) do {
        bool server=_wcsicmp(entry.szExeFile,L"vrserver.exe")==0;
        if(!server && _wcsicmp(entry.szExeFile,L"vrmonitor.exe")!=0) continue;
        DWORD candidateSession=0;
        if(!ProcessIdToSessionId(entry.th32ProcessID,&candidateSession) || candidateSession!=session) continue;
        WinHandle process(OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,entry.th32ProcessID));
        if(!process.get()) continue;
        wchar_t path[32768]{}; DWORD length=DWORD(std::size(path));
        if(!QueryFullProcessImageNameW(process.get(),0,path,&length)) continue;
        auto actual=std::filesystem::path(path).lexically_normal();
        auto expected=(runtimePath/L"bin"/L"win64"/entry.szExeFile).lexically_normal();
        if(_wcsicmp(actual.c_str(),expected.c_str())!=0) continue;
        foundServer=foundServer || server;
        result.push_back(std::move(process));
    } while(Process32NextW(snapshot.get(),&entry));
    if(!foundServer) {
        if(required) throw std::runtime_error("SteamVR is not running, or its process cannot be monitored. Start SteamVR first.");
        result.clear();
    }
    return result;
}

// Input cleanup may itself hit a stalled system hook. Keep self-termination independent of it.
inline void forceOwnProcessExit(std::function<void()> releaseInput,UINT exitCode=0) {
    std::thread terminator([exitCode]() { Sleep(50); TerminateProcess(GetCurrentProcess(),exitCode); });
    releaseInput();
    TerminateProcess(GetCurrentProcess(),exitCode);
    terminator.join();
}

// Runs independently of OpenVR/D3D calls. The owner must outlive VR_Shutdown and GPU cleanup.
class ShutdownWatch {
    std::atomic<bool>& running_;
    WinHandle complete_{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    WinHandle quit_{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    std::vector<WinHandle> processes_;
    std::mutex notificationMutex_;
    std::shared_ptr<std::function<void()>> quitNotification_;
    bool notificationDelivered_=false;
    std::thread worker_;
    void notifyQuit() noexcept {
        // The notification only signals the UI's stop event; it must not wait
        // for the UI or cleanup. Never let a callback failure disarm the deadline.
        try {
            std::shared_ptr<std::function<void()>> notification;
            {
                std::lock_guard<std::mutex> lock(notificationMutex_);
                if(notificationDelivered_ || !quitNotification_) return;
                notificationDelivered_=true;
                notification=quitNotification_;
            }
            (*notification)();
        } catch(...) {}
    }
public:
    static constexpr DWORD GraceMs=500;
    ShutdownWatch(std::atomic<bool>& running,std::vector<WinHandle> processes,std::function<void()> forceExit,
                  DWORD graceMs=GraceMs):running_(running),processes_(std::move(processes)) {
        if(!complete_.get() || !quit_.get() || processes_.size()>MAXIMUM_WAIT_OBJECTS-2)
            throw std::runtime_error("Cannot create SteamVR shutdown monitor");
        worker_=std::thread([this,forceExit=std::move(forceExit),graceMs]() {
            std::vector<HANDLE> handles{complete_.get(),quit_.get()};
            for(const auto& process:processes_) handles.push_back(process.get());
            DWORD result=WaitForMultipleObjects(DWORD(handles.size()),handles.data(),FALSE,INFINITE);
            if(result==WAIT_OBJECT_0) return;
            running_=false;
            SetEvent(quit_.get());
            const auto cleanupStarted=GetTickCount64();
            notifyQuit();
            // Also bounds cleanup if the graphics driver or VR_Shutdown stops responding.
            const auto elapsed=GetTickCount64()-cleanupStarted;
            const DWORD remaining=elapsed>=graceMs?0:graceMs-DWORD(elapsed);
            if(WaitForSingleObject(complete_.get(),remaining)!=WAIT_OBJECT_0) forceExit();
        });
    }
    ~ShutdownWatch(){ SetEvent(complete_.get()); if(worker_.joinable()) worker_.join(); }
    bool isQuitting() const { return !running_.load(); }
    bool waitForQuit(DWORD milliseconds) const { return WaitForSingleObject(quit_.get(),milliseconds)==WAIT_OBJECT_0 || isQuitting(); }
    void requestQuit(){ running_=false; SetEvent(quit_.get()); }
    void setQuitNotification(std::function<void()> notification) {
        auto replacement=notification?std::make_shared<std::function<void()>>(std::move(notification)):nullptr;
        {
            std::lock_guard<std::mutex> lock(notificationMutex_);
            quitNotification_=std::move(replacement);
            notificationDelivered_=false;
        }
        // Startup can lose the runtime before the desktop window is created.
        // Late registration must still wake the hidden UI immediately.
        if(isQuitting()) notifyQuit();
    }
};

inline bool runtimeQuitEvent(uint32_t type) {
    // ProcessQuit also describes unrelated applications; never treat it as a runtime exit.
    return type==vr::VREvent_Quit || type==vr::VREvent_DriverRequestedQuit || type==vr::VREvent_RestartRequested;
}

inline bool waitingForHeadset(vr::EVRInitError error) {
    return error==vr::VRInitError_Driver_WirelessHmdNotConnected || error==vr::VRInitError_Init_HmdNotFound ||
        error==vr::VRInitError_Init_HmdNotFoundPresenceFailed;
}
