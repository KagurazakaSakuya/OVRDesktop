#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "AdministratorInputDiagnostics.h"
#include "AdministratorInput.h"
#include <shellapi.h>
#include <sddl.h>
#include <imm.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"imm32.lib")

namespace {
constexpr DWORD ReceiptMagic=0x4f565254;
constexpr wchar_t ReceiptClass[]=L"OVRDesktop.AdministratorReceiptTarget";
constexpr WORD ReceiptKey='A'; // A standard mapped key, consumed by this empty test window.
enum ReceiptCounter { LeftDown,LeftUp,RightDown,RightUp,Wheel,KeyDown,KeyUp,CounterCount };
struct SharedReceipt {
    DWORD magic=ReceiptMagic,parent=0,target=0;
    ULONG_PTR tag=0;
    HWND window=nullptr;
    volatile LONG ready=0;
    volatile LONG counts[CounterCount]{};
    volatile LONG rawCounts[CounterCount]{};
    ULONG_PTR observedTag[CounterCount]{};
};
class ReceiptHandle {
public:
    HANDLE value=nullptr;
    explicit ReceiptHandle(HANDLE initial=nullptr):value(initial){}
    ~ReceiptHandle(){if(value && value!=INVALID_HANDLE_VALUE) CloseHandle(value);}
    ReceiptHandle(const ReceiptHandle&)=delete;
    ReceiptHandle& operator=(const ReceiptHandle&)=delete;
    operator HANDLE() const{return value;}
    explicit operator bool() const{return value && value!=INVALID_HANDLE_VALUE;}
};
struct ReceiptMapping {
    SharedReceipt* value=nullptr;
    explicit ReceiptMapping(HANDLE object):value(static_cast<SharedReceipt*>(MapViewOfFile(object,FILE_MAP_ALL_ACCESS,0,0,sizeof(SharedReceipt)))){}
    ~ReceiptMapping(){if(value) UnmapViewOfFile(value);}
};
std::wstring receiptImage(HANDLE process=GetCurrentProcess()) {
    wchar_t path[32768]{}; DWORD size=DWORD(std::size(path));
    return QueryFullProcessImageNameW(process,0,path,&size)?std::wstring(path,size):std::wstring{};
}
bool receiptElevated(HANDLE process=GetCurrentProcess()) {
    ReceiptHandle token; TOKEN_ELEVATION result{}; DWORD size=0;
    return OpenProcessToken(process,TOKEN_QUERY,&token.value) &&
        GetTokenInformation(token,TokenElevation,&result,sizeof(result),&size) && result.TokenIsElevated!=0;
}
std::wstring receiptSid(HANDLE process=GetCurrentProcess()) {
    ReceiptHandle token;
    if(!OpenProcessToken(process,TOKEN_QUERY,&token.value)) throw std::runtime_error("Cannot query receipt-test user");
    DWORD size=0; GetTokenInformation(token,TokenUser,nullptr,0,&size);
    std::vector<unsigned char> bytes(size);
    if(!GetTokenInformation(token,TokenUser,bytes.data(),size,&size)) throw std::runtime_error("Cannot read receipt-test user");
    wchar_t* sid=nullptr;
    if(!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(bytes.data())->User.Sid,&sid)) throw std::runtime_error("Cannot format receipt-test user");
    std::wstring result(sid); LocalFree(sid); return result;
}
bool receiptSamePeer(HANDLE peer,DWORD processId) {
    DWORD peerSession=0,ownSession=0;
    std::error_code error;
    return ProcessIdToSessionId(processId,&peerSession) && ProcessIdToSessionId(GetCurrentProcessId(),&ownSession) &&
        peerSession==ownSession && receiptSid(peer)==receiptSid() &&
        std::filesystem::equivalent(receiptImage(peer),receiptImage(),error) && !error;
}
std::wstring receiptBase(DWORD parent,const std::wstring& nonce) {
    if(!parent || nonce.size()!=32 || nonce.find_first_not_of(L"0123456789abcdef")!=std::wstring::npos)
        throw std::runtime_error("Invalid receipt-test endpoint");
    return L"Local\\OVRDesktop.InputReceipt."+std::to_wstring(parent)+L"."+nonce;
}
LONG receiptRead(volatile LONG& value){return InterlockedCompareExchange(&value,0,0);}
struct ReceiptSecurity {
    PSECURITY_DESCRIPTOR descriptor=nullptr;
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES),nullptr,FALSE};
    ReceiptSecurity(){
        const auto acl=L"D:P(A;;GA;;;SY)(A;;GA;;;"+receiptSid()+L")";
        if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(),SDDL_REVISION_1,&descriptor,nullptr))
            throw std::runtime_error("Cannot secure receipt-test state");
        attributes.lpSecurityDescriptor=descriptor;
    }
    ~ReceiptSecurity(){if(descriptor) LocalFree(descriptor);}
};
struct TargetContext {
    SharedReceipt* shared=nullptr;
    HANDLE parent=nullptr,stop=nullptr;
    ULONGLONG expires=0;
};
LRESULT CALLBACK receiptWindowProc(HWND window,UINT message,WPARAM wparam,LPARAM lparam) {
    auto* context=reinterpret_cast<TargetContext*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE) {
        context=static_cast<TargetContext*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(context));
    }
    if(context) {
        int counter=-1;
        switch(message) {
        case WM_LBUTTONDOWN:counter=LeftDown;break;
        case WM_LBUTTONUP:counter=LeftUp;break;
        case WM_RBUTTONDOWN:counter=RightDown;break;
        case WM_RBUTTONUP:counter=RightUp;break;
        case WM_MOUSEWHEEL:if(GET_WHEEL_DELTA_WPARAM(wparam)==WHEEL_DELTA) counter=Wheel;break;
        case WM_KEYDOWN:case WM_SYSKEYDOWN:if(wparam==ReceiptKey) counter=KeyDown;break;
        case WM_KEYUP:case WM_SYSKEYUP:if(wparam==ReceiptKey) counter=KeyUp;break;
        case WM_PAINT:{
            PAINTSTRUCT paint{}; HDC dc=BeginPaint(window,&paint); RECT area{}; GetClientRect(window,&area);
            FillRect(dc,&area,reinterpret_cast<HBRUSH>(COLOR_WINDOW+1));
            SetBkMode(dc,TRANSPARENT); InflateRect(&area,-18,-18);
            DrawTextW(dc,L"Checking administrator input delivery.\n\nPlease leave this test window in front.\nIt closes automatically.",-1,&area,DT_LEFT|DT_WORDBREAK);
            EndPaint(window,&paint); return 0;
        }
        case WM_TIMER:
            if(WaitForSingleObject(context->parent,0)!=WAIT_TIMEOUT || WaitForSingleObject(context->stop,0)==WAIT_OBJECT_0 || GetTickCount64()>=context->expires)
                DestroyWindow(window);
            return 0;
        case WM_DESTROY:ReleaseCapture();PostQuitMessage(0);return 0;
        }
        if(counter>=0) {
            context->shared->observedTag[counter]=static_cast<ULONG_PTR>(GetMessageExtraInfo());
            InterlockedIncrement(&context->shared->rawCounts[counter]);
            if(context->shared->observedTag[counter]==context->shared->tag)
                InterlockedIncrement(&context->shared->counts[counter]);
            return 0;
        }
    }
    return DefWindowProcW(window,message,wparam,lparam);
}
INPUT receiptMouse(DWORD flags,ULONG_PTR tag,DWORD data=0) {
    INPUT event{}; event.type=INPUT_MOUSE; event.mi.dwFlags=flags; event.mi.mouseData=data; event.mi.dwExtraInfo=tag; return event;
}
INPUT receiptMove(POINT position,ULONG_PTR tag) {
    auto event=receiptMouse(MOUSEEVENTF_MOVE|MOUSEEVENTF_ABSOLUTE|MOUSEEVENTF_VIRTUALDESK,tag);
    const int left=GetSystemMetrics(SM_XVIRTUALSCREEN),top=GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int width=GetSystemMetrics(SM_CXVIRTUALSCREEN),height=GetSystemMetrics(SM_CYVIRTUALSCREEN);
    // Choose the middle of the absolute-coordinate bucket for this physical pixel.
    event.mi.dx=LONG((static_cast<long long>(position.x-left)*65536+32768)/std::max(1,width));
    event.mi.dy=LONG((static_cast<long long>(position.y-top)*65536+32768)/std::max(1,height));
    return event;
}
}

int runAdministratorReceiptTarget(DWORD parent,const std::wstring& nonce) {
    const auto base=receiptBase(parent,nonce);
    if(!receiptElevated()) throw std::runtime_error("Receipt target must be elevated");
    // This receipt-only window has no text editor. Keep the active Chinese/Japanese
    // IME from translating tagged raw keys into VK_PROCESSKEY/composition messages.
    ImmDisableIME(0);
    ReceiptHandle parentProcess(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,parent));
    if(!parentProcess || !receiptSamePeer(parentProcess,parent) || WaitForSingleObject(parentProcess,0)!=WAIT_TIMEOUT)
        throw std::runtime_error("Receipt-test parent authentication failed");
    ReceiptHandle object(OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,(base+L".Memory").c_str()));
    ReceiptHandle stop(OpenEventW(SYNCHRONIZE,FALSE,(base+L".Stop").c_str()));
    if(!object || !stop) throw std::runtime_error("Receipt-test state unavailable");
    ReceiptMapping mapping(object); auto* shared=mapping.value;
    if(!shared || shared->magic!=ReceiptMagic || shared->parent!=parent || !shared->tag || receiptRead(shared->ready)!=0)
        throw std::runtime_error("Receipt-test state authentication failed");
    TargetContext context{shared,parentProcess,stop,GetTickCount64()+45000};
    WNDCLASSW windowClass{}; windowClass.lpfnWndProc=receiptWindowProc; windowClass.hInstance=GetModuleHandleW(nullptr);
    windowClass.lpszClassName=ReceiptClass; windowClass.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&windowClass) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) throw std::runtime_error("Cannot register receipt-test window");
    POINT cursor{}; GetCursorPos(&cursor); MONITORINFO monitor{sizeof(MONITORINFO)};
    if(!GetMonitorInfoW(MonitorFromPoint(cursor,MONITOR_DEFAULTTOPRIMARY),&monitor)) throw std::runtime_error("Cannot locate receipt-test screen");
    const int width=440,height=190;
    HWND window=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,ReceiptClass,L"OVRDesktop administrator input test",
        WS_POPUP|WS_CAPTION|WS_SYSMENU,monitor.rcWork.left+(monitor.rcWork.right-monitor.rcWork.left-width)/2,
        monitor.rcWork.top+(monitor.rcWork.bottom-monitor.rcWork.top-height)/2,width,height,nullptr,nullptr,windowClass.hInstance,&context);
    if(!window) throw std::runtime_error("Cannot create receipt-test window");
    shared->target=GetCurrentProcessId(); shared->window=window;
    ShowWindow(window,SW_SHOWNORMAL); UpdateWindow(window); SetForegroundWindow(window);
    if(GetForegroundWindow()==window) { SetFocus(window); SetCapture(window); }
    if(!SetTimer(window,1,100,nullptr)) {DestroyWindow(window);throw std::runtime_error("Cannot start receipt-test lifetime timer");}
    InterlockedExchange(&shared->ready,1);
    MSG message{};
    while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
    return 0;
}

int administratorReceiptSelfTest(const std::filesystem::path& root) {
    if(receiptElevated()) throw std::runtime_error("Run the receipt-test parent normally, without administrator elevation");
    AdministratorInput administrator(root); administrator.initialize();
    if(!administrator.available()) throw std::runtime_error("The existing authorized input helper is unavailable");
    std::random_device random; std::wstring nonce;
    for(int index=0;index<32;++index) nonce+=L"0123456789abcdef"[random()&15];
    const DWORD parent=GetCurrentProcessId(); const auto base=receiptBase(parent,nonce);
    ReceiptSecurity security;
    ReceiptHandle object(CreateFileMappingW(INVALID_HANDLE_VALUE,&security.attributes,PAGE_READWRITE,0,sizeof(SharedReceipt),(base+L".Memory").c_str()));
    if(!object || GetLastError()==ERROR_ALREADY_EXISTS) throw std::runtime_error("Cannot create unique receipt-test state");
    ReceiptHandle stop(CreateEventW(&security.attributes,TRUE,FALSE,(base+L".Stop").c_str()));
    if(!stop || GetLastError()==ERROR_ALREADY_EXISTS) throw std::runtime_error("Cannot create unique receipt-test stop event");
    ReceiptMapping mapping(object); auto* shared=mapping.value;
    if(!shared) throw std::runtime_error("Cannot map receipt-test state");
    shared->magic=ReceiptMagic; shared->parent=parent;
    // Legacy input translation may preserve only the low 32 bits of extra info.
    // A nonzero 31-bit tag survives both truncation and signed extension.
    shared->tag=static_cast<ULONG_PTR>(random()&0x7fffffff)|1;
    const auto executable=receiptImage();
    const auto arguments=L"--admin-receipt-target "+std::to_wstring(parent)+L" "+nonce;
    HWND originalForeground=GetForegroundWindow(); POINT originalCursor{};
    if(!GetCursorPos(&originalCursor)) throw std::runtime_error("Cannot read receipt-test cursor");
    SHELLEXECUTEINFOW execute{sizeof(execute)}; execute.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
    execute.lpVerb=L"runas"; execute.lpFile=executable.c_str(); execute.lpParameters=arguments.c_str(); execute.nShow=SW_SHOWNORMAL;
    if(!ShellExecuteExW(&execute)) throw std::runtime_error("Receipt-test elevation was canceled or failed");
    ReceiptHandle targetProcess(execute.hProcess);
    struct StopTarget {
        HANDLE stop,process;
        ~StopTarget(){SetEvent(stop);if(process) WaitForSingleObject(process,1500);}
    } stopTarget{stop,targetProcess};
    const DWORD target=GetProcessId(targetProcess);
    if(!target || !receiptSamePeer(targetProcess,target) || !receiptElevated(targetProcess)) throw std::runtime_error("Receipt target authentication failed");
    AllowSetForegroundWindow(target);
    const ULONGLONG readyDeadline=GetTickCount64()+10000;
    while(!receiptRead(shared->ready) && WaitForSingleObject(targetProcess,0)==WAIT_TIMEOUT && GetTickCount64()<readyDeadline) Sleep(10);
    if(!receiptRead(shared->ready) || shared->target!=target || !IsWindow(shared->window)) throw std::runtime_error("Receipt target did not become ready");
    HWND window=shared->window; DWORD owner=0; GetWindowThreadProcessId(window,&owner);
    wchar_t className[128]{}; GetClassNameW(window,className,DWORD(std::size(className)));
    if(owner!=target || wcscmp(className,ReceiptClass)!=0) throw std::runtime_error("Receipt-test window ownership mismatch");
    struct Restore {
        HWND original,window; POINT previous{},test{}; ULONG_PTR tag=0; bool moved=false;
        ~Restore(){
            POINT current{};
            if(moved && GetCursorPos(&current) && current.x==test.x && current.y==test.y) {
                auto event=receiptMove(previous,tag); sendDesktopInput(1,&event,sizeof(INPUT));
            }
            if(GetForegroundWindow()==window && IsWindow(original)) SetForegroundWindow(original);
        }
    } restore{originalForeground,window,originalCursor,{},shared->tag,false};
    // Foreground ownership plus mouse capture keep test events on our own surface.
    // If Windows refuses foreground activation, do not click or type anywhere.
    const ULONGLONG focusDeadline=GetTickCount64()+3000;
    while(GetForegroundWindow()!=window && GetTickCount64()<focusDeadline && IsWindow(window)) Sleep(10);
    if(GetForegroundWindow()!=window) throw std::runtime_error("Receipt target has no keyboard focus; no clicks or keys were sent");
    RECT client{}; GetClientRect(window,&client);
    POINT point{(client.left+client.right)/2,(client.top+client.bottom)/2}; ClientToScreen(window,&point);
    RECT originalRect{}; GetWindowRect(window,&originalRect);
    if(GetAncestor(WindowFromPoint(point),GA_ROOT)!=window) throw std::runtime_error("Receipt target is obscured; no clicks or keys were sent");
    auto move=receiptMove(point,shared->tag);
    if(sendDesktopInput(1,&move,sizeof(INPUT))!=1) throw std::runtime_error("Receipt-test mouse movement rejected");
    restore.test=point; restore.moved=true;
    Sleep(40); POINT actual{};
    if(!GetCursorPos(&actual)) throw std::runtime_error("Cannot verify receipt-test cursor");
    if(actual.x!=point.x || actual.y!=point.y) throw std::runtime_error("Receipt-test cursor moved unexpectedly; clicks and keys canceled");
    auto stillSafe=[&] {
        POINT current{}; RECT rect{}; GUITHREADINFO gui{sizeof(GUITHREADINFO)};
        const DWORD thread=GetWindowThreadProcessId(window,nullptr);
        bool cursorOk=GetCursorPos(&current)!=FALSE,rectOk=GetWindowRect(window,&rect)!=FALSE,guiOk=GetGUIThreadInfo(thread,&gui)!=FALSE;
        bool foreground=GetForegroundWindow()==window,position=cursorOk && current.x==point.x && current.y==point.y;
        bool unchanged=rectOk && EqualRect(&rect,&originalRect),hit=GetAncestor(WindowFromPoint(current),GA_ROOT)==window;
        bool capture=guiOk && gui.hwndCapture==window && gui.hwndFocus==window,alive=WaitForSingleObject(targetProcess,0)==WAIT_TIMEOUT;
        if(!(foreground && position && unchanged && hit && capture && alive))
            std::cout << "Receipt safety: foreground=" << foreground << ", cursor=" << current.x << ',' << current.y
                << ", expected=" << point.x << ',' << point.y << ", unchanged=" << unchanged << ", hit=" << hit
                << ", gui=" << guiOk << ", capture=" << capture << ", alive=" << alive << '\n';
        return foreground && position && unchanged && hit && capture && alive;
    };
    auto inject=[&](INPUT* events,UINT count) {
        if(!stillSafe()) throw std::runtime_error("Receipt target moved, lost focus/capture, or cursor moved; input canceled");
        if(sendDesktopInput(count,events,sizeof(INPUT))!=count) throw std::runtime_error("Receipt-test input rejected");
    };
    INPUT left[]{receiptMouse(MOUSEEVENTF_LEFTDOWN,shared->tag),receiptMouse(MOUSEEVENTF_LEFTUP,shared->tag)}; inject(left,2);
    INPUT right[]{receiptMouse(MOUSEEVENTF_RIGHTDOWN,shared->tag),receiptMouse(MOUSEEVENTF_RIGHTUP,shared->tag)}; inject(right,2);
    INPUT wheel=receiptMouse(MOUSEEVENTF_WHEEL,shared->tag,WHEEL_DELTA); inject(&wheel,1);
    for(int modifier:{VK_CONTROL,VK_MENU,VK_SHIFT,VK_LWIN,VK_RWIN})
        if(GetAsyncKeyState(modifier)&0x8000) throw std::runtime_error("Release physical modifiers before testing keyboard delivery");
    INPUT keys[2]{};
    for(auto& key:keys){key.type=INPUT_KEYBOARD;key.ki.wVk=ReceiptKey;key.ki.dwExtraInfo=shared->tag;}
    keys[1].ki.dwFlags=KEYEVENTF_KEYUP; inject(keys,2);
    const ULONGLONG deliveryDeadline=GetTickCount64()+2000;
    bool complete=false;
    while(!complete && GetTickCount64()<deliveryDeadline && WaitForSingleObject(targetProcess,0)==WAIT_TIMEOUT) {
        complete=true;
        for(auto& count:shared->counts) if(receiptRead(count)!=1) complete=false;
        if(!complete) Sleep(10);
    }
    std::cout << "ADMIN RECEIPT " << (complete?"PASS":"FAIL") << ": elevatedTarget=" << target << ", received tagged left="
        << receiptRead(shared->counts[LeftDown]) << '/' << receiptRead(shared->counts[LeftUp]) << ", right="
        << receiptRead(shared->counts[RightDown]) << '/' << receiptRead(shared->counts[RightUp]) << ", wheel="
        << receiptRead(shared->counts[Wheel]) << ", key=" << receiptRead(shared->counts[KeyDown]) << '/' << receiptRead(shared->counts[KeyUp])
        << ". Only the isolated receipt window was targeted.\n";
    if(!complete) {
        std::cout << "Expected tag=" << shared->tag << "; raw receipts (count, tag): ";
        for(int index=0;index<CounterCount;++index) std::cout << receiptRead(shared->rawCounts[index]) << ',' << shared->observedTag[index] << ' ';
        std::cout << '\n';
        throw std::runtime_error("Elevated window did not receive all tagged mouse and keyboard events");
    }
    return 0;
}
