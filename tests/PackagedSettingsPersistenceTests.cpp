#include "../src/Settings.h"
#include "../src/SettingsLocation.h"
#include <shobjidl.h>
#include <fstream>
#include <iterator>
#include <string_view>
#pragma comment(lib,"uuid.lib")

namespace {
void require(bool condition,const char* message) {
    if(!condition) throw std::runtime_error(message);
}
struct ActivationResult {int exitCode; std::filesystem::path executable;};
ActivationResult activate(std::wstring_view mode,const std::filesystem::path& config) {
    require(config.is_absolute(),"identity fixture settings path must be absolute");
    require(mode==L"--settings-status" || mode==L"--setup-diagnose" || mode==L"--notification-status-gui" ||
        mode==L"--notification-test" || mode==L"--diagnose", "identity fixture requires an isolated diagnostic command");
    check(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"Initialize fixture COM apartment");
    struct Apartment {~Apartment(){CoUninitialize();}} apartment;
    ComPtr<IApplicationActivationManager> manager;
    check(CoCreateInstance(CLSID_ApplicationActivationManager,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&manager)),"Create fixture activation manager");
    const std::wstring arguments=std::wstring(mode)+L" --identity --settings-file \""+config.wstring()+L"\"";
    DWORD pid=0;
    check(manager->ActivateApplication(L"OVRDesktop.NotificationIdentity_0q0grhjqvsa3e!OVRDesktop",arguments.c_str(),AO_NOERRORUI,&pid),"Activate existing notification identity");
    require(pid && pid!=GetCurrentProcessId(),"identity activation returned an invalid child process");
    HANDLE process=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    require(process!=nullptr,"cannot open identity fixture child process");
    struct Process {HANDLE value; ~Process(){CloseHandle(value);}} owner{process};
    wchar_t executable[32768]{}; DWORD executableLength=DWORD(std::size(executable));
    require(QueryFullProcessImageNameW(process,0,executable,&executableLength)!=FALSE,"cannot locate activated identity executable");
    const std::filesystem::path activatedExecutable(executable);
    const ULONGLONG deadline=GetTickCount64()+(mode==L"--notification-test"?35000:15000);
    bool exited=false;
    while(GetTickCount64()<deadline) {
        const DWORD wait=MsgWaitForMultipleObjects(1,&process,FALSE,100,QS_ALLINPUT);
        if(wait==WAIT_OBJECT_0) {exited=true; break;}
        require(wait!=WAIT_FAILED,"cannot wait for identity fixture child process");
        MSG message{};
        while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) {TranslateMessage(&message); DispatchMessageW(&message);}
    }
    if(!exited) {
        // Terminate only the exact PID returned by this fixture's activation.
        HANDLE termination=OpenProcess(PROCESS_TERMINATE,FALSE,pid);
        if(termination) {TerminateProcess(termination,2); CloseHandle(termination);}
        throw std::runtime_error("identity fixture child process timed out");
    }
    DWORD exitCode=1;
    require(GetExitCodeProcess(process,&exitCode)!=FALSE,"cannot read identity fixture child exit code");
    std::cout<<"Identity fixture child PID="<<pid<<"; exit="<<exitCode<<"\n";
    return {int(exitCode),activatedExecutable};
}
std::string bytes(const std::filesystem::path& file) {
    std::ifstream input(file,std::ios::binary);
    require(input.is_open(),"cannot read identity fixture configuration bytes");
    return std::string(std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>());
}
void expectPreferences(const Settings& actual,const Settings& expected) {
    require(actual.languageChoice==expected.languageChoice && actual.fps==expected.fps && actual.resolutionHeight==expected.resolutionHeight && actual.scale==expected.scale,
        "identity migration changed interface or capture preferences");
    require(actual.touchMode==expected.touchMode && actual.stabilization==expected.stabilization && actual.deadzonePx==expected.deadzonePx && actual.smoothingMs==expected.smoothingMs && actual.notifications==expected.notifications,
        "identity migration changed interaction or notification preferences");
}
}

int wmain(int argc,wchar_t** argv) {
    try {
        if(argc==4 && std::wstring_view(argv[1])==L"--activate")
            return activate(argv[2],argv[3]).exitCode;
        require(argc==1,"usage: PackagedSettingsPersistenceTests.exe [--activate <read-only mode> <absolute fixture file>]");
        // Do not call applicationSettingsFile or seed this file from this native
        // process. The first creation must occur inside the activated identity.
        const auto config=userSettingsFile().parent_path()/(L"packaged-first-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".ini");
        require(!std::filesystem::exists(config),"packaged first-launch fixture already exists");
        struct Cleanup {std::filesystem::path file; ~Cleanup(){std::error_code error; std::filesystem::remove(file,error);}} cleanup{config};
        std::wcout<<L"Packaged-only first creation: "<<config.wstring()<<L"\n";
        const auto first=activate(L"--settings-status",config);
        require(first.exitCode==0,"identity settings-status command failed");
        require(std::filesystem::is_regular_file(config),"packaged identity created virtualized settings invisible to the native process");
        const auto legacy=first.executable.parent_path()/L"settings.ini";
        const bool hasLegacy=std::filesystem::is_regular_file(legacy);
        require(hasLegacy || !std::filesystem::exists(legacy),"activated executable's legacy settings path is invalid");
        const auto original=hasLegacy?bytes(legacy):std::string{};
        require(bytes(config)==original,"packaged first launch did not preserve all legacy bytes, comments, and unknown fields");
        const auto baseline=hasLegacy?Settings::load(legacy):Settings{};
        expectPreferences(Settings::load(config),baseline);
        const auto second=activate(L"--settings-status",config);
        require(second.exitCode==0,"identity readback command failed");
        require(_wcsicmp(second.executable.c_str(),first.executable.c_str())==0,"identity readback activated a different installation");
        require(bytes(config)==original,"identity readback changed saved settings or unknown fields");
        expectPreferences(Settings::load(config),baseline);
        if(hasLegacy) require(bytes(legacy)==original,"identity test changed the bundled legacy configuration");
        std::cout<<"PACKAGED SETTINGS PERSISTENCE PASS: identity-only first creation is physically visible; complete legacy configuration (or empty defaults) remains byte-identical after identity restart.\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"PACKAGED SETTINGS PERSISTENCE FAIL: "<<error.what()<<'\n'; return 1;
    }
}
