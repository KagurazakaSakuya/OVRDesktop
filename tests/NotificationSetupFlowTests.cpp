#include "../src/NotificationSetupFlow.h"
#include "../src/Notifications.h"
#include <appmodel.h>
#include <tlhelp32.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
int checks=0;
void require(bool value,const char* name) { ++checks; if(!value) throw std::runtime_error(name); }
DWORD currentThreadCount() {
    const HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    if(snapshot==INVALID_HANDLE_VALUE) throw std::runtime_error("thread snapshot");
    THREADENTRY32 entry{}; entry.dwSize=sizeof(entry); DWORD count=0;
    if(Thread32First(snapshot,&entry)) do {
        if(entry.th32OwnerProcessID==GetCurrentProcessId()) ++count;
    } while(Thread32Next(snapshot,&entry));
    CloseHandle(snapshot); return count;
}
struct Handle {
    HANDLE value=nullptr;
    explicit Handle(HANDLE handle=nullptr):value(handle) {}
    ~Handle() { if(value) CloseHandle(value); }
    Handle(const Handle&)=delete;
};
struct Fixture {
    PROCESS_INFORMATION process{};
    explicit Fixture(PROCESS_INFORMATION value):process(value) {}
    ~Fixture() {
        if(WaitForSingleObject(process.hProcess,0)==WAIT_TIMEOUT) TerminateProcess(process.hProcess,ERROR_CANCELLED);
        CloseHandle(process.hThread); CloseHandle(process.hProcess);
    }
    Fixture(const Fixture&)=delete;
};
Fixture fixture(const std::wstring& arguments) {
    wchar_t path[32768]{};
    require(GetModuleFileNameW(nullptr,path,DWORD(std::size(path)))!=0,"fixture executable path");
    auto command=L"\""+std::wstring(path)+L"\" "+arguments;
    STARTUPINFOW startup{}; startup.cb=sizeof(startup); PROCESS_INFORMATION child{};
    require(CreateProcessW(path,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child)!=FALSE,"launch private fixture");
    return Fixture(child);
}
uint64_t creationStamp(HANDLE process) {
    FILETIME created{},exited{},kernel{},user{};
    require(GetProcessTimes(process,&created,&exited,&kernel,&user)!=FALSE,"fixture process creation time");
    return (uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime;
}
DWORD fixtureExit(HANDLE process) {
    require(WaitForSingleObject(process,2500)==WAIT_OBJECT_0,"private fixture exits promptly");
    DWORD code=0; require(GetExitCodeProcess(process,&code)!=FALSE,"private fixture exit code"); return code;
}
void testOwnerGuard() {
    wchar_t mode[]=L"test",flag[]=L"--integration-owner",zero[]=L"0",invalid[]=L"-1",oversize[]=L"18446744073709551616";
    wchar_t* noOwner[]{mode};
    require(notificationSetupOwnerGuard(1,noOwner),"legacy CLI has no owner guard");
    wchar_t* missing[]{mode,flag};
    require(!notificationSetupOwnerGuard(2,missing),"missing owner fields rejected");
    wchar_t* emptyPid[]{mode,flag,zero,zero};
    require(!notificationSetupOwnerGuard(4,emptyPid),"zero owner identity rejected");
    wchar_t* negativePid[]{mode,flag,invalid,zero};
    require(!notificationSetupOwnerGuard(4,negativePid),"negative owner PID rejected");
    wchar_t* overflow[]{mode,flag,oversize,oversize};
    require(!notificationSetupOwnerGuard(4,overflow),"overflow owner identity rejected");
    const auto stem=L"Local\\OVRDesktop.NotificationOwnerTest."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64());
    const auto stopName=stem+L".Stop",ownerReadyName=stem+L".OwnerReady",guardReadyName=stem+L".GuardReady";
    Handle stop(CreateEventW(nullptr,TRUE,FALSE,stopName.c_str()));
    Handle ownerReady(CreateEventW(nullptr,TRUE,FALSE,ownerReadyName.c_str()));
    Handle guardReady(CreateEventW(nullptr,TRUE,FALSE,guardReadyName.c_str()));
    require(stop.value && ownerReady.value && guardReady.value,"private fixture events");
    auto owner=fixture(L"--fixture-owner "+stopName+L" "+ownerReadyName);
    require(WaitForSingleObject(ownerReady.value,2500)==WAIT_OBJECT_0,"private owner is ready");
    const auto stamp=creationStamp(owner.process.hProcess);
    const auto ownerPid=std::to_wstring(owner.process.dwProcessId);
    auto wrong=fixture(L"--fixture-guard "+guardReadyName+L" --integration-owner "+ownerPid+L" "+std::to_wstring(stamp+1));
    require(fixtureExit(wrong.process.hProcess)==3,"PID reuse timestamp mismatch is rejected");
    require(WaitForSingleObject(guardReady.value,0)==WAIT_TIMEOUT,"rejected helper does not perform setup work");
    auto guarded=fixture(L"--fixture-guard "+guardReadyName+L" --integration-owner "+ownerPid+L" "+std::to_wstring(stamp));
    require(WaitForSingleObject(guardReady.value,2500)==WAIT_OBJECT_0,"valid private helper reaches setup work");
    SetEvent(stop.value);
    require(fixtureExit(owner.process.hProcess)==0,"private owner stops normally");
    require(fixtureExit(guarded.process.hProcess)==ERROR_CANCELLED,"broker-style helper exits when its exact owner stops");
    ResetEvent(guardReady.value);
    auto late=fixture(L"--fixture-guard "+guardReadyName+L" --integration-owner "+ownerPid+L" "+std::to_wstring(stamp));
    require(fixtureExit(late.process.hProcess)==3,"already stopped owner is rejected");
    require(WaitForSingleObject(guardReady.value,0)==WAIT_TIMEOUT,"late helper does not perform setup work");
}
struct Operations {
    bool supportedValue=true,registeredValue=false,identityValue=false;
    int registrationResult=NotificationConfigured,accessResult=NotificationConfigured;
    std::string calls;
    bool supported() { calls+='s'; return supportedValue; }
    bool registered() { calls+='r'; return registeredValue; }
    bool currentIdentity() { calls+='i'; return identityValue; }
    int registerPackage() { calls+='e'; return registrationResult; }
    int requestAccess() { calls+='a'; return accessResult; }
};
}
int wmain(int argc,wchar_t** argv) {
    if(argc>1 && std::wstring(argv[1])==L"--fixture-owner") {
        if(argc!=4) return 3;
        Handle stop(OpenEventW(SYNCHRONIZE,FALSE,argv[2]));
        Handle ready(OpenEventW(EVENT_MODIFY_STATE,FALSE,argv[3]));
        if(!stop.value || !ready.value) return 3;
        SetEvent(ready.value); return WaitForSingleObject(stop.value,INFINITE)==WAIT_OBJECT_0?0:3;
    }
    if(argc>1 && std::wstring(argv[1])==L"--fixture-guard") {
        if(argc!=6 || !notificationSetupOwnerGuard(argc,argv)) return 3;
        Handle ready(OpenEventW(EVENT_MODIFY_STATE,FALSE,argv[2]));
        if(!ready.value) return 3;
        SetEvent(ready.value); Sleep(INFINITE); return 3;
    }
    try {
        testOwnerGuard();
        Operations unavailable; unavailable.supportedValue=false;
        require(runNotificationConfiguration(unavailable)==NotificationUnavailable,"unsupported status");
        require(unavailable.calls=="s","unsupported platform must not elevate or request access");
        Operations fresh;
        require(runNotificationConfiguration(fresh)==NotificationNeedsRestart,"new identity needs restart");
        require(fresh.calls=="sreia","registration precedes consent");
        Operations existing; existing.registeredValue=true;
        require(runNotificationConfiguration(existing)==NotificationNeedsRestart,"registered identity still requires activation");
        require(existing.calls=="sria","existing registration avoids UAC");
        Operations active; active.registeredValue=true; active.identityValue=true;
        require(runNotificationConfiguration(active)==NotificationConfigured,"existing process identity can continue without restart");
        require(active.calls=="sria","active identity avoids UAC");
        for(const int code:{NotificationNeedsAuthorization,NotificationConfigurationFailed,NotificationUnavailable}) {
            Operations registration; registration.registrationResult=code;
            require(runNotificationConfiguration(registration)==code,"registration status preserved");
            require(registration.calls=="sre","failed or canceled registration must not request consent");
            Operations access; access.registeredValue=true; access.accessResult=code;
            require(runNotificationConfiguration(access)==code,"access status preserved");
            require(access.calls=="sria","access result does not trigger registration retry");
        }
        const DWORD before=currentThreadCount();
        {
            NotificationReader disabled(false);
            disabled.eligible(true);
            require(!disabled.allowed() && !disabled.ready() && !disabled.take(),"disabled reader is inactive");
            require(disabled.stats().snapshots==0,"disabled reader performs no collection");
            UINT32 size=0;
            if(GetCurrentPackageFullName(&size,nullptr)!=ERROR_INSUFFICIENT_BUFFER) {
                disabled.setEnabled(true);
                require(!disabled.allowed() && !disabled.ready() && !disabled.take(),"unpackaged reader awaits restart");
                require(disabled.stats().snapshots==0,"unpackaged reader performs no collection");
                disabled.setEnabled(false);
                disabled.setEnabled(true);
            }
            disabled.setEnabled(false);
            require(currentThreadCount()==before,"disabled or unpackaged reader does not start an idle worker");
        }
        std::cout << "PASS: " << checks << " notification setup flow checks; no UAC, package installation or permission request.\n";
        return 0;
    } catch(const std::exception& error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
