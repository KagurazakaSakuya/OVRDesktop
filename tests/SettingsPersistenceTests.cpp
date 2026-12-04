#include "../src/Settings.h"
#include "../src/AdministratorInput.h"
#include <fstream>

namespace {
void require(bool condition,const char* message) {
    if(!condition) throw std::runtime_error(message);
}
std::filesystem::path ownExecutable() {
    return executableDirectory()/L"SettingsPersistenceTests.exe";
}
void child(const wchar_t* mode,const std::filesystem::path& config,const std::filesystem::path& root) {
    const auto exe=ownExecutable();
    auto command=L"\""+exe.wstring()+L"\" "+mode+L" \""+config.wstring()+L"\" \""+root.wstring()+L"\"";
    STARTUPINFOW startup{}; startup.cb=sizeof(startup);
    PROCESS_INFORMATION process{};
    require(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)!=FALSE,"cannot start settings child process");
    CloseHandle(process.hThread);
    const DWORD wait=WaitForSingleObject(process.hProcess,10000);
    if(wait!=WAIT_OBJECT_0) TerminateProcess(process.hProcess,2);
    DWORD code=2;
    GetExitCodeProcess(process.hProcess,&code);
    CloseHandle(process.hProcess);
    require(wait==WAIT_OBJECT_0 && code==0,"settings child process failed");
}
void expectPanel(const std::filesystem::path& config,bool interactionOnly) {
    const auto s=Settings::load(config);
    require(s.languageChoice==4,"language did not survive process restart");
    require(s.fps==90 && s.resolutionHeight==1440 && s.scale==1.75f,"quality did not survive process restart");
    require(s.notifications==false,"notifications did not survive process restart");
    require(s.touchMode==interactionOnly && s.stabilization==interactionOnly,"interaction modes did not survive process restart");
    require(s.deadzonePx==(interactionOnly?20.f:16.f) && s.smoothingMs==(interactionOnly?40.f:32.f),"interaction values did not survive process restart");
    require(s.monitor==2 && s.width==2.3f,"writing preferences lost unrelated capture or screen settings");
    require(GetPrivateProfileIntW(L"extension",L"retained",0,config.c_str())==7,"writing preferences lost an unknown section");
    require(GetPrivateProfileIntW(L"input",L"administrator_opt_in",0,config.c_str())==1,"writing panel lost explicit administrator preference");
}
int runChild(std::wstring_view mode,const std::filesystem::path& config,const std::filesystem::path& root) {
    if(mode==L"--save") {
        auto s=Settings::load(config);
        s.languageChoice=4; s.fps=90; s.resolutionHeight=1440; s.scale=1.75f;
        s.notifications=false; s.touchMode=false; s.stabilization=false; s.deadzonePx=16; s.smoothingMs=32;
        require(s.savePanel(config),"cannot persist complete panel");
        // Force immediate process exit so success cannot depend on C++ cleanup.
        ExitProcess(0);
    }
    if(mode==L"--verify") { expectPanel(config,false); return 0; }
    if(mode==L"--interaction") {
        auto s=Settings::load(config);
        s.languageChoice=1; s.fps=10; s.resolutionHeight=720; s.scale=.5f; s.notifications=true;
        s.touchMode=true; s.stabilization=true; s.deadzonePx=20; s.smoothingMs=40;
        require(s.saveInteraction(config),"cannot persist interaction settings");
        ExitProcess(0);
    }
    if(mode==L"--verify-interaction") { expectPanel(config,true); return 0; }
    if(mode==L"--administrator") {
        AdministratorInput administrator(root,config);
        administrator.requestEnabled(false);
        ExitProcess(0);
    }
    if(mode==L"--verify-administrator") {
        require(GetPrivateProfileIntW(L"input",L"administrator_helper",1,config.c_str())==0,"administrator helper was not saved in explicit configuration");
        require(GetPrivateProfileIntW(L"input",L"administrator_opt_in",1,config.c_str())==0,"administrator opt-in was not saved in explicit configuration");
        require(GetPrivateProfileIntW(L"input",L"administrator_helper",0,(root/L"settings.ini").c_str())==1,"administrator configuration path overwrote bundled defaults");
        require(Settings::load(config).languageChoice==4,"administrator persistence lost a panel setting");
        return 0;
    }
    if(mode==L"--save-automatic") {
        auto settings=Settings::load(config);
        settings.fps=0; settings.headsetRefreshHz=119.88f;
        require(settings.savePanel(config),"cannot persist automatic refresh preference");
        ExitProcess(0);
    }
    if(mode==L"--verify-automatic") {
        const auto settings=Settings::load(config);
        require(settings.fps==0 && settings.headsetRefreshHz==0 && settings.effectiveFps()==60.f,
            "automatic refresh preference did not survive restart independently of runtime detection");
        require(settings.languageChoice==4 && settings.resolutionHeight==1440 && settings.deadzonePx==20.f,
            "automatic refresh persistence lost unrelated preferences");
        return 0;
    }
    throw std::runtime_error("unknown settings child mode");
}
}

int wmain(int argc,wchar_t** argv) {
    try {
        if(argc==4) return runChild(argv[1],argv[2],argv[3]);
        require(argc==1,"unexpected settings test arguments");
        const auto fixture=std::filesystem::temp_directory_path()/(L"ovrdesktop-persistence-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        std::filesystem::create_directories(fixture/L"portable");
        struct Cleanup {
            std::filesystem::path directory;
            ~Cleanup() {std::error_code ignored; std::filesystem::remove_all(directory,ignored);}
        } cleanup{fixture};
        const auto config=fixture/L"preferences.ini",root=fixture/L"portable";
        {std::ofstream seed(config); seed<<"[capture]\nmonitor=2\n[screen]\nwidth_m=2.3\n[input]\nadministrator_helper=1\nadministrator_opt_in=1\n[extension]\nretained=7\n";}
        {std::ofstream seed(root/L"settings.ini"); seed<<"[input]\nadministrator_helper=1\nadministrator_opt_in=1\n";}
        child(L"--save",config,root);
        child(L"--verify",config,root);
        child(L"--interaction",config,root);
        child(L"--verify-interaction",config,root);
        child(L"--administrator",config,root);
        child(L"--verify-administrator",config,root);
        child(L"--save-automatic",config,root);
        child(L"--verify-automatic",config,root);
        std::cout<<"SETTINGS PERSISTENCE PASS: fresh-process reads after immediate exit, automatic/manual refresh, complete panel fields, input-only writes, unknown keys, and explicit administrator configuration.\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"SETTINGS PERSISTENCE FAIL: "<<error.what()<<'\n'; return 1;
    }
}
