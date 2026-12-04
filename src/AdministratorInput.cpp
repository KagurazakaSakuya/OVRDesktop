#include "Common.h"
#include "AdministratorInput.h"
#include "MouseInput.h"
#include "PhysicalInput.h"
#include <shellapi.h>
#include <sddl.h>
#include <shlobj.h>
#include <taskschd.h>
#include <comdef.h>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"taskschd.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"oleaut32.lib")
#pragma comment(lib,"comsuppw.lib")

namespace {
constexpr wchar_t EnableEvent[]=L"Local\\OVRDesktop.AdministratorInput.Enable";
constexpr wchar_t DisableEvent[]=L"Local\\OVRDesktop.AdministratorInput.Disable";
constexpr DWORD Magic=0x4f565249;
// Version 3 requires physical-input-aware release cleanup. A version-2 installed
// helper could release a real mouse button/modifier when the overlay disconnects.
constexpr DWORD ProtocolVersion=3;
struct Request { DWORD magic=Magic,count=0; INPUT inputs[32]{}; };
struct Response { DWORD magic=Magic,sent=0; };
class Handle {
public:
    HANDLE value=nullptr;
    explicit Handle(HANDLE h=nullptr):value(h) {}
    ~Handle(){reset();}
    void reset(HANDLE h=nullptr){if(value && value!=INVALID_HANDLE_VALUE) CloseHandle(value); value=h;}
    operator HANDLE() const {return value;}
    explicit operator bool() const {return value && value!=INVALID_HANDLE_VALUE;}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
};
std::wstring executablePath(HANDLE process=GetCurrentProcess()) {
    wchar_t path[32768]{}; DWORD length=DWORD(std::size(path));
    if(!QueryFullProcessImageNameW(process,0,path,&length)) return {};
    return std::wstring(path,length);
}
bool isElevated(HANDLE process=GetCurrentProcess()) {
    Handle token; if(!OpenProcessToken(process,TOKEN_QUERY,&token.value)) return false;
    TOKEN_ELEVATION elevation{}; DWORD needed=0;
    return GetTokenInformation(token,TokenElevation,&elevation,sizeof(elevation),&needed) && elevation.TokenIsElevated;
}
std::wstring pipeName(DWORD parent,const std::wstring& nonce) {
    if(nonce.size()!=32 || nonce.find_first_not_of(L"0123456789abcdef")!=std::wstring::npos) return {};
    return L"\\\\.\\pipe\\OVRDesktop.Input."+std::to_wstring(parent)+L"."+nonce;
}
std::wstring nonce() {
    std::random_device random; std::wstring result;
    for(int i=0;i<32;++i) result+=L"0123456789abcdef"[random()&15];
    return result;
}
std::wstring userSid(HANDLE process=GetCurrentProcess()) {
    Handle token; if(!OpenProcessToken(process,TOKEN_QUERY,&token.value)) throw std::runtime_error("Cannot query input pipe owner");
    DWORD size=0; GetTokenInformation(token,TokenUser,nullptr,0,&size);
    std::vector<unsigned char> buffer(size);
    if(!GetTokenInformation(token,TokenUser,buffer.data(),size,&size)) throw std::runtime_error("Cannot read input pipe owner");
    wchar_t* sid=nullptr;
    if(!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid,&sid)) throw std::runtime_error("Cannot format input pipe owner");
    std::wstring result(sid); LocalFree(sid); return result;
}
bool valid(const Request& request) {
    if(request.magic!=Magic || request.count>std::size(request.inputs)) return false;
    for(DWORD i=0;i<request.count;++i) {
        const auto& input=request.inputs[i];
        if(input.type!=INPUT_MOUSE && input.type!=INPUT_KEYBOARD) return false;
    }
    return true;
}
// Locally bounded pipe requests: never wait on a stalled helper every VR frame.
bool finishTimedOutTransfer(HANDLE pipe,OVERLAPPED& operation,DWORD size) {
    CancelIoEx(pipe,&operation);
    DWORD done=0;
    // Completion can win the race after the wait expires but before cancel.
    // Drain either outcome before the stack OVERLAPPED disappears.
    return GetOverlappedResult(pipe,&operation,&done,TRUE) && done==size;
}
bool transfer(HANDLE pipe,HANDLE event,void* data,DWORD size,bool writing,DWORD timeout=25) {
    ResetEvent(event); OVERLAPPED operation{}; operation.hEvent=event;
    DWORD done=0;
    BOOL ok=writing?WriteFile(pipe,data,size,&done,&operation):ReadFile(pipe,data,size,&done,&operation);
    if(!ok) {
        if(GetLastError()!=ERROR_IO_PENDING) return false;
        if(WaitForSingleObject(event,timeout)!=WAIT_OBJECT_0) {
            return finishTimedOutTransfer(pipe,operation,size);
        }
        if(!GetOverlappedResult(pipe,&operation,&done,FALSE)) return false;
    }
    return done==size;
}
class PipeConnection {
    HANDLE pipe_;
    OVERLAPPED operation_{};
    bool pending_=false,connected_=false;
public:
    PipeConnection(HANDLE pipe,HANDLE event):pipe_(pipe) { operation_.hEvent=event; }
    PipeConnection(const PipeConnection&)=delete;
    PipeConnection& operator=(const PipeConnection&)=delete;
    bool begin() {
        ResetEvent(operation_.hEvent);
        connected_=ConnectNamedPipe(pipe_,&operation_)!=FALSE;
        if(connected_) return true;
        const auto error=GetLastError();
        if(error==ERROR_PIPE_CONNECTED) { connected_=true; return true; }
        pending_=error==ERROR_IO_PENDING;
        return pending_;
    }
    void cancel() {
        if(!pending_) return;
        CancelIoEx(pipe_,&operation_);
        DWORD bytes=0;
        GetOverlappedResult(pipe_,&operation_,&bytes,TRUE);
        pending_=false;
    }
    bool finish(DWORD timeout) {
        if(!pending_) return connected_;
        if(WaitForSingleObject(operation_.hEvent,timeout)!=WAIT_OBJECT_0) { cancel(); return false; }
        DWORD bytes=0;
        connected_=GetOverlappedResult(pipe_,&operation_,&bytes,FALSE)!=FALSE;
        pending_=false;
        return connected_;
    }
    // Task Scheduler/COM launch can throw while ConnectNamedPipe is outstanding.
    // Drain cancellation before its stack OVERLAPPED storage is destroyed.
    ~PipeConnection() { cancel(); }
};
struct HeldInput {
    std::vector<INPUT> keys;
    DWORD mouseUps=0;
    const PhysicalInput* physical=nullptr;
    explicit HeldInput(const PhysicalInput* observer=nullptr):physical(observer) {}
    void observe(const Request& request,UINT sent) {
        for(UINT i=0;i<std::min(sent,UINT(request.count));++i) {
            auto input=request.inputs[i];
            if(input.type==INPUT_MOUSE) {
                auto flags=input.mi.dwFlags;
                if(flags&MOUSEEVENTF_LEFTDOWN) mouseUps|=MOUSEEVENTF_LEFTUP;
                if(flags&MOUSEEVENTF_RIGHTDOWN) mouseUps|=MOUSEEVENTF_RIGHTUP;
                if(flags&MOUSEEVENTF_LEFTUP) mouseUps&=~MOUSEEVENTF_LEFTUP;
                if(flags&MOUSEEVENTF_RIGHTUP) mouseUps&=~MOUSEEVENTF_RIGHTUP;
            } else {
                auto found=std::find_if(keys.begin(),keys.end(),[&](const INPUT& key){return key.ki.wVk==input.ki.wVk && key.ki.wScan==input.ki.wScan;});
                if(input.ki.dwFlags&KEYEVENTF_KEYUP) {if(found!=keys.end()) keys.erase(found);}
                else if(found==keys.end()) keys.push_back(input);
            }
        }
    }
    std::vector<INPUT> releases(const std::function<bool(unsigned)>& physicallyHeld) const {
        auto result=keys;
        result.erase(std::remove_if(result.begin(),result.end(),[&](const INPUT& key) {
            return physicallyHeld(key.ki.wVk);
        }),result.end());
        for(auto& key:result) {
            key.ki.dwFlags|=KEYEVENTF_KEYUP;
            if(!key.ki.dwExtraInfo) key.ki.dwExtraInfo=PhysicalInputOwnEventTag;
        }
        DWORD flags=mouseUps;
        if(physicallyHeld(VK_LBUTTON)) flags&=~MOUSEEVENTF_LEFTUP;
        if(physicallyHeld(VK_RBUTTON)) flags&=~MOUSEEVENTF_RIGHTUP;
        if(flags) {INPUT mouse{}; mouse.type=INPUT_MOUSE; mouse.mi.dwFlags=flags; mouse.mi.dwExtraInfo=PhysicalInputOwnEventTag; result.push_back(mouse);}
        return result;
    }
    ~HeldInput() {
        // Release our inputs when the parent/pipe closes, but leave a physical
        // press alone: its real release will clear the shared Windows state.
        const auto physicallyHeld=[&](unsigned key) { return physical && physical->keyHeld(key); };
        auto events=releases(physicallyHeld);
        if(!events.empty()) SendInput(UINT(events.size()),events.data(),sizeof(INPUT));
    }
};
class Apartment {
    HRESULT status_=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
public:
    Apartment(){if(FAILED(status_) && status_!=RPC_E_CHANGED_MODE) throw std::runtime_error("Cannot initialize administrator task COM");}
    ~Apartment(){if(SUCCEEDED(status_)) CoUninitialize();}
};
ComPtr<ITaskFolder> taskFolder() {
    ComPtr<ITaskService> service;
    check(CoCreateInstance(CLSID_TaskScheduler,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&service)),"Create administrator task service");
    check(service->Connect(_variant_t(),_variant_t(),_variant_t(),_variant_t()),"Connect administrator task service");
    ComPtr<ITaskFolder> folder; check(service->GetFolder(_bstr_t(L"\\"),&folder),"Open administrator task folder"); return folder;
}
std::wstring taskName() {return L"OVRDesktop-AdministratorInput-"+userSid();}
std::filesystem::path helperDirectory() {
    wchar_t* folder=nullptr; check(SHGetKnownFolderPath(FOLDERID_ProgramFiles,0,nullptr,&folder),"Locate protected helper directory");
    std::filesystem::path result=std::filesystem::path(folder)/L"OVRDesktop"/L"AdministratorInput"/userSid(); CoTaskMemFree(folder); return result;
}
void installInputTask(HANDLE parent) {
    // A split-token administrator can authorize its own helper once. Never
    // register a persistent task for a different user supplied through UAC.
    if(userSid(parent)!=userSid()) throw std::runtime_error("Administrator input needs authorization by the current account");
    Apartment apartment;
    const auto directory=helperDirectory(); std::filesystem::create_directories(directory);
    PSECURITY_DESCRIPTOR security=nullptr;
    auto acl=L"O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;GRGX;;;"+userSid()+L")";
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(),SDDL_REVISION_1,&security,nullptr)) throw std::runtime_error("Cannot protect installed helper");
    bool secured=SetFileSecurityW(directory.c_str(),OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,security)!=FALSE;
    LocalFree(security); if(!secured) throw std::runtime_error("Cannot secure installed input helper");
    auto source=std::filesystem::path(executablePath());
    auto version=std::filesystem::last_write_time(source).time_since_epoch().count();
    auto installed=directory/(L"InputHelper-"+std::to_wstring(version)+L".exe");
    std::filesystem::copy_file(source,installed,std::filesystem::copy_options::overwrite_existing);
    auto dll=directory/L"openvr_api.dll";
    if(!std::filesystem::exists(dll)) std::filesystem::copy_file(source.parent_path()/L"openvr_api.dll",dll);
    PSECURITY_DESCRIPTOR fileSecurity=nullptr;
    auto fileAcl=L"O:BAG:BAD:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;GRGX;;;"+userSid()+L")";
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(fileAcl.c_str(),SDDL_REVISION_1,&fileSecurity,nullptr)) throw std::runtime_error("Cannot protect input helper files");
    bool filesSecured=SetFileSecurityW(installed.c_str(),OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,fileSecurity)!=FALSE &&
        SetFileSecurityW(dll.c_str(),OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,fileSecurity)!=FALSE;
    LocalFree(fileSecurity); if(!filesSecured) throw std::runtime_error("Cannot secure installed helper files");
    // Keep the permitted parent path in protected machine storage, not in a
    // user-writable shortcut, script or task argument.
    auto registry=L"Software\\OVRDesktop\\AdministratorInput\\"+userSid(); HKEY key=nullptr;
    if(RegCreateKeyExW(HKEY_LOCAL_MACHINE,registry.c_str(),0,nullptr,0,KEY_WRITE,nullptr,&key,nullptr)!=ERROR_SUCCESS) throw std::runtime_error("Cannot store helper parent");
    auto parentPath=executablePath(parent);
    LONG saved=RegSetValueExW(key,L"ParentExecutable",0,REG_SZ,reinterpret_cast<const BYTE*>(parentPath.c_str()),DWORD((parentPath.size()+1)*sizeof(wchar_t)));
    RegCloseKey(key); if(saved!=ERROR_SUCCESS) throw std::runtime_error("Cannot save helper parent");
    ComPtr<ITaskService> service; check(CoCreateInstance(CLSID_TaskScheduler,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&service)),"Create input task service");
    check(service->Connect(_variant_t(),_variant_t(),_variant_t(),_variant_t()),"Connect input task service");
    ComPtr<ITaskDefinition> definition; check(service->NewTask(0,&definition),"Create input task definition");
    ComPtr<IPrincipal> principal; check(definition->get_Principal(&principal),"Read input task principal");
    check(principal->put_UserId(_bstr_t(userSid().c_str())),"Set input task owner");
    check(principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN),"Set interactive input task");
    check(principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST),"Set input task integrity");
    ComPtr<ITaskSettings> settings; check(definition->get_Settings(&settings),"Read input task settings");
    check(settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE),"Allow battery input task");
    check(settings->put_StopIfGoingOnBatteries(VARIANT_FALSE),"Keep battery input task");
    check(settings->put_ExecutionTimeLimit(_bstr_t(L"PT0S")),"Set input task lifetime");
    check(settings->put_MultipleInstances(TASK_INSTANCES_PARALLEL),"Set input task instance policy");
    check(settings->put_AllowDemandStart(VARIANT_TRUE),"Allow explicit input task start");
    ComPtr<IActionCollection> actions; check(definition->get_Actions(&actions),"Read input task actions");
    ComPtr<IAction> action; check(actions->Create(TASK_ACTION_EXEC,&action),"Create input task action");
    ComPtr<IExecAction> execute; check(action.As(&execute),"Read input task executable");
    check(execute->put_Path(_bstr_t(installed.c_str())),"Set protected helper path");
    check(execute->put_Arguments(_bstr_t(L"--input-helper $(Arg0) $(Arg1)")),"Set input task protocol arguments");
    check(execute->put_WorkingDirectory(_bstr_t(directory.c_str())),"Set protected helper working directory");
    // The user may read/run this task, but cannot replace its elevated action.
    auto taskAcl=L"O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGX;;;"+userSid()+L")";
    ComPtr<IRegisteredTask> task; auto folder=taskFolder();
    check(folder->RegisterTaskDefinition(_bstr_t(taskName().c_str()),definition.Get(),TASK_CREATE_OR_UPDATE,
        _variant_t(userSid().c_str()),_variant_t(),TASK_LOGON_INTERACTIVE_TOKEN,_variant_t(taskAcl.c_str()),&task),"Register authorized administrator input task");
}
bool runTaskArguments(IRegisteredTask* task,DWORD parent,const std::wstring& secret) {
    _variant_t arguments; arguments.vt=VT_ARRAY|VT_BSTR;
    arguments.parray=SafeArrayCreateVector(VT_BSTR,0,2);
    if(!arguments.parray) return false;
    LONG index=0; _bstr_t parentText(std::to_wstring(parent).c_str()),token(secret.c_str());
    check(SafeArrayPutElement(arguments.parray,&index,parentText.GetBSTR()),"Set helper parent argument");
    index=1; check(SafeArrayPutElement(arguments.parray,&index,token.GetBSTR()),"Set helper endpoint argument");
    ComPtr<IRunningTask> running; check(task->Run(arguments,&running),"Start authorized input task"); return true;
}
bool startFixtureTask(DWORD parent,const std::wstring& secret,std::wstring& taskId) {
    Apartment apartment; auto folder=taskFolder();
    ComPtr<ITaskService> service; check(CoCreateInstance(CLSID_TaskScheduler,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&service)),"Create fixture task service");
    check(service->Connect(_variant_t(),_variant_t(),_variant_t(),_variant_t()),"Connect fixture task service");
    ComPtr<ITaskDefinition> definition; check(service->NewTask(0,&definition),"Create fixture task");
    ComPtr<IPrincipal> principal; check(definition->get_Principal(&principal),"Read fixture principal");
    check(principal->put_UserId(_bstr_t(userSid().c_str())),"Set fixture user");
    check(principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN),"Set fixture logon");
    check(principal->put_RunLevel(TASK_RUNLEVEL_LUA),"Keep fixture unelevated");
    ComPtr<ITaskSettings> settings; check(definition->get_Settings(&settings),"Read fixture settings");
    check(settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE),"Allow fixture on battery");
    check(settings->put_StopIfGoingOnBatteries(VARIANT_FALSE),"Keep fixture on battery");
    ComPtr<IActionCollection> actions; check(definition->get_Actions(&actions),"Read fixture actions");
    ComPtr<IAction> action; check(actions->Create(TASK_ACTION_EXEC,&action),"Create fixture action");
    ComPtr<IExecAction> execute; check(action.As(&execute),"Read fixture executable");
    check(execute->put_Path(_bstr_t(executablePath().c_str())),"Set fixture path");
    check(execute->put_Arguments(_bstr_t(L"--input-helper-fixture $(Arg0) $(Arg1)")),"Set fixture arguments");
    taskId=L"OVRDesktop-InputFixture-"+std::to_wstring(parent);
    ComPtr<IRegisteredTask> task;
    check(folder->RegisterTaskDefinition(_bstr_t(taskId.c_str()),definition.Get(),TASK_CREATE_OR_UPDATE,
        _variant_t(userSid().c_str()),_variant_t(),TASK_LOGON_INTERACTIVE_TOKEN,_variant_t(),&task),"Register unelevated fixture task");
    return runTaskArguments(task.Get(),parent,secret);
}
bool startInputTask(DWORD parent,const std::wstring& secret,std::wstring& expectedPath) {
    try {
        Apartment apartment; auto folder=taskFolder(); ComPtr<IRegisteredTask> task;
        if(FAILED(folder->GetTask(_bstr_t(taskName().c_str()),&task))) return false;
        ComPtr<ITaskDefinition> definition; check(task->get_Definition(&definition),"Read authorized input task");
        ComPtr<IActionCollection> actions; check(definition->get_Actions(&actions),"Read authorized input action");
        ComPtr<IAction> action; check(actions->get_Item(1,&action),"Read authorized helper action");
        ComPtr<IExecAction> execute; check(action.As(&execute),"Read authorized helper path");
        BSTR path=nullptr; check(execute->get_Path(&path),"Get authorized helper path");
        expectedPath=path?path:L""; SysFreeString(path);
        const auto directory=helperDirectory().wstring()+L"\\";
        if(expectedPath.size()<=directory.size() || _wcsnicmp(expectedPath.c_str(),directory.c_str(),directory.size())!=0) return false;
        auto registry=L"Software\\OVRDesktop\\AdministratorInput\\"+userSid(); wchar_t allowed[32768]{}; DWORD bytes=sizeof(allowed);
        if(RegGetValueW(HKEY_LOCAL_MACHINE,registry.c_str(),L"ParentExecutable",RRF_RT_REG_SZ,nullptr,allowed,&bytes)!=ERROR_SUCCESS ||
           _wcsicmp(allowed,executablePath().c_str())!=0) return false;
        return runTaskArguments(task.Get(),parent,secret);
    } catch(...) {return false;}
}
bool allowedParent(HANDLE parent,bool fixture) {
    const auto path=executablePath(parent);
    if(fixture) return _wcsicmp(path.c_str(),executablePath().c_str())==0;
    if(_wcsicmp(path.c_str(),executablePath().c_str())==0) {
        installInputTask(parent); return true; // Initial explicitly authorized run.
    }
    if(userSid(parent)!=userSid()) return false;
    auto registry=L"Software\\OVRDesktop\\AdministratorInput\\"+userSid(); wchar_t allowed[32768]{}; DWORD bytes=sizeof(allowed);
    return RegGetValueW(HKEY_LOCAL_MACHINE,registry.c_str(),L"ParentExecutable",RRF_RT_REG_SZ,nullptr,allowed,&bytes)==ERROR_SUCCESS &&
        _wcsicmp(allowed,path.c_str())==0;
}
class Channel {
    Handle pipe_,event_{CreateEventW(nullptr,TRUE,FALSE,nullptr)},child_;
    std::mutex mutex_;
    bool reportedDelivery_=false,rejected_=false;
    std::wstring fixtureTask_;
public:
    bool start(bool fixture=false,bool scheduledFixture=false,bool forceInstall=false,bool allowElevation=false) {
        std::unique_lock<std::mutex> lock(mutex_);
        if(pipe_) return true;
        auto secret=nonce(); auto name=pipeName(GetCurrentProcessId(),secret);
        PSECURITY_DESCRIPTOR descriptor=nullptr;
        auto acl=L"D:P(A;;GA;;;SY)(A;;GA;;;"+userSid()+L")";
        if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(),SDDL_REVISION_1,&descriptor,nullptr)) return false;
        SECURITY_ATTRIBUTES attributes{sizeof(attributes),descriptor,FALSE};
        pipe_.reset(CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,sizeof(Request),sizeof(Request),0,&attributes));
        LocalFree(descriptor);
        if(!pipe_ || !event_) {stopLocked(); return false;}
        PipeConnection connection(pipe_,event_);
        if(!connection.begin()) {stopLocked(); return false;}
        const auto path=executablePath();
        auto arguments=std::wstring(fixture?L"--input-helper-fixture ":L"--input-helper ")+std::to_wstring(GetCurrentProcessId())+L" "+secret;
        std::wstring expectedPath=path;
        bool launched=false;
        if(fixture && scheduledFixture) {
            launched=startFixtureTask(GetCurrentProcessId(),secret,fixtureTask_);
        } else if(fixture) {
            auto command=L"\""+path+L"\" "+arguments; STARTUPINFOW startup{}; startup.cb=sizeof(startup); PROCESS_INFORMATION process{};
            launched=CreateProcessW(path.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)!=FALSE;
            if(launched) {child_.reset(process.hProcess); CloseHandle(process.hThread);}
        } else if(!forceInstall && startInputTask(GetCurrentProcessId(),secret,expectedPath)) {
            launched=true;
        } else if(allowElevation) {
            expectedPath=path;
            SHELLEXECUTEINFOW execute{}; execute.cbSize=sizeof(execute);
            execute.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC; execute.lpVerb=L"runas";
            execute.lpFile=path.c_str(); execute.lpParameters=arguments.c_str(); execute.nShow=SW_HIDE;
            launched=ShellExecuteExW(&execute)!=FALSE;
            if(launched) child_.reset(execute.hProcess);
        }
        bool connected=launched && connection.finish(10000);
        if(!connected) {connection.cancel(); stopLocked(); return false;}
        ULONG client=0;
        if(!GetNamedPipeClientProcessId(pipe_,&client)) {stopLocked(); return false;}
        Handle connectedChild(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,client));
        if(!connectedChild || (child_ && client!=GetProcessId(child_)) ||
           _wcsicmp(executablePath(connectedChild).c_str(),expectedPath.c_str())!=0 || (!fixture && !isElevated(connectedChild))) {stopLocked(); return false;}
        if(!child_) {child_.reset(connectedChild.value); connectedChild.value=nullptr;}
        Response ready;
        if(!transfer(pipe_,event_,&ready,sizeof(ready),false,45000) || ready.magic!=Magic) {stopLocked(); return false;}
        if(ready.sent!=ProtocolVersion) {
            stopLocked();
            if(!fixture && !forceInstall && allowElevation) {lock.unlock(); return start(false,false,true,true);} // Repair only after an explicit settings action.
            return false;
        }
        return true;
    }
    UINT send(UINT count,INPUT* inputs,int size) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(size!=sizeof(INPUT) || !inputs || count==0 || count>32) return 0;
        // An authenticated elevated channel owns the whole input sequence.
        // Native insertion counts are not a receipt from the target window;
        // never use an unelevated attempt to decide whether to route a click.
        if(!pipe_) return SendInput(count,inputs,size);
        Request request; request.count=count; std::copy_n(inputs,count,request.inputs);
        Response response;
        bool written=transfer(pipe_,event_,&request,sizeof(request),true);
        // SendInput and the helper's thread scheduling can briefly take longer
        // than a frame. Keep the write bounded, allow its receipt 100 ms.
        bool read=written && transfer(pipe_,event_,&response,sizeof(response),false,100);
        if(!read || response.magic!=Magic || response.sent>count) {
            DWORD error=GetLastError(),pid=childPid();
            stopLocked();
            std::cerr << "Administrator input helper disconnected: phase=" << (!written?"write":(!read?"read":"response"))
                << ", error=" << error << ", helper=" << pid << "; native input remains available.\n";
            return 0;
        }
        if(!reportedDelivery_ && response.sent) {
            std::cout << "Administrator input route active: helper=" << childPid() << ", accepted=" << response.sent << '/' << count << ".\n";
            reportedDelivery_=true;
        }
        if(response.sent!=count && !rejected_) std::cerr << "Administrator helper could not insert complete input: accepted=" << response.sent << '/' << count << ".\n";
        if(response.sent==count && rejected_) std::cout << "Administrator helper input insertion recovered.\n";
        rejected_=response.sent!=count;
        return response.sent;
    }
    bool available() {std::lock_guard<std::mutex> lock(mutex_); return pipe_ && child_ && WaitForSingleObject(child_,0)==WAIT_TIMEOUT;}
    DWORD childPid() const {return child_?GetProcessId(child_):0;}
    void stopLocked() {
        pipe_.reset(); child_.reset();
        reportedDelivery_=false; rejected_=false;
        if(!fixtureTask_.empty()) {
            try {Apartment apartment; taskFolder()->DeleteTask(_bstr_t(fixtureTask_.c_str()),0);} catch(...) {}
            fixtureTask_.clear();
        }
    }
    void stop() {std::lock_guard<std::mutex> lock(mutex_); stopLocked();}
    ~Channel(){stop();}
};
// Retain the active channel across an input call while an asynchronous settings
// action replaces it. A channel being authorized is never on the input path.
std::shared_ptr<Channel> current;
bool administratorOptedIn(const std::filesystem::path& config) {
    return GetPrivateProfileIntW(L"input",L"administrator_opt_in",0,config.c_str())!=0 &&
        GetPrivateProfileIntW(L"input",L"administrator_helper",0,config.c_str())!=0;
}
struct AuthorizationJob {
    std::atomic<bool> done{false},canceled{false};
    std::shared_ptr<Channel> result;
    bool remember=false;
};
// Serialize authorization attempts while preserving the latest explicit setting.
// A canceled Windows consent dialog may still be open; never overlap it with a
// second attempt, and never turn a remembered startup into a consent request.
class AuthorizationRequests {
    std::shared_ptr<AuthorizationJob> job_;
    bool restart_=false;
public:
    struct Begin { std::shared_ptr<AuthorizationJob> launch; bool queued=false; };
    struct Completed { std::shared_ptr<AuthorizationJob> job; bool restart=false; };
    Begin begin(bool allowElevation) {
        if(job_) {
            if(job_->canceled.load() && allowElevation) { restart_=true; return {{},true}; }
            return {};
        }
        job_=std::make_shared<AuthorizationJob>(); job_->remember=allowElevation;
        return {job_,false};
    }
    void cancel() {
        restart_=false;
        if(job_) job_->canceled.store(true);
    }
    Completed takeCompleted() {
        if(!job_ || !job_->done.load(std::memory_order_acquire)) return {};
        Completed result{std::move(job_),restart_}; restart_=false;
        return result;
    }
};
}

UINT sendDesktopInput(UINT count,INPUT* inputs,int size) {
    if(size!=sizeof(INPUT) || !inputs || !count || count>32) return 0;
    // Preserve explicit diagnostic tags; normal overlay and helper events use
    // one marker so they cannot be mistaken for new physical activity.
    for(UINT i=0;i<count;++i) {
        if(inputs[i].type==INPUT_MOUSE && !inputs[i].mi.dwExtraInfo) inputs[i].mi.dwExtraInfo=PhysicalInputOwnEventTag;
        if(inputs[i].type==INPUT_KEYBOARD && !inputs[i].ki.dwExtraInfo) inputs[i].ki.dwExtraInfo=PhysicalInputOwnEventTag;
    }
    if(auto channel=std::atomic_load(&current)) return channel->send(count,inputs,size);
    return SendInput(count,inputs,size);
}
struct AdministratorInput::Impl {
    std::shared_ptr<Channel> channel;
    std::filesystem::path config;
    bool startup=false;
    AdministratorInputState state=AdministratorInputState::Disabled;
    AuthorizationRequests requests;
    Handle enable{CreateEventW(nullptr,FALSE,FALSE,EnableEvent)},disable{CreateEventW(nullptr,FALSE,FALSE,DisableEvent)};
    explicit Impl(const std::filesystem::path& root,const std::filesystem::path& configuration)
        :config(configuration.empty()?root/L"settings.ini":configuration) {
        // Older releases shipped administrator_helper=1 by default; that value
        // alone is not explicit consent to keep requesting elevation.
        startup=administratorOptedIn(config);
    }
    bool save(bool enabled) {
        const bool saved=WritePrivateProfileStringW(L"input",L"administrator_helper",enabled?L"1":L"0",config.c_str()) &&
            WritePrivateProfileStringW(L"input",L"administrator_opt_in",enabled?L"1":L"0",config.c_str());
        if(saved) WritePrivateProfileStringW(nullptr,nullptr,nullptr,config.c_str());
        if(!saved) std::cerr << "Cannot save administrator input preference.\n";
        return saved;
    }
    void publish(std::shared_ptr<Channel> connected) {
        std::atomic_store(&current,connected);
        if(channel && channel!=connected) channel->stop(); // Helper releases held input when its pipe closes.
        channel=std::move(connected);
        state=channel?AdministratorInputState::Enabled:AdministratorInputState::NeedsAuthorization;
        if(channel) std::cout << "Administrator input helper ready. Mouse, wheel and keyboard input use the authorized elevated helper.\n";
    }
    void begin(bool allowElevation) {
        if(channel && channel->available()) return;
        const auto next=requests.begin(allowElevation);
        if(next.queued) state=AdministratorInputState::Starting;
        if(!next.launch) return;
        state=AdministratorInputState::Starting;
        const auto work=next.launch;
        // Windows owns the consent dialog. Keep both the VR loop and desktop
        // message thread responsive while the user decides. The detached job
        // owns all its state, so application shutdown never waits for consent.
        std::thread([work,allowElevation] {
            try {
                auto candidate=std::make_shared<Channel>();
                if(candidate->start(false,false,false,allowElevation) && !work->canceled.load()) work->result=std::move(candidate);
            } catch(const std::exception& error) { std::cerr << "Administrator input authorization failed: " << error.what() << '\n'; }
            work->done.store(true,std::memory_order_release);
        }).detach();
    }
    void disableNow(bool remember) {
        startup=false;
        // Keep the canceled job until its Windows consent operation completes.
        // Disable also removes any newer Enable waiting behind that dialog.
        requests.cancel();
        publish({}); state=AdministratorInputState::Disabled;
        if(remember) save(false);
    }
    ~Impl(){disableNow(false);}
};
AdministratorInput::AdministratorInput(const std::filesystem::path& root,const std::filesystem::path& configuration)
    :impl_(std::make_unique<Impl>(root,configuration)) {}
AdministratorInput::~AdministratorInput()=default;
void AdministratorInput::initialize() {
    impl_->startup=false;
    auto candidate=std::make_shared<Channel>();
    impl_->publish(candidate->start(false,false,false,true)?candidate:nullptr);
}
bool AdministratorInput::available() const {return impl_->channel && impl_->channel->available();}
AdministratorInputState AdministratorInput::state() const {return impl_->state;}
void AdministratorInput::requestEnabled(bool enabled) {
    impl_->startup=false;
    if(enabled) impl_->begin(true); else impl_->disableNow(true);
}
void AdministratorInput::poll() {
    if(impl_->startup) {impl_->startup=false; impl_->begin(false);}
    if(WaitForSingleObject(impl_->enable,0)==WAIT_OBJECT_0) requestEnabled(true);
    if(WaitForSingleObject(impl_->disable,0)==WAIT_OBJECT_0) requestEnabled(false);
    const auto completed=impl_->requests.takeCompleted();
    if(const auto& finished=completed.job) {
        if(!finished->canceled.load()) {
            impl_->publish(finished->result);
            if(finished->remember && finished->result) impl_->save(true);
        } else {
            finished->result.reset(); // Disconnect the old helper before retrying.
            if(completed.restart) impl_->begin(true);
        }
    }
    if(impl_->state==AdministratorInputState::Enabled && !available()) {
        impl_->publish({});
        if(administratorOptedIn(impl_->config)) {
            std::cerr << "Administrator input helper disconnected; reconnecting the saved authorization once.\n";
            // Reuse only the already-authorized task. This never requests UAC,
            // reinstalls authorization, or replays the uncertain input batch.
            // A failed job publishes NeedsAuthorization, so later polls cannot
            // repeatedly launch helpers until a connection succeeds again.
            impl_->begin(false);
        } else std::cerr << "Administrator input helper is unavailable; authorize it again from Settings.\n";
    }
}
int runInputHelper(DWORD parent,const std::wstring& secret,bool fixture) {
    if(!fixture && !isElevated()) return 2;
    Handle owner(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,parent));
    auto path=executablePath(owner);
    if(!owner || path.empty()) return 3;
    auto name=pipeName(parent,secret); if(name.empty()) return 4;
    Handle pipe(CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr));
    if(!pipe) return 5;
    ULONG server=0;
    if(!GetNamedPipeServerProcessId(pipe,&server) || server!=parent) return 6;
    if(!allowedParent(owner,fixture)) return 3;
    DWORD mode=PIPE_READMODE_MESSAGE; if(!SetNamedPipeHandleState(pipe,&mode,nullptr,nullptr)) return 7;
    // Observe only after authenticating the parent, and before acknowledging
    // readiness so no injected press can precede the observer's initial state.
    // Declaration order keeps the observer alive through HeldInput cleanup.
    std::unique_ptr<PhysicalInput> physical;
    if(!fixture) physical=std::make_unique<PhysicalInput>();
    HeldInput held(physical.get());
    Response ready; ready.sent=ProtocolVersion; DWORD readyBytes=0;
    if(!WriteFile(pipe,&ready,sizeof(ready),&readyBytes,nullptr) || readyBytes!=sizeof(ready)) return 8;
    DWORD fixtureRequests=0;
    while(WaitForSingleObject(owner,0)==WAIT_TIMEOUT) {
        Request request; DWORD bytes=0;
        if(!ReadFile(pipe,&request,sizeof(request),&bytes,nullptr) || bytes!=sizeof(request) || !valid(request)) break;
        // UAC/lock-screen desktops remain protected; do not send to stale secure-desktop coordinates.
        UINT sent=fixture?request.count:(onApplicationDesktop()?SendInput(request.count,request.inputs,sizeof(INPUT)):0);
        if(fixture && request.count && request.inputs[0].type==INPUT_MOUSE && request.inputs[0].mi.dwExtraInfo==Magic) {
            // The private protocol fixture never injects input. A numbered
            // delayed response detects any accidental resend by its caller.
            ++fixtureRequests;
            if(request.inputs[0].mi.time>500 || request.inputs[0].mi.mouseData!=fixtureRequests) sent=0;
            else Sleep(request.inputs[0].mi.time);
        }
        if(!fixture) held.observe(request,sent);
        Response response; response.sent=sent;
        if(!WriteFile(pipe,&response,sizeof(response),&bytes,nullptr) || bytes!=sizeof(response)) break;
    }
    return 0;
}
int setAdministratorInput(const std::filesystem::path& root,bool enabled,const std::filesystem::path& configuration) {
    const auto config=configuration.empty()?root/L"settings.ini":configuration;
    if(!WritePrivateProfileStringW(L"input",L"administrator_helper",enabled?L"1":L"0",config.c_str()) ||
       !WritePrivateProfileStringW(L"input",L"administrator_opt_in",enabled?L"1":L"0",config.c_str())) throw std::runtime_error("Cannot save administrator input preference");
    WritePrivateProfileStringW(nullptr,nullptr,nullptr,config.c_str());
    Handle event(OpenEventW(EVENT_MODIFY_STATE,FALSE,enabled?EnableEvent:DisableEvent));
    if(event) SetEvent(event);
    std::cout << (enabled?"Administrator input requested. Accept UAC in the running app, or authorize it from Settings. Normal startup never requests elevation.\n":"Administrator input disabled.\n");
    return 0;
}
int inputHelperSelfTest() {
    {
        AuthorizationRequests requests;
        auto original=requests.begin(false).launch;
        if(!original || original->remember) throw std::runtime_error("Remembered startup requested elevation");
        requests.cancel();
        auto enable=requests.begin(true);
        if(enable.launch || !enable.queued || !original->canceled.load())
            throw std::runtime_error("Re-enable overlapped a canceled authorization attempt");
        auto repeated=requests.begin(true);
        if(repeated.launch || !repeated.queued || requests.takeCompleted().job)
            throw std::runtime_error("Repeated Enable launched before pending consent completed");
        original->done.store(true,std::memory_order_release);
        auto finished=requests.takeCompleted();
        if(finished.job!=original || !finished.restart || requests.takeCompleted().job)
            throw std::runtime_error("Latest Enable was lost when canceled authorization completed");
        auto retried=requests.begin(true).launch;
        if(!retried || retried==original || !retried->remember || requests.begin(true).launch)
            throw std::runtime_error("Queued authorization did not start exactly one explicit retry");
        requests.cancel();
        if(!requests.begin(true).queued) throw std::runtime_error("Retry could not be queued behind another cancellation");
        requests.cancel(); // A final Disable wins over the queued Enable.
        retried->done.store(true,std::memory_order_release);
        finished=requests.takeCompleted();
        if(finished.job!=retried || finished.restart || !retried->canceled.load())
            throw std::runtime_error("Final Disable did not remove the queued authorization");
        auto remembered=requests.begin(false).launch;
        requests.cancel();
        if(requests.begin(false).queued) throw std::runtime_error("Automatic startup queued an elevation retry");
        remembered->done.store(true,std::memory_order_release);
        if(requests.takeCompleted().restart) throw std::runtime_error("Automatic startup became explicit consent");
    }
    {
        const auto name=pipeName(GetCurrentProcessId(),nonce());
        Handle pipe(CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,sizeof(Request),sizeof(Request),0,nullptr));
        Handle completed(CreateEventW(nullptr,TRUE,FALSE,nullptr));
        if(!pipe || !completed) throw std::runtime_error("Cannot create connection cancellation fixture");
        // Simulate a launcher failure after accepting connections has begun.
        // Keep both kernel handles open so only the guard can finish the I/O.
        bool unwound=false;
        try {
            PipeConnection connection(pipe,completed);
            if(!connection.begin() || WaitForSingleObject(completed,0)!=WAIT_TIMEOUT)
                throw std::runtime_error("Connection cancellation fixture did not pend");
            throw 1;
        } catch(int) { unwound=true; }
        if(!unwound || WaitForSingleObject(completed,0)!=WAIT_OBJECT_0)
            throw std::runtime_error("Failed helper launch left a pending stack OVERLAPPED");
        DisconnectNamedPipe(pipe);
        PipeConnection timedOut(pipe,completed);
        if(!timedOut.begin() || timedOut.finish(0) || WaitForSingleObject(completed,0)!=WAIT_OBJECT_0)
            throw std::runtime_error("Helper connection timeout did not drain cancellation");
    }
    {
        const auto name=pipeName(GetCurrentProcessId(),nonce());
        Handle pipe(CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,sizeof(Response),sizeof(Response),0,nullptr));
        Handle completed(CreateEventW(nullptr,TRUE,FALSE,nullptr));
        if(!pipe || !completed) throw std::runtime_error("Cannot create transfer completion race fixture");
        PipeConnection connection(pipe,completed);
        if(!connection.begin()) throw std::runtime_error("Cannot begin transfer race fixture connection");
        Handle client(CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr));
        if(!client || !connection.finish(1000)) throw std::runtime_error("Cannot connect transfer race fixture");
        Response value{},expected; expected.sent=7;
        OVERLAPPED operation{}; operation.hEvent=completed; ResetEvent(completed);
        DWORD bytes=0;
        if(ReadFile(pipe,&value,sizeof(value),&bytes,&operation) || GetLastError()!=ERROR_IO_PENDING ||
            WaitForSingleObject(completed,0)!=WAIT_TIMEOUT) throw std::runtime_error("Transfer race fixture did not first time out");
        // Deterministically model completion after the timeout was observed and
        // before the cancellation request reached the pipe.
        if(!WriteFile(client,&expected,sizeof(expected),&bytes,nullptr) || bytes!=sizeof(expected) ||
            WaitForSingleObject(completed,1000)!=WAIT_OBJECT_0 || !finishTimedOutTransfer(pipe,operation,sizeof(value)) ||
            value.magic!=Magic || value.sent!=7) throw std::runtime_error("Completed response was lost to timeout cancellation race");
        operation={}; operation.hEvent=completed; ResetEvent(completed);
        if(ReadFile(pipe,&value,sizeof(value),&bytes,&operation) || GetLastError()!=ERROR_IO_PENDING ||
            finishTimedOutTransfer(pipe,operation,sizeof(value)) || WaitForSingleObject(completed,0)!=WAIT_OBJECT_0)
            throw std::runtime_error("Real transfer timeout failed to cancel and drain the pending read");
    }
    {
        wchar_t temporary[MAX_PATH]{};
        if(!GetTempPathW(DWORD(std::size(temporary)),temporary)) throw std::runtime_error("Cannot locate administrator preference test folder");
        const auto directory=std::filesystem::path(temporary)/(L"OVRDesktop-admin-preference-"+nonce());
        std::filesystem::create_directory(directory);
        struct Cleanup {
            std::filesystem::path directory;
            ~Cleanup() { std::error_code error; std::filesystem::remove(directory/L"settings.ini",error); std::filesystem::remove(directory,error); }
        } cleanup{directory};
        const auto config=directory/L"settings.ini";
        if(administratorOptedIn(config)) throw std::runtime_error("Fresh installation automatically enabled administrator input");
        if(!WritePrivateProfileStringW(L"input",L"administrator_helper",L"1",config.c_str())) throw std::runtime_error("Cannot write administrator preference fixture");
        if(administratorOptedIn(config)) throw std::runtime_error("Legacy default was treated as administrator consent");
        { AdministratorInput legacy(directory); legacy.poll();
          if(legacy.state()!=AdministratorInputState::Disabled || legacy.available()) throw std::runtime_error("Legacy startup launched administrator authorization"); }
        WritePrivateProfileStringW(L"input",L"administrator_opt_in",L"1",config.c_str());
        if(!administratorOptedIn(config)) throw std::runtime_error("Explicit administrator preference was not remembered");
        WritePrivateProfileStringW(L"input",L"administrator_helper",L"0",config.c_str());
        if(administratorOptedIn(config)) throw std::runtime_error("Disabled administrator preference was not respected");
        // Simulate a missing/stale authorized task without trying the local
        // machine's task: startup must not fall through to ShellExecute runas.
        Channel withoutAuthorization;
        if(withoutAuthorization.start(false,false,true,false)) throw std::runtime_error("Startup unexpectedly authorized an input helper");
    }
    Channel channel;
    if(!channel.start(true)) throw std::runtime_error("Cannot start input protocol fixture");
    Handle child(OpenProcess(SYNCHRONIZE,FALSE,channel.childPid()));
    auto start=std::chrono::steady_clock::now();
    for(int i=0;i<1000;++i) {
        INPUT inputs[2]{}; inputs[0].type=INPUT_MOUSE; inputs[0].mi.dwFlags=MOUSEEVENTF_MOVE;
        inputs[1].type=INPUT_KEYBOARD; inputs[1].ki.wVk=VK_LSHIFT;
        if(channel.send(2,inputs,sizeof(INPUT))!=2) throw std::runtime_error("Input protocol roundtrip mismatch");
    }
    INPUT slow{}; slow.type=INPUT_MOUSE; slow.mi.dwFlags=MOUSEEVENTF_MOVE;
    slow.mi.dwExtraInfo=Magic; slow.mi.time=80;
    for(DWORD request=1;request<=3;++request) {
        slow.mi.mouseData=request;
        if(channel.send(1,&slow,sizeof(INPUT))!=1 || !channel.available())
            throw std::runtime_error("80 ms helper receipt disconnected or repeated a numbered request");
    }
    channel.stop();
    if(!child || WaitForSingleObject(child,1000)!=WAIT_OBJECT_0) throw std::runtime_error("Input helper remained after parent closed the pipe");
    {
        Channel stalled;
        if(!stalled.start(true)) throw std::runtime_error("Cannot start slow timeout protocol fixture");
        Handle stalledChild(OpenProcess(SYNCHRONIZE,FALSE,stalled.childPid()));
        slow.mi.time=180; slow.mi.mouseData=1;
        if(stalled.send(1,&slow,sizeof(INPUT))!=0 || stalled.available())
            throw std::runtime_error("Receipt beyond the response bound was treated as delivered or replayed");
        if(!stalledChild || WaitForSingleObject(stalledChild,1000)!=WAIT_OBJECT_0)
            throw std::runtime_error("Timed out helper did not exit after its pipe closed");
    }
    HeldInput state; Request sequence; sequence.count=2;
    sequence.inputs[0].type=INPUT_MOUSE; sequence.inputs[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;
    sequence.inputs[1].type=INPUT_KEYBOARD; sequence.inputs[1].ki.wVk=VK_LSHIFT;
    state.observe(sequence,1);
    bool partial=state.mouseUps==MOUSEEVENTF_LEFTUP && state.keys.empty();
    state.observe(sequence,2);
    bool held=state.keys.size()==1;
    auto cleanup=state.releases([](unsigned) { return false; });
    const bool normalCleanup=cleanup.size()==2 && (cleanup[0].ki.dwFlags&KEYEVENTF_KEYUP) &&
        cleanup[1].mi.dwFlags==MOUSEEVENTF_LEFTUP;
    cleanup=state.releases([](unsigned code) { return code==VK_LSHIFT; });
    const bool heldKeyCleanup=cleanup.size()==1 && cleanup[0].type==INPUT_MOUSE;
    cleanup=state.releases([](unsigned code) { return code==VK_LBUTTON; });
    const bool heldMouseCleanup=cleanup.size()==1 && cleanup[0].type==INPUT_KEYBOARD;
    cleanup=state.releases([](unsigned) { return true; });
    const bool physicalCleanup=cleanup.empty() && state.keys.size()==1 && state.mouseUps==MOUSEEVENTF_LEFTUP;
    sequence.inputs[0].mi.dwFlags=MOUSEEVENTF_LEFTUP; sequence.inputs[1].ki.dwFlags=KEYEVENTF_KEYUP;
    state.observe(sequence,2);
    bool released=state.mouseUps==0 && state.keys.empty();
    // This fixture must never inject input, even if the bookkeeping regresses.
    state.mouseUps=0; state.keys.clear();
    if(!partial || !held || !released || !normalCleanup || !heldKeyCleanup || !heldMouseCleanup || !physicalCleanup)
        throw std::runtime_error("Input helper release bookkeeping mismatch");
    bool schedulerChecked=false;
    try {
        Channel scheduled;
        if(!scheduled.start(true,true)) throw std::runtime_error("Scheduled fixture did not connect");
        INPUT sample{}; sample.type=INPUT_MOUSE; sample.mi.dwFlags=MOUSEEVENTF_MOVE;
        if(scheduled.send(1,&sample,sizeof(INPUT))!=1) throw std::runtime_error("Scheduled fixture arguments or protocol failed");
        Handle scheduledChild(OpenProcess(SYNCHRONIZE,FALSE,scheduled.childPid()));
        scheduled.stop();
        if(!scheduledChild || WaitForSingleObject(scheduledChild,1000)!=WAIT_OBJECT_0) throw std::runtime_error("Scheduled helper did not exit with its parent connection");
        schedulerChecked=true;
    } catch(const std::exception& error) {
        if(std::string(error.what()).find("0x80070005")==std::string::npos) throw;
        std::cout << "SKIP: scheduler fixture requires an elevated test session on this Windows installation.\n";
    }
    Request invalid; invalid.count=33;
    if(valid(invalid)) throw std::runtime_error("Input protocol accepted excessive count");
    invalid.count=1; invalid.inputs[0].type=INPUT_HARDWARE;
    if(valid(invalid)) throw std::runtime_error("Input protocol accepted hardware messages");
    if(!pipeName(1,L"not-a-nonce").empty()) throw std::runtime_error("Input protocol accepted invalid endpoint");
    std::cout << "INPUT HELPER PASS: authorization request ordering, connection exception/timeout cleanup, completion/cancellation race, 1000 authenticated pipe roundtrips, numbered 80 ms receipts, 180 ms timeout without replay, release bookkeeping and helper exit; schedulerChecked= "
        << schedulerChecked << "; no elevation or actual input; " << std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count() << " ms.\n";
    return 0;
}

int administratorWindowSelfTest(const std::filesystem::path& root) {
    // Never test against arbitrary foreground software or perform a real click.
    // F24 is unused by Task Manager; the mouse event retains the current location.
    DWORD target=0; HWND manager=nullptr;
    EnumWindows([](HWND window,LPARAM result)->BOOL {
        if(!IsWindowVisible(window)) return TRUE;
        DWORD pid=0; GetWindowThreadProcessId(window,&pid);
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
        if(process && _wcsicmp(std::filesystem::path(executablePath(process)).filename().c_str(),L"Taskmgr.exe")==0) {
            *reinterpret_cast<HWND*>(result)=window; return FALSE;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&manager));
    if(!manager) throw std::runtime_error("Open Task Manager before running the administrator-window check");
    GetWindowThreadProcessId(manager,&target);
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,target));
    if(!process || !isElevated(process)) throw std::runtime_error("The Task Manager test window is not elevated");
    AdministratorInput administrator(root); administrator.initialize();
    if(!administrator.available()) throw std::runtime_error("The authorized input helper is not available");
    HWND original=GetForegroundWindow();
    struct Restore {
        HWND original,target;
        ~Restore(){if(GetForegroundWindow()==target && IsWindow(original)) SetForegroundWindow(original);}
    } restore{original,manager};
    SetForegroundWindow(manager);
    auto focusDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
    while(GetForegroundWindow()!=manager && IsWindow(manager) && std::chrono::steady_clock::now()<focusDeadline) Sleep(100);
    if(GetForegroundWindow()!=manager) throw std::runtime_error("Could not focus the administrator test window; no input was sent");
    INPUT keys[2]{}; keys[0].type=keys[1].type=INPUT_KEYBOARD;
    keys[0].ki.wVk=keys[1].ki.wVk=VK_F24; keys[1].ki.dwFlags=KEYEVENTF_KEYUP;
    UINT native=SendInput(2,keys,sizeof(INPUT));
    UINT forwarded=sendDesktopInput(2,keys,sizeof(INPUT));
    if(GetForegroundWindow()!=manager) throw std::runtime_error("Administrator test window lost focus; mouse check canceled");
    POINT cursor{}; if(!GetCursorPos(&cursor)) throw std::runtime_error("Cannot read current cursor location");
    desktop::Rect bounds{GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN),GetSystemMetrics(SM_CXVIRTUALSCREEN),GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    auto position=desktop::absoluteMouse({float(cursor.x),float(cursor.y)},bounds);
    INPUT mouse{}; mouse.type=INPUT_MOUSE; mouse.mi.dwFlags=MOUSEEVENTF_MOVE|MOUSEEVENTF_ABSOLUTE|MOUSEEVENTF_VIRTUALDESK;
    mouse.mi.dx=LONG(std::lround(position.x)); mouse.mi.dy=LONG(std::lround(position.y));
    UINT moved=sendDesktopInput(1,&mouse,sizeof(INPUT));
    if(forwarded!=2 || moved!=1) throw std::runtime_error("Administrator input was rejected by Windows");
    std::cout << "ADMIN WINDOW PASS: Task Manager PID=" << target << ", elevated=true, nativeKeyboard=" << native
        << "/2, routedKeyboard=" << forwarded << "/2, routedMouse=" << moved << "/1. No mouse clicks or Task Manager commands.\n";
    return 0;
}
