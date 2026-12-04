#include <windows.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
int checks=0;
void require(bool condition,const char* message) {
    ++checks;
    if(!condition) throw std::runtime_error(message);
}
struct Handle {
    HANDLE value=nullptr;
    explicit Handle(HANDLE handle=nullptr):value(handle) {}
    ~Handle() { if(value && value!=INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    void reset() { if(value && value!=INVALID_HANDLE_VALUE) CloseHandle(value); value=nullptr; }
};
template<typename T> T readAt(std::ifstream& input,std::streamoff offset) {
    T value{};
    input.seekg(offset); input.read(reinterpret_cast<char*>(&value),sizeof(value));
    require(bool(input),"executable PE header is readable");
    return value;
}
void checkGuiSubsystem(const std::filesystem::path& executable) {
    std::ifstream input(executable,std::ios::binary);
    auto dos=readAt<IMAGE_DOS_HEADER>(input,0);
    require(dos.e_magic==IMAGE_DOS_SIGNATURE && dos.e_lfanew>0,"valid DOS executable header");
    auto nt=readAt<IMAGE_NT_HEADERS64>(input,dos.e_lfanew);
    require(nt.Signature==IMAGE_NT_SIGNATURE && nt.OptionalHeader.Magic==IMAGE_NT_OPTIONAL_HDR64_MAGIC,
        "valid 64-bit Windows PE header");
    require(nt.OptionalHeader.Subsystem==IMAGE_SUBSYSTEM_WINDOWS_GUI,
        "desktop executable is GUI subsystem so Windows never allocates a startup console");
}
struct Breakpoint {
    std::wstring module;
    uintptr_t offset=0,address=0;
    BYTE original=0;
    bool installed=false;
    unsigned hits=0;
};
Breakpoint consoleFunction(const char* name) {
    auto address=GetProcAddress(GetModuleHandleW(L"kernel32.dll"),name);
    require(address!=nullptr,"console API is available");
    HMODULE module=nullptr;
    require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(address),&module)!=FALSE,"console API module can be located");
    wchar_t path[32768]{};
    require(GetModuleFileNameW(module,path,DWORD(std::size(path)))!=0,"console API module path is available");
    return {std::filesystem::path(path).filename().wstring(),
        reinterpret_cast<uintptr_t>(address)-reinterpret_cast<uintptr_t>(module)};
}
std::wstring loadedModuleName(HANDLE file) {
    if(!file) return {};
    wchar_t path[32768]{};
    const DWORD size=GetFinalPathNameByHandleW(file,path,DWORD(std::size(path)),FILE_NAME_NORMALIZED);
    if(!size || size>=std::size(path)) return {};
    return std::filesystem::path(path).filename().wstring();
}
void installBreakpoints(HANDLE process,HANDLE file,void* base,std::array<Breakpoint,2>& points) {
    const auto module=loadedModuleName(file);
    for(auto& point:points) if(!point.installed && _wcsicmp(module.c_str(),point.module.c_str())==0) {
        point.address=reinterpret_cast<uintptr_t>(base)+point.offset;
        auto address=reinterpret_cast<void*>(point.address);
        SIZE_T transferred=0;
        require(ReadProcessMemory(process,address,&point.original,1,&transferred) && transferred==1,
            "console API breakpoint original instruction is readable");
        const BYTE instruction=0xcc;
        require(WriteProcessMemory(process,address,&instruction,1,&transferred) && transferred==1,
            "console API breakpoint installs in this private child only");
        require(FlushInstructionCache(process,address,1)!=FALSE,"console API breakpoint instruction is coherent");
        point.installed=true;
    }
}
struct OutputPipe {
    Handle reader,writer;
    OutputPipe() {
        SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
        require(CreatePipe(&reader.value,&writer.value,&security,65536)!=FALSE,"redirected output pipe exists");
        require(SetHandleInformation(reader.value,HANDLE_FLAG_INHERIT,0)!=FALSE,"parent read handle is private");
    }
    std::string read() const {
        std::string result; char buffer[4096]{}; DWORD count=0;
        while(ReadFile(reader.value,buffer,DWORD(std::size(buffer)),&count,nullptr) && count) result.append(buffer,count);
        return result;
    }
};
enum class Redirect { None,Both,OutputOnly };
struct Result { DWORD exitCode=0; unsigned attaches=0,allocations=0; std::string output,error; };
Result launch(const std::filesystem::path& executable,const wchar_t* arguments,Redirect redirect=Redirect::None) {
    std::array<Breakpoint,2> points{consoleFunction("AttachConsole"),consoleFunction("AllocConsole")};
    OutputPipe output,error;
    SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
    Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0,nullptr));
    require(input.value!=INVALID_HANDLE_VALUE,"private redirected input is available");
    STARTUPINFOW startup{}; startup.cb=sizeof(startup);
    if(redirect!=Redirect::None) {
        startup.dwFlags=STARTF_USESTDHANDLES;
        startup.hStdInput=input.value; startup.hStdOutput=output.writer.value;
        startup.hStdError=redirect==Redirect::Both?error.writer.value:INVALID_HANDLE_VALUE;
    }
    auto command=L"\""+executable.wstring()+L"\" "+arguments;
    PROCESS_INFORMATION child{};
    require(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,redirect!=Redirect::None,
        DEBUG_ONLY_THIS_PROCESS,nullptr,executable.parent_path().c_str(),&startup,&child)!=FALSE,
        "private read-only child starts with normal Windows process creation");
    Handle process(child.hProcess),thread(child.hThread);
    struct KillOnFailure {
        HANDLE process; bool completed=false;
        ~KillOnFailure() { if(!completed) { TerminateProcess(process,1); WaitForSingleObject(process,2000); } }
    } cleanup{process.value};
    output.writer.reset(); error.writer.reset();
    Result result;
    bool finished=false;
    const auto deadline=GetTickCount64()+15000;
    while(!finished) {
        DEBUG_EVENT event{};
        require(GetTickCount64()<deadline,"private child completes debugger events promptly");
        if(!WaitForDebugEvent(&event,1000)) {
            if(GetLastError()==ERROR_SEM_TIMEOUT) continue;
            throw std::runtime_error("Cannot wait for private debugger events");
        }
        DWORD continuation=DBG_CONTINUE;
        if(event.dwDebugEventCode==CREATE_PROCESS_DEBUG_EVENT) {
            installBreakpoints(process.value,event.u.CreateProcessInfo.hFile,event.u.CreateProcessInfo.lpBaseOfImage,points);
            if(event.u.CreateProcessInfo.hFile) CloseHandle(event.u.CreateProcessInfo.hFile);
        } else if(event.dwDebugEventCode==LOAD_DLL_DEBUG_EVENT) {
            installBreakpoints(process.value,event.u.LoadDll.hFile,event.u.LoadDll.lpBaseOfDll,points);
            if(event.u.LoadDll.hFile) CloseHandle(event.u.LoadDll.hFile);
        } else if(event.dwDebugEventCode==EXCEPTION_DEBUG_EVENT) {
            auto& exception=event.u.Exception.ExceptionRecord;
            bool intercepted=false;
            for(auto& point:points) if(point.installed &&
                exception.ExceptionCode==EXCEPTION_BREAKPOINT && reinterpret_cast<uintptr_t>(exception.ExceptionAddress)==point.address) {
                ++point.hits; intercepted=true;
                auto address=reinterpret_cast<void*>(point.address); SIZE_T transferred=0;
                require(WriteProcessMemory(process.value,address,&point.original,1,&transferred) && transferred==1,
                    "console API original instruction restores after observation");
                require(FlushInstructionCache(process.value,address,1)!=FALSE,"restored console API instruction is coherent");
                Handle eventThread(OpenThread(THREAD_GET_CONTEXT|THREAD_SET_CONTEXT,FALSE,event.dwThreadId));
                CONTEXT context{}; context.ContextFlags=CONTEXT_CONTROL;
                require(eventThread.value && GetThreadContext(eventThread.value,&context),"observed child thread context is available");
                context.Rip=point.address;
                require(SetThreadContext(eventThread.value,&context)!=FALSE,"observed console API call resumes normally");
                point.installed=false; // One call suffices to detect console creation or attachment.
            }
            if(!intercepted && exception.ExceptionCode!=EXCEPTION_BREAKPOINT) continuation=DBG_EXCEPTION_NOT_HANDLED;
        } else if(event.dwDebugEventCode==EXIT_PROCESS_DEBUG_EVENT) {
            result.exitCode=event.u.ExitProcess.dwExitCode; finished=true;
        }
        require(ContinueDebugEvent(event.dwProcessId,event.dwThreadId,continuation)!=FALSE,"private debug event continues");
    }
    cleanup.completed=true;
    require(points[0].address && points[1].address,"both console APIs were observed before child execution");
    result.attaches=points[0].hits; result.allocations=points[1].hits;
    result.output=output.read(); result.error=error.read();
    return result;
}
void quiet(const std::filesystem::path& executable,const wchar_t* command,DWORD expected) {
    auto result=launch(executable,command);
    require(result.exitCode==expected,"GUI helper invalid arguments preserve their expected exit status");
    require(result.attaches==0 && result.allocations==0,"GUI helper never calls AttachConsole or AllocConsole, even transiently");
}
}
int wmain(int argc,wchar_t** argv) {
    try {
        require(argc==2,"usage: ConsoleLaunchRegressionTests.exe path-to-OVRDesktop.exe");
        const auto executable=std::filesystem::absolute(argv[1]);
        checkGuiSubsystem(executable);
        quiet(executable,L"--restart-after 0",2);
        quiet(executable,L"--input-helper",2);
        quiet(executable,L"--input-helper-fixture",2);
        quiet(executable,L"--admin-receipt-target",2);
        quiet(executable,L"--register-notifications --integration-owner 0 0",3);
        quiet(executable,L"--enable-notifications --integration-owner 0 0",3);
        quiet(executable,L"--notification-status-gui --integration-owner 0 0",3);
        auto startup=launch(executable,L"--startup-status-gui");
        require(startup.exitCode==0 || startup.exitCode==3 || startup.exitCode==4,"read-only SteamVR startup probe returns a valid status");
        require(startup.attaches==0 && startup.allocations==0,"read-only SteamVR startup probe never attaches or allocates a console");
        auto help=launch(executable,L"--help",Redirect::Both);
        require(help.exitCode==0 && help.output.find("OVRDesktop [")!=std::string::npos && help.error.empty(),
            "GUI-subsystem CLI help preserves redirected output and success status");
        require(help.attaches==0 && help.allocations==0,"fully redirected CLI help creates no console");
        auto invalid=launch(executable,L"--console-regression-invalid-option",Redirect::Both);
        require(invalid.exitCode==1 && invalid.error.find("Unknown option. Use --help.")!=std::string::npos,
            "GUI-subsystem CLI error preserves redirected stderr and failure status");
        require(invalid.attaches==0 && invalid.allocations==0,"fully redirected CLI error creates no console");
        if(GetConsoleWindow()) {
            auto partial=launch(executable,L"--help",Redirect::OutputOnly);
            require(partial.exitCode==0 && partial.output.find("OVRDesktop [")!=std::string::npos,
                "CLI console attachment preserves an existing stdout pipe");
            require(partial.attaches==1 && partial.allocations==0,"CLI reuses its parent console and never allocates a new one");
            std::cout << "PASS: CLI partial stdout redirection survives attachment to the existing parent console.\n";
        } else std::cout << "SKIP: partial redirection requires a console parent (launch this test with Start-Process -WindowStyle Hidden).\n";
        std::cout << "PASS: " << checks << " console launch checks. GUI PE, 8 read-only/invalid helper launches, redirected CLI output and errors.\n";
        return 0;
    } catch(const std::exception& error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
