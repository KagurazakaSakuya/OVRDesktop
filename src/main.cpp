#include "ControllerInput.h"
#include "DesktopCapture.h"
#include "MouseInput.h"
#include "Keyboard.h"
#include "Toolbar.h"
#include "SettingsPanel.h"
#include "ScreenGrab.h"
#include "StickScroll.h"
#include "HandSelection.h"
#include "GripShortcut.h"
#include "RuntimeLifecycle.h"
#include "ApplicationRegistration.h"
#include "PanelDiagnostics.h"
#include "HandPointers.h"
#include "HudAttachment.h"
#include "NotificationPanel.h"
#include "NotificationRegistration.h"
#include "OverlayState.h"
#include "PerformanceDiagnostics.h"
#include "TouchMouse.h"
#include "WindowDragTarget.h"
#include "AdministratorInputDiagnostics.h"
#include "DesktopWindow.h"
#include "Updater.h"
#include "TextInputFocus.h"
#include "PhysicalInputPriority.h"
#include "SettingsLocation.h"
#include "HeadsetRefreshRate.h"
#include "DesktopStatusPanel.h"
#include "AppVersion.h"
#include <d3d11_4.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

namespace {
std::atomic<bool> running{true};
std::wstring errorText(const char* text) {
    int size=MultiByteToWideChar(CP_UTF8,0,text,-1,nullptr,0);
    if(size<=0) return L"OVR Desktop could not start.";
    std::wstring result(size_t(size),L'\0'); MultiByteToWideChar(CP_UTF8,0,text,-1,result.data(),size);
    result.pop_back(); return result;
}
BOOL WINAPI consoleSignal(DWORD) { running=false; return TRUE; }
void initializeDiagnosticConsole(std::wstring_view mode) {
    // Windows must never create a console for desktop, permission or broker
    // launches. Diagnostic commands can reuse their caller's existing console.
    if(mode.empty() || mode==L"--desktop" || mode==L"--background" || mode==L"--restart-after" ||
       mode==L"--input-helper" || mode==L"--input-helper-fixture" || mode==L"--admin-receipt-target" ||
       mode==L"--register-notifications" || mode==L"--setup-notifications" || mode==L"--enable-notifications" ||
       mode==L"--notification-status-gui" || mode==L"--startup-status-gui" ||
       mode==L"--startup-enable-gui" || mode==L"--startup-disable-gui") return;
    auto redirected=[](DWORD stream) {
        const auto handle=GetStdHandle(stream);
        DWORD consoleMode=0;
        return handle && handle!=INVALID_HANDLE_VALUE && GetFileType(handle)!=FILE_TYPE_UNKNOWN &&
            !GetConsoleMode(handle,&consoleMode);
    };
    const bool outputRedirected=redirected(STD_OUTPUT_HANDLE),errorRedirected=redirected(STD_ERROR_HANDLE);
    if(outputRedirected && errorRedirected) return;
    if(!AttachConsole(ATTACH_PARENT_PROCESS)) return;
    FILE* stream=nullptr;
    if(!outputRedirected) freopen_s(&stream,"CONOUT$","w",stdout);
    if(!errorRedirected) freopen_s(&stream,"CONOUT$","w",stderr);
    std::cout.clear(); std::cerr.clear();
}
enum Hotkey { Toggle=1, Recenter, HeadLock, Narrower, Wider, Nearer, Farther, RollLeft, RollRight, PitchUp, PitchDown, YawLeft, YawRight, Quit, TouchMode, Keyboard, Stabilize };
struct RuntimeClosing {};
class Runtime {
public:
    explicit Runtime(vr::EVRApplicationType type,ShutdownWatch* shutdown=nullptr,DesktopWindow* window=nullptr,std::function<void()> whileWaiting={}) {
        bool reportedWaiting=false;
        for(;;) {
            if(shutdown && shutdown->isQuitting()) throw RuntimeClosing{};
            vr::EVRInitError error{};
            vr::VR_Init(&error,type);
            if(error==vr::VRInitError_None) return;
            if(!shutdown || !waitingForHeadset(error)) throw std::runtime_error(std::string("SteamVR: ")+vr::VR_GetVRInitErrorAsEnglishDescription(error));
            if(!reportedWaiting) {
                if(window) window->setStatus(DesktopStatus::WaitingHeadset);
                std::cout << "Waiting for headset connection in this SteamVR session. Ctrl+Alt+End: exit.\n" << std::flush;
                reportedWaiting=true;
            }
            if(whileWaiting) whileWaiting();
            MSG message{};
            while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))
                if(message.message==WM_QUIT || (message.message==WM_HOTKEY && message.wParam==Quit)) shutdown->requestQuit();
            if(shutdown->waitForQuit(500)) throw RuntimeClosing{};
        }
    }
    ~Runtime(){ vr::VR_Shutdown(); }
};
class Overlay {
public:
    vr::VROverlayHandle_t handle=vr::k_ulOverlayHandleInvalid;
    Overlay(){
        checkOverlay(vr::VROverlay()->CreateOverlay("local.ovrdesktop.screen","OVR Desktop",&handle),"Create desktop overlay");
        checkOverlay(vr::VROverlay()->SetOverlayAlpha(handle,1.f),"Set opaque desktop alpha");
        checkOverlay(vr::VROverlay()->SetOverlayColor(handle,1.f,1.f,1.f),"Set desktop color");
        checkOverlay(vr::VROverlay()->SetOverlayFlag(handle,vr::VROverlayFlags_IsPremultiplied,false),"Set straight desktop alpha");
        checkOverlay(vr::VROverlay()->SetOverlayFlag(handle,vr::VROverlayFlags_IgnoreTextureAlpha,true),"Ignore desktop texture alpha");
    }
    ~Overlay(){ if(handle) { vr::VROverlay()->HideOverlay(handle); vr::VROverlay()->ClearOverlayTexture(handle); vr::VROverlay()->DestroyOverlay(handle); } }
    static std::string hmdString(vr::ETrackedDeviceProperty prop) {
        char buf[256]{}; vr::TrackedPropertyError err{};
        vr::VRSystem()->GetStringTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd,prop,buf,uint32_t(sizeof(buf)),&err);
        return err==vr::TrackedProp_Success?std::string(buf):std::string();
    }
    static void inspectCompositorTexture(const char* label,vr::VROverlayHandle_t overlayHandle,ID3D11Device* device,ID3D11Texture2D* refTexture,ID3D11Texture2D* expectedTex=nullptr) {
        try {
            if(!device || !refTexture) return;
            void* nativeSrv=nullptr; uint32_t w=0,h=0,fmt=0;
            vr::ETextureType api{}; vr::EColorSpace cs{}; vr::VRTextureBounds_t bounds{};
            const auto err=vr::VROverlay()->GetOverlayTexture(overlayHandle,&nativeSrv,refTexture,&w,&h,&fmt,&api,&cs,&bounds);
            if(err!=vr::VROverlayError_None || !nativeSrv) {
                std::cout << "OverlayDiag[" << label << "]: GetOverlayTexture err=" << int(err) << '\n' << std::flush;
                return;
            }
            struct Guard {
                vr::VROverlayHandle_t h; void* p;
                ~Guard() { vr::VROverlay()->ReleaseNativeOverlayHandle(h,p); }
            } guard{overlayHandle,nativeSrv};
            auto* srv=static_cast<ID3D11ShaderResourceView*>(nativeSrv);
            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{}; srv->GetDesc(&srvDesc);
            ComPtr<ID3D11Resource> res; srv->GetResource(&res);
            ComPtr<ID3D11Texture2D> tex;
            if(!res || FAILED(res.As(&tex))) {
                std::cout << "OverlayDiag[" << label << "]: GetOverlayTexture returned non-Texture2D\n" << std::flush;
                return;
            }
            D3D11_TEXTURE2D_DESC td{}; tex->GetDesc(&td);
            ComPtr<ID3D11DeviceContext> ctx; device->GetImmediateContext(&ctx);
            ComPtr<ID3D11Multithread> mt; ctx.As(&mt);
            struct Lock {
                ID3D11Multithread* m;
                explicit Lock(ID3D11Multithread* v):m(v) { if(m) m->Enter(); }
                ~Lock() { if(m) m->Leave(); }
            } lock{mt.Get()};
            auto isRgba8=[](DXGI_FORMAT f) {
                return f==DXGI_FORMAT_R8G8B8A8_UNORM || f==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f==DXGI_FORMAT_R8G8B8A8_TYPELESS
                    || f==DXGI_FORMAT_B8G8R8A8_UNORM || f==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f==DXGI_FORMAT_B8G8R8A8_TYPELESS;
            };
            auto sampleMip=[&](UINT mip,std::string& out) {
                if(mip>=td.MipLevels) { out="n/a"; return; }
                if(!isRgba8(td.Format)) { out="fmt-other"; return; }
                const UINT mw=std::max(1u,td.Width>>mip),mh=std::max(1u,td.Height>>mip);
                D3D11_TEXTURE2D_DESC sd{};
                sd.Width=1; sd.Height=1; sd.MipLevels=1; sd.ArraySize=1;
                sd.Format=td.Format; sd.SampleDesc.Count=1;
                sd.Usage=D3D11_USAGE_STAGING; sd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                ComPtr<ID3D11Texture2D> stg;
                if(FAILED(device->CreateTexture2D(&sd,nullptr,&stg))) { out="err"; return; }
                const UINT pts[5][2]={{mw/2,mh/2},{mw/8,mh/8},{(mw*7)/8,mh/8},{mw/8,(mh*7)/8},{(mw*7)/8,(mh*7)/8}};
                unsigned maxC[4]{0,0,0,0};
                for(const auto& pt:pts) {
                    const UINT px=std::min(pt[0],mw-1),py=std::min(pt[1],mh-1);
                    D3D11_BOX box{px,py,0,px+1,py+1,1};
                    ctx->CopySubresourceRegion(stg.Get(),0,0,0,0,tex.Get(),mip,&box);
                    D3D11_MAPPED_SUBRESOURCE map{};
                    if(FAILED(ctx->Map(stg.Get(),0,D3D11_MAP_READ,0,&map))) { out="maperr"; return; }
                    const auto* p=static_cast<const unsigned char*>(map.pData);
                    for(int c=0;c<4;++c) maxC[c]=std::max(maxC[c],unsigned(p[c]));
                    ctx->Unmap(stg.Get(),0);
                }
                char buf[48]{}; std::snprintf(buf,sizeof(buf),"max(%u,%u,%u,%u)",maxC[0],maxC[1],maxC[2],maxC[3]);
                out=buf;
            };
            std::string mip0,mip1,mip2;
            sampleMip(0,mip0); sampleMip(1,mip1); sampleMip(2,mip2);
            std::cout << "OverlayDiag[" << label << "]: size=" << td.Width << 'x' << td.Height
                << " fmt=" << int(td.Format) << " mips=" << td.MipLevels
                << " bind=0x" << std::hex << td.BindFlags << " misc=0x" << td.MiscFlags << std::dec
                << " srvFmt=" << int(srvDesc.Format) << " srvMips=" << srvDesc.Texture2D.MipLevels
                << " api=" << int(api) << " cs=" << int(cs)
                << " sameTex=" << (expectedTex && tex.Get()==expectedTex?1:0)
                << " mip0=" << mip0 << " mip1=" << mip1 << " mip2=" << mip2 << '\n' << std::flush;
        } catch(...) {}
    }
    static void submit(vr::VROverlayHandle_t overlayHandle,const DesktopCapture& capture,const char* operation,bool& loggedMode) {
        vr::Texture_t direct{capture.texture(),vr::TextureType_DirectX,vr::ColorSpace_Gamma};
        checkOverlay(vr::VROverlay()->SetOverlayTexture(overlayHandle,&direct),operation);
        if(!loggedMode) {
            D3D11_TEXTURE2D_DESC td{};
            if(capture.texture()) capture.texture()->GetDesc(&td);
            std::cout << "Desktop overlay texture: DirectX (" << td.Width << 'x' << td.Height
                << " fmt=" << int(td.Format) << " mips=" << td.MipLevels << " misc=0x" << std::hex << td.MiscFlags << std::dec
                << ") GPU=" << capture.adapterSummary()
                << " HMD=" << hmdString(vr::Prop_TrackingSystemName_String) << "/" << hmdString(vr::Prop_ModelNumber_String)
                << " Driver=" << hmdString(vr::Prop_DriverVersion_String) << '\n' << std::flush;
            inspectCompositorTexture("screen-init",overlayHandle,capture.device(),capture.texture(),capture.texture());
            loggedMode=true;
        }
    }
};
class Hotkeys {
    std::vector<int> registered_;
public:
    void add(int id,UINT modifiers,UINT key) {
        if(RegisterHotKey(nullptr,id,modifiers|MOD_NOREPEAT,key)) registered_.push_back(id);
        else std::cerr << "Cannot register hotkey id " << id << "; already in use? Error=" << GetLastError() << '\n';
    }
    explicit Hotkeys(const Settings& s) {
        add(Toggle,s.hotkeyModifiers,s.toggleKey);
        const UINT mod=MOD_CONTROL|MOD_ALT;
        add(Recenter,mod,'R'); add(HeadLock,mod,'H');
        add(Narrower,mod,VK_NEXT); add(Wider,mod,VK_PRIOR);
        add(Nearer,mod,VK_UP); add(Farther,mod,VK_DOWN);
        add(RollLeft,mod,VK_LEFT); add(RollRight,mod,VK_RIGHT);
        add(PitchUp,mod,'W'); add(PitchDown,mod,'S');
        add(YawLeft,mod,'Q'); add(YawRight,mod,'E'); add(Quit,mod,VK_END);
        add(TouchMode,mod,'T'); add(Keyboard,mod,'K'); add(Stabilize,mod,'J');
    }
    ~Hotkeys(){ for(int id:registered_) UnregisterHotKey(nullptr,id); }
};
std::optional<desktop::Transform> headPose() {
    static_assert(vr::k_unTrackedDeviceIndex_Hmd==0,"The first tracked pose must be the HMD");
    vr::TrackedDevicePose_t head{};
    vr::VRSystem()->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding,0,&head,1);
    if(!head.bPoseIsValid || !head.bDeviceIsConnected) return {};
    return fromVR(head.mDeviceToAbsoluteTracking);
}
bool elevated() {
    HANDLE token{};
    if (!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)) return false;
    TOKEN_ELEVATION value{}; DWORD size=0;
    bool ok=GetTokenInformation(token,TokenElevation,&value,sizeof(value),&size)!=FALSE;
    CloseHandle(token); return ok && value.TokenIsElevated;
}
int adapterIndex() { int32_t adapter=-1; vr::VRSystem()->GetDXGIOutputInfo(&adapter); if(adapter<0) throw std::runtime_error("SteamVR did not provide a D3D adapter"); return adapter; }

std::filesystem::path runtimeDirectory() {
    char path[32768]{}; uint32_t required=0;
    if(!vr::VR_GetRuntimePath(path,uint32_t(std::size(path)),&required)) throw std::runtime_error("Cannot locate installed SteamVR runtime");
    return std::filesystem::u8path(path);
}

bool handleQuitEvent(const vr::VREvent_t& event,ShutdownWatch& shutdown) {
    if(!runtimeQuitEvent(event.eventType)) return false;
    shutdown.requestQuit(); // Arm the deadline before calling back into a shutting-down runtime.
    if(event.eventType==vr::VREvent_Quit) vr::VRSystem()->AcknowledgeQuit_Exiting();
    return true;
}

void serviceAdministrator(AdministratorInput& administrator,DesktopWindow& window,std::function<void()> releaseInput={}) {
    if(auto enabled=window.takeAdministratorRequest()) {
        if(releaseInput) releaseInput();
        administrator.requestEnabled(*enabled);
    }
    administrator.poll();
    window.setAdministratorState(administrator.state());
}

bool restartApplication(const std::filesystem::path& root) {
    // Activate the registered identity explicitly, including when this instance
    // was run as administrator. Inheriting its token would repeat setup forever.
    try {
        if(auto activated=activateNotificationIdentity(L"--restart-after "+std::to_wstring(GetCurrentProcessId()),false)) return *activated==0;
    } catch(const std::exception& error) {
        std::cerr << "Cannot restart notification identity: " << error.what() << '\n'; return false;
    }
    const auto executable=root/L"OVRDesktop.exe";
    auto command=L"\""+executable.wstring()+L"\" --restart-after "+std::to_wstring(GetCurrentProcessId())+applicationSettingsArguments();
    STARTUPINFOW startup{}; startup.cb=sizeof(startup);
    PROCESS_INFORMATION process{};
    if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,root.c_str(),&startup,&process)) return false;
    CloseHandle(process.hThread); CloseHandle(process.hProcess); return true;
}

void serviceIntegration(IntegrationSetup& setup,Settings& settings,DesktopWindow& window,const std::filesystem::path& root,NotificationReader* reader=nullptr) {
    bool actionReceived=false;
    while(auto action=window.takeIntegrationAction()) {
        actionReceived=true;
        switch(*action) {
        case DesktopIntegrationAction::Probe:
            setup.probeStartup();
            if(settings.notifications) setup.probeNotifications();
            else setup.setNotificationsState(IntegrationState::Disabled);
            break;
        case DesktopIntegrationAction::StartupEnable: setup.request(IntegrationOperation::StartupEnable); break;
        case DesktopIntegrationAction::StartupDisable: setup.request(IntegrationOperation::StartupDisable); break;
        case DesktopIntegrationAction::NotificationsEnable:
            settings.notifications=true;
            if(!settings.savePanel(applicationSettingsFile(root))) std::cerr<<"Cannot save notification preference.\n";
            window.setSettings(settings);
            setup.request(IntegrationOperation::NotificationsEnable);
            if(reader) reader->setEnabled(true);
            break;
        case DesktopIntegrationAction::NotificationsDisable:
            settings.notifications=false;
            if(!settings.savePanel(applicationSettingsFile(root))) std::cerr<<"Cannot save notification preference.\n";
            window.setSettings(settings);
            if(reader) reader->setEnabled(false);
            setup.setNotificationsState(IntegrationState::Disabled);
            break;
        case DesktopIntegrationAction::Restart:
            if(restartApplication(root)) { running=false; window.shutdownNotifier()(); }
            else setup.setNotificationsState(IntegrationState::Failed);
            break;
        }
    }
    auto changed=setup.takeChanges();
    if(!changed && actionReceived) changed=setup.snapshot();
    if(changed) {
        if(!settings.notifications) changed->notifications.state=IntegrationState::Disabled;
        else if(changed->notifications.state==IntegrationState::NeedsRestart && notificationIdentityActive())
            changed->notifications.state=IntegrationState::Enabled;
        window.setIntegrationState(*changed);
    }
}

void serviceUpdater(AppUpdater& updater,DesktopWindow& window) {
    while(auto action=window.takeUpdateAction()) {
        switch(*action) {
        case DesktopUpdateAction::Check: updater.checkAsync(false); break;
        case DesktopUpdateAction::Install: updater.installAsync(); break;
        }
    }
    if(auto changed=updater.takeChanges()) window.setUpdateState(*changed);
    if(updater.consumeExitRequested()) {
        running=false;
        window.shutdownNotifier()();
    }
}

void savePendingPreferences(Settings& settings,DesktopWindow& window,const std::filesystem::path& root,AdministratorInput& administrator,IntegrationSetup& setup,AppUpdater& updater) {
    serviceAdministrator(administrator,window);
    serviceIntegration(setup,settings,window,root);
    serviceUpdater(updater,window);
    if(auto edited=window.takeSettings()) {
        settings=*edited;
        desktop::i18n::setLanguageChoice(settings.languageChoice);
        if(!settings.savePanel(applicationSettingsFile(root))) std::cerr << "Cannot save desktop preferences.\n";
        window.setSettings(settings);
    }
}

void saveFinalPreferences(DesktopWindow& window,const std::filesystem::path& root) {
    // Exit may arrive before the next render/startup iteration consumes a UI
    // edit. Persist it without starting a pending administrator authorization.
    if(auto edited=window.takeSettings())
        if(!edited->savePanel(applicationSettingsFile(root))) std::cerr << "Cannot save final desktop preferences.\n";
}

int runOverlay(Settings settings,const std::filesystem::path& root,AdministratorInput& administratorInput,DesktopWindow& window,IntegrationSetup& setup,AppUpdater& updater,std::unique_ptr<ShutdownWatch>& startupWatch) {
    PhysicalInput physicalInput;
    MouseExitState exitInput;
    KeyboardExitState exitKeyboard;
    ShutdownWatch shutdown(running,steamVrProcesses(runtimeDirectory()),[&]() {
        forceOwnProcessExit([&]() {
            auto releases=exitKeyboard.releases();
            releases.erase(std::remove_if(releases.begin(),releases.end(),[&](const INPUT& key) {
                return physicalInput.keyHeld(key.ki.wVk);
            }),releases.end());
            DWORD mouseUps=exitInput.pendingUps.load();
            if(physicalInput.keyHeld(VK_LBUTTON)) mouseUps&=~MOUSEEVENTF_LEFTUP;
            if(physicalInput.keyHeld(VK_RBUTTON)) mouseUps&=~MOUSEEVENTF_RIGHTUP;
            if(mouseUps) {
                INPUT mouse{}; mouse.type=INPUT_MOUSE; mouse.mi.dwFlags=mouseUps;
                releases.insert(releases.begin(),mouse);
            }
            if(!releases.empty()) sendDesktopInput(UINT(releases.size()),releases.data(),sizeof(INPUT));
        });
    });
    shutdown.setQuitNotification(window.shutdownNotifier());
    startupWatch.reset(); // Replace the startup watcher only after input-aware monitoring is armed.
    try {
    Hotkeys hotkeys(settings);
    Runtime runtime(vr::VRApplication_Overlay,&shutdown,&window,[&](){savePendingPreferences(settings,window,root,administratorInput,setup,updater);});
    savePendingPreferences(settings,window,root,administratorInput,setup,updater);
    settings.headsetRefreshHz=desktop::detectedHeadsetRefreshRate(vr::VRSystem());
    registerApplication(root); // Preserve the user's current SteamVR auto-launch switch.
    checkApplication(vr::VRApplications()->IdentifyApplication(0,ApplicationKey),"Identify running overlay");
    ControllerInput controller(root/L"assets"/L"actions.json");
    const int graphicsAdapter=adapterIndex();
    DesktopCapture::listOutputs(graphicsAdapter);
    DesktopCapture capture(graphicsAdapter,settings);
    capture.showCursorMarker(false); // Independent VR pointers replace the OS-cursor-only ring.
    capture.hideNativeCursor(true);
    window.setSettings(settings,capture.desktopRect());
    Overlay overlay;
    OverlayPlacementCache screenPlacement;
    Toolbar toolbar(capture.device());
    DesktopStatusPanel desktopStatus(capture.device());
    desktop::DesktopStatusState desktopStatusState;
    VrSettingsPanel settingsPanel(capture.device());
    auto physicallyHeld=[&](unsigned key) { return physicalInput.keyHeld(key); };
    VrKeyboard keyboard(capture.device(),running,exitKeyboard,physicallyHeld);
    MouseInput mouse(&running,&exitInput,physicallyHeld);
    TextInputFocus textInputFocus;
    HandPointer leftPointer(capture.device(),0),rightPointer(capture.device(),1);
    NotificationReader notifications(settings.notifications);
    NotificationPanel notificationPanel(capture.device());
    auto panelLanguage=desktop::i18n::language();
    checkOverlay(vr::VROverlay()->SetOverlayInputMethod(overlay.handle,vr::VROverlayInputMethod_None),"Set manual ray input");
    checkOverlay(vr::VROverlay()->SetOverlayWidthInMeters(overlay.handle,settings.width),"Set screen width");
    window.setStatus(DesktopStatus::Ready);
    std::cout << "Capture refresh: " << settings.effectiveFps() << " Hz ("
        << (settings.fps==0?"automatic":"manual") << ").\n";
    std::cout << "Ready. Ctrl+Alt+D: show/hide. Double-squeeze BOTH grips together: show/hide (120ms hand tolerance, 350ms double press).\n"
        << "Either trigger: left mouse. X/A (Vive: pad click): right mouse. Single grip hold: move/rotate after 120ms.\n"
        << "While grabbing: SAME hand stick left/right resizes, up pushes away, down pulls closer.\n"
        << "Ctrl+Alt+R: recenter including head roll. Ctrl+Alt+H: toggle HUD at current placement. Ctrl+Alt+End: exit.\n"
        << "Ctrl+Alt+T: touch scroll mode. Ctrl+Alt+K: VR keyboard. Ctrl+Alt+J: stabilization.\n" << std::flush;
    using Clock=std::chrono::steady_clock;
    bool wanted=settings.showOnStart,shown=false,positioned=false,grabbing=false,pinned=false,collapsed=false;
    bool settingsOpen=false,pointerEnabled=true;
    int grabTarget=-1;
    desktop::ClickLatch grabLatch,barClick,settingsClick;
    desktop::HandSelection handSelection;
    desktop::GripShortcut gripShortcut;
    std::array<desktop::HandAim,2> handAims;
    desktop::TouchGesture touchGesture;
    desktop::ScreenStick screenStick;
    desktop::PhysicalInputPriority inputPriority;
    bool physicalPaused=false,previousOwnDesktop=true;
    desktop::Transform screen{},grabOffset{};
    std::optional<desktop::Transform> frameHead;
    desktop::HudAttachment hud(settings.headLocked);
    auto previous=Clock::now(), nextCapture=previous;
    auto nextRefreshCheck=previous+std::chrono::seconds(1);
    auto nextStatusClock=previous+std::chrono::seconds(1);
    SYSTEMTIME localTime{}; GetLocalTime(&localTime);
    auto statusSnapshot=desktopStatusState.sample(vr::VRSystem(),localTime,previous);
    bool captureReady=false,captureAttempted=false,textureSubmitted=false,loggedOverlayMode=false,loggedLiveDiag=false;
    std::optional<Clock::time_point> firstShownAt;
    uint64_t submittedRevision=0;
    desktop::StickScroll stickScroll;
    auto resetPointer=[&]() {
        mouse.release(); touchGesture.reset(); stickScroll.reset();
    };
    auto pauseDesktopInput=[&](bool allowed) {
        if(!allowed) {
            resetPointer(); textInputFocus.cancel();
            if(!physicalPaused) { keyboard.releaseModifiers(); keyboard.resetPointer(); screenStick.reset(); }
        }
        physicalPaused=!allowed;
    };
    auto resetAims=[&]() { for(auto& aim:handAims) aim.reset(); leftPointer.hide(); rightPointer.hide(); };
    auto persistInput=[&]() {
        if(!settings.saveInteraction(applicationSettingsFile(root))) std::cerr << "Cannot save input preferences; changes remain active for this session.\n";
        window.setSettings(settings,capture.desktopRect());
    };
    auto applyQuality=[&](int oldFps,int oldResolution,float oldScale) {
        if(oldResolution!=settings.resolutionHeight || oldScale!=settings.scale) {
            if(textureSubmitted) { vr::VROverlay()->ClearOverlayTexture(overlay.handle); textureSubmitted=false; }
            try { capture.configureRendering(settings); }
            catch(const std::exception& error) {
                settings.scale=oldScale; settings.resolutionHeight=oldResolution;
                std::cerr << "Quality adjustment could not be applied; previous quality retained: " << error.what() << '\n';
            }
            if(captureReady && capture.texture()) {

                Overlay::submit(overlay.handle,capture,"Apply desktop quality",loggedOverlayMode);
                submittedRevision=capture.revision(); textureSubmitted=true;
            }
            nextCapture=Clock::now();
        }
        if(oldFps!=settings.fps) nextCapture=Clock::now();
        if(!settings.savePanel(applicationSettingsFile(root))) std::cerr << "Cannot save settings; changes remain active for this session.\n";
        window.setSettings(settings,capture.desktopRect());
    };
    auto changeMode=[&]() { settings.touchMode=!settings.touchMode; resetPointer(); persistInput(); std::cout << "Touch scroll mode: " << settings.touchMode << '\n'; };
    auto toggleKeyboard=[&]() {
        textInputFocus.cancel();
        if(!shown || !frameHead || !onApplicationDesktop()) return;
        resetPointer(); grabbing=false; grabTarget=-1; grabLatch.update(false,false); screenStick.reset(); keyboard.toggle(*frameHead);
        resetAims();
    };
    auto setVisible=[&](bool value) {
        if(!value) textInputFocus.cancel();
        keyboard.setDesktopVisible(value);
        if(shown==value) return;
        if(!value) {
            resetPointer(); resetAims(); barClick.update(false,false); handSelection.reset();
            grabbing=false; grabTarget=-1; grabLatch.update(false,false); toolbar.hide(); desktopStatus.hide(); settingsPanel.hide(); settingsClick.update(false,false);
            screenStick.reset();
        }
        if(value) checkOverlay(vr::VROverlay()->ShowOverlay(overlay.handle),"Show desktop");
        else vr::VROverlay()->HideOverlay(overlay.handle);
        shown=value;
    };
    auto recenter=[&]() {
        if(pinned && positioned) return;
        if(const auto& head=frameHead) {
            screen=desktop::inFront(*head,settings.distance,settings.pitch,settings.yaw,settings.roll); positioned=true;
            hud.anchor(*head,screen);
        }
        else positioned=false;
        grabbing=false; grabTarget=-1; resetPointer(); resetAims(); screenStick.reset();
    };
    auto syncScreen=[&](const std::optional<desktop::Transform>& head) {
        if(!head) return;
        if(wanted && !positioned) {
            screen=desktop::inFront(*head,settings.distance,settings.pitch,settings.yaw,settings.roll); positioned=true;
            hud.anchor(*head,screen);
        }
        if(positioned && !(grabbing && grabTarget==0)) hud.update(head,screen);
    };
    auto toggleHud=[&]() {
        const auto& head=frameHead;
        syncScreen(head);
        hud.setEnabled(!hud.enabled());
        if(hud.enabled()) {
            pinned=false;
            if(head && positioned) hud.anchor(*head,screen);
        }
        grabbing=false; grabTarget=-1; grabLatch.update(false,false);
        resetPointer(); resetAims(); keyboard.resetPointer(); screenStick.reset();
        std::cout << "HUD attachment: " << hud.enabled() << '\n';
    };
    auto toggle=[&]() {
        wanted=!wanted;
        if(wanted) { if(!hud.enabled() || !positioned) recenter(); }
        else setVisible(false);
    };
    auto surfaces=[&](float height) {
        return std::array<desktop::InputSurface,4>{{{screen,settings.width,height,desktop::pointerSurfaceEnabled(0,pointerEnabled)},
            {Toolbar::pose(screen,settings.width,height,collapsed),desktop::ToolbarLayout::width(settings.width,collapsed),Toolbar::height(settings.width)},
            {keyboard.placement().pose,keyboard.placement().width,keyboard.surfaceHeight(),keyboard.isActive() && desktop::pointerSurfaceEnabled(2,pointerEnabled)},
            {desktop::SettingsLayout::pose(screen),desktop::SettingsLayout::width(settings.width),desktop::SettingsLayout::height(settings.width),settingsOpen}}};
    };
    controller.update(); // Initialize passive actions, including aim poses, without capturing game input.
    while(running) {
        auto now=Clock::now();
        float elapsed=std::max(0.f,std::chrono::duration<float>(now-previous).count()); previous=now;
        float dt=std::min(elapsed,.05f);
        // Quit has priority over hotkeys, input injection, capture and rendering.
        vr::VREvent_t event{};
        vr::VROverlayHandle_t eventOverlay=vr::k_ulOverlayHandleInvalid;
        // This SDK drains system and all owned overlay queues together, avoiding
        // a separate IPC round trip for each mostly-empty overlay every tick.
        while(running && vr::VRSystem()->PollNextEventWithPoseAndOverlays(
                vr::TrackingUniverseStanding,&event,sizeof(event),nullptr,&eventOverlay)) {
            if(handleQuitEvent(event,shutdown)) break;
            if((event.trackedDeviceIndex==vr::k_unTrackedDeviceIndex_Hmd &&
                (event.eventType==vr::VREvent_TrackedDeviceActivated || event.eventType==vr::VREvent_TrackedDeviceDeactivated ||
                 event.eventType==vr::VREvent_TrackedDeviceUpdated)) ||
               (event.eventType==vr::VREvent_PropertyChanged && event.data.property.prop==vr::Prop_DisplayFrequency_Float))
                nextRefreshCheck=now;
            if(event.eventType==vr::VREvent_ChaperoneUniverseHasChanged || event.eventType==vr::VREvent_SeatedZeroPoseReset) {
                hud.resetTrackingSpace();
                positioned=false; keyboard.close(); keyboard.placement().positioned=false; resetPointer(); resetAims(); grabbing=false; grabTarget=-1; grabLatch.update(false,false);
                screenStick.reset();
            }
        }
        if(!running) break;
        // Refresh only once per second (or on a device/property event), keeping
        // SteamVR property IPC out of the input/capture path on most ticks.
        if(now>=nextRefreshCheck) {
            nextRefreshCheck=now+std::chrono::seconds(1);
            const auto oldRate=settings.effectiveFps();
            const float detected=desktop::detectedHeadsetRefreshRate(vr::VRSystem());
            if(detected!=settings.headsetRefreshHz) {
                settings.headsetRefreshHz=detected;
                if(oldRate!=settings.effectiveFps()) nextCapture=now;
                window.setSettings(settings,capture.desktopRect());
            }
        }
        if(now>=nextStatusClock) {
            GetLocalTime(&localTime); nextStatusClock=now+std::chrono::seconds(1);
        }
        statusSnapshot=desktopStatusState.sample(vr::VRSystem(),localTime,now);
        serviceAdministrator(administratorInput,window,[&](){resetPointer(); keyboard.releaseModifiers(); keyboard.resetPointer();});
        serviceIntegration(setup,settings,window,root,&notifications);
        serviceUpdater(updater,window);
        if(!running) break;
        if(auto edited=window.takeSettings()) {
            int oldFps=settings.fps,oldResolution=settings.resolutionHeight; float oldScale=settings.scale;
            const bool interactionChanged=settings.touchMode!=edited->touchMode || settings.stabilization!=edited->stabilization ||
                settings.deadzonePx!=edited->deadzonePx || settings.smoothingMs!=edited->smoothingMs ||
                settings.fps!=edited->fps || settings.resolutionHeight!=edited->resolutionHeight || settings.scale!=edited->scale;
            settings.touchMode=edited->touchMode; settings.stabilization=edited->stabilization;
            settings.deadzonePx=edited->deadzonePx; settings.smoothingMs=edited->smoothingMs;
            settings.fps=edited->fps; settings.resolutionHeight=edited->resolutionHeight; settings.scale=edited->scale;
            settings.languageChoice=edited->languageChoice;
            desktop::i18n::setLanguageChoice(settings.languageChoice);
            const auto language=desktop::i18n::language();
            if(panelLanguage!=language) {
                toolbar.setLanguage(language); settingsPanel.setLanguage(language);
                keyboard.setLanguage(language); notificationPanel.setLanguage(language);
                panelLanguage=language;
            }
            if(interactionChanged) { resetPointer(); resetAims(); keyboard.resetPointer(); }
            applyQuality(oldFps,oldResolution,oldScale);
        }
        bool ownDesktop=onApplicationDesktop();
        // Reconcile releases missed on the lock/UAC desktop without clearing
        // real buttons still held. Returning never resumes input automatically.
        if(ownDesktop && !previousOwnDesktop) physicalInput.resetHeld();
        previousOwnDesktop=ownDesktop;
        auto earlyPhysicalState=physicalInput.snapshot();
        if(!ownDesktop) earlyPhysicalState.ready=false;
        pauseDesktopInput(inputPriority.observe(!settings.touchMode,earlyPhysicalState,GetTickCount64()));
        bool dashboard=vr::VROverlay()->IsDashboardVisible();
        keyboard.poll(ownDesktop && wanted && !dashboard);
        if(grabTarget==2 && !keyboard.canGrab()) { grabbing=false; grabTarget=-1; grabLatch.update(false,false); screenStick.reset(); }
        if(!running) break;
        frameHead=headPose();
        window.setStatus(frameHead?DesktopStatus::Ready:DesktopStatus::WaitingHeadset);
        const auto& head=frameHead;
        syncScreen(head);
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if(msg.message==WM_QUIT) running=false;
            if(msg.message!=WM_HOTKEY) continue;
            if(pinned && (msg.wParam==Recenter || (msg.wParam>=Narrower && msg.wParam<=YawRight))) continue;
            switch(msg.wParam) {
            case Toggle: gripShortcut.reset(); toggle(); break;
            case Recenter: recenter(); break;
            case HeadLock: toggleHud(); break;
            case Narrower: settings.width=std::max(.3f,settings.width-.1f); break;
            case Wider: settings.width=std::min(6.f,settings.width+.1f); break;
            case Nearer: settings.distance=std::max(.25f,settings.distance-.1f); recenter(); break;
            case Farther: settings.distance=std::min(10.f,settings.distance+.1f); recenter(); break;
            case RollLeft: settings.roll-=5; screen=desktop::multiply(screen,desktop::rotation(0,0,-5)); break;
            case RollRight: settings.roll+=5; screen=desktop::multiply(screen,desktop::rotation(0,0,5)); break;
            case PitchUp: settings.pitch-=5; screen=desktop::multiply(screen,desktop::rotation(-5,0,0)); break;
            case PitchDown: settings.pitch+=5; screen=desktop::multiply(screen,desktop::rotation(5,0,0)); break;
            case YawLeft: settings.yaw-=5; screen=desktop::multiply(screen,desktop::rotation(0,-5,0)); break;
            case YawRight: settings.yaw+=5; screen=desktop::multiply(screen,desktop::rotation(0,5,0)); break;
            case Quit: running=false; break;
            case TouchMode: changeMode(); break;
            case Keyboard: toggleKeyboard(); break;
            case Stabilize: settings.stabilization=!settings.stabilization; resetPointer(); resetAims(); persistInput(); break;
            }
            if(msg.wParam>=Narrower && msg.wParam<=YawRight) {
                if(head && positioned) hud.anchor(*head,screen);
                resetPointer(); resetAims(); grabbing=false; grabTarget=-1; grabLatch.update(false,false);
                screenStick.reset();
            }
        }
        if(!running) break;
        bool inputAvailable=vr::VRSystem()->IsInputAvailable();
        syncScreen(head);
        bool controlsActive=shown && wanted && head.has_value() && ownDesktop && !dashboard && inputAvailable;
        std::array<std::optional<desktop::Transform>,2> handPoses{};
        // Hidden/unavailable panels have no ray targets. Digital global grip
        // actions below still update at the same rate so summoning stays responsive.
        if(controlsActive) handPoses={controller.pose(0),controller.pose(1)};
        if(!inputAvailable || (!handPoses[0] && !handPoses[1])) keyboard.releaseModifiers();
        // Query current aim poses before assigning priority. Keep precisely these poses
        // for this input frame so the hit test and the consumed controls agree.
        auto captureRect=capture.desktopRect();
        float inputHeight=settings.width*float(captureRect.height)/float(std::max(1,captureRect.width));
        if(grabbing && handSelection.activeHand()>=0 && handPoses[size_t(handSelection.activeHand())]) {
            auto pose=desktop::multiply(*handPoses[size_t(handSelection.activeHand())],grabOffset);
            if(grabTarget==0 && !pinned) { screen=pose; if(head) hud.anchor(*head,screen); }
            else if(grabTarget==2 && keyboard.canGrab())
                keyboard.placement().grab(*handPoses[size_t(handSelection.activeHand())],grabOffset,{},0,settings.grabResizeSpeed,settings.grabDistanceSpeed);
        }
        auto inputSurfaces=surfaces(inputHeight);
        std::array<bool,2> captured{};
        for(size_t i=0;i<2;++i) captured[i]=desktop::capturesController(controlsActive,handPoses[i],inputSurfaces);
        bool inputUpdated=controller.update(captured);
        desktop::GripResult grip;
        if(inputUpdated && ownDesktop && !dashboard && inputAvailable && head) {
            grip=gripShortcut.update({controller.grip(0),controller.grip(1)},std::chrono::duration<double>(now.time_since_epoch()).count());
            if(grip.shortcutActive) {
                textInputFocus.cancel();
                resetPointer(); resetAims(); barClick.update(false,false); handSelection.reset();
                settingsClick.update(false,false);
                keyboard.resetPointer();
                grabbing=false; grabTarget=-1; grabLatch.update(false,false); screenStick.reset();
            }
            if(grip.toggle) toggle();
        } else gripShortcut.reset();
        syncScreen(head);
        bool active=wanted && positioned && head.has_value() && ownDesktop && !dashboard;
        notificationPanel.update(notifications,!wanted && head.has_value() && ownDesktop && !dashboard);
        if(!active) {
            setVisible(false); mouse.release(); stickScroll.reset();
            if(captured[0] || captured[1]) controller.update();
            if(textureSubmitted) { vr::VROverlay()->ClearOverlayTexture(overlay.handle); textureSubmitted=false; }
            if(captureAttempted) { capture.resetDuplication(); captureReady=false; captureAttempted=false; }
            shutdown.waitForQuit(10); continue;
        }
        if(now>=nextCapture) {
            captureAttempted=true;
            captureReady=capture.update();
            const auto frameInterval=desktop::captureFrameInterval(settings.fps,settings.headsetRefreshHz);
            nextCapture+=frameInterval;
            if(nextCapture<=now) nextCapture=now+frameInterval;
            if(captureReady && (!textureSubmitted || submittedRevision!=capture.revision())) {

                Overlay::submit(overlay.handle,capture,"Submit desktop texture",loggedOverlayMode);
                submittedRevision=capture.revision(); textureSubmitted=true;
            }
        }
        if(!captureReady) {
            setVisible(false);
            if(captured[0] || captured[1]) controller.update();
            mouse.release();
            if(textureSubmitted) { vr::VROverlay()->ClearOverlayTexture(overlay.handle); textureSubmitted=false; }
            shutdown.waitForQuit(10); continue;
        }
        auto rect=capture.desktopRect();
        float height=settings.width*float(rect.height)/float(rect.width);
        std::array<desktop::HandActivity,2> activities{};
        if(inputUpdated && controlsActive && !grip.shortcutActive) for(int i=0;i<2;++i) {
            auto& activity=activities[size_t(i)];
            auto& pose=handPoses[size_t(i)];
            activity.tracked=pose.has_value();
            if(pose) {
                activity.aimed=desktop::capturesController(true,pose,surfaces(height));
                activity.buttons={controller.left(i),controller.right(i),grip.grab[size_t(i)],controller.touchMode(i),controller.keyboard(i),controller.recenter(i)};
                activity.stick=controller.stick(i);
            }
        }
        auto choice=handSelection.update(activities);
        if(choice.changed) {
            resetPointer(); barClick.update(false,false); grabLatch.update(false,false);
            settingsClick.update(false,false);
            grabbing=false; grabTarget=-1; screenStick.reset();
            // Only an observed fresh press may arm on handoff; already-held buttons remain blocked.
            mouse.armForFreshPress(choice.pressed[desktop::Primary],choice.pressed[desktop::Secondary]);
            if(choice.pressed[desktop::Primary]) {
                touchGesture.armForFreshPress(); barClick.update(true,false); settingsClick.update(true,false);
            }
            if(choice.pressed[desktop::Grab]) grabLatch.update(true,false);
            if(choice.stickPressed) screenStick.armForFreshMovement();
        }
        bool aimed=choice.hand>=0 && activities[size_t(choice.hand)].aimed;
        if(aimed && choice.pressed[desktop::Mode]) changeMode();
        if(aimed && choice.pressed[desktop::Keyboard]) toggleKeyboard();
        if(aimed && choice.pressed[desktop::Recenter]) recenter();
        auto hand=choice.hand>=0 && activities[size_t(choice.hand)].tracked ? handPoses[size_t(choice.hand)] : std::nullopt;
        desktop::HandActivity selected=hand ? activities[size_t(choice.hand)] : desktop::HandActivity{};
        auto selectedHit=desktop::nearestSurface(hand,surfaces(height));
        bool canGrab=(selectedHit.surface==2 && keyboard.canGrab()) || (selectedHit.surface==0 && !pinned);
        auto grabState=selected.buttons[desktop::Grab];
        auto grabEdge=grabLatch.update(hand.has_value() && grabState.has_value() && (grabbing || canGrab),grabState.value_or(false));
        if(grabEdge==desktop::ClickLatch::Edge::Up) { grabbing=false; grabTarget=-1; }
        if(grabEdge==desktop::ClickLatch::Edge::Down && hand) {
            grabTarget=selectedHit.surface;
            grabOffset=desktop::multiply(desktop::inverse(*hand),grabTarget==2?keyboard.placement().pose:screen);
            grabbing=true; resetPointer(); keyboard.resetPointer();
        }
        auto stick=screenStick.update(grabbing,selected.stick,settings.grabStickDeadzone);
        if(grabbing && hand) {
            float previousDepth=grabOffset.m[2][3];
            if(grabTarget==2) keyboard.placement().grab(*hand,grabOffset,stick.grab,dt,settings.grabResizeSpeed,settings.grabDistanceSpeed);
            else {
                desktop::adjustGrab(grabOffset,settings.width,stick.grab,dt,settings.grabResizeSpeed,settings.grabDistanceSpeed);
                screen=desktop::multiply(*hand,grabOffset);
            }
            if(grabTarget==0 && head) hud.anchor(*head,screen);
            if(grabTarget==0 && head && previousDepth!=grabOffset.m[2][3]) {
                float dx=screen.m[0][3]-head->m[0][3],dy=screen.m[1][3]-head->m[1][3],dz=screen.m[2][3]-head->m[2][3];
                settings.distance=std::clamp(std::sqrt(dx*dx+dy*dy+dz*dz),.25f,10.f);
            }
        }
        height=settings.width*float(rect.height)/float(rect.width);
        screenPlacement.position(overlay.handle,screen,hud.enabled()?head:std::nullopt,"Position screen",hud.relativePose());
        screenPlacement.width(overlay.handle,settings.width,"Resize screen");
        setVisible(true);
        float radius=settings.stabilization ? settings.deadzonePx : 0;
        auto currentSurfaces=surfaces(height);
        std::array<desktop::SurfaceHit,2> hits{};
        for(size_t i=0;i<2;++i) {
            auto raw=activities[i].tracked?desktop::nearestSurface(handPoses[i],currentSurfaces):desktop::SurfaceHit{};
            hits[i]=handAims[i].update(raw,dt,radius,settings.smoothingMs,float(rect.width),settings.width,currentSurfaces);
        }
        auto hit=choice.hand>=0?hits[size_t(choice.hand)]:desktop::SurfaceHit{};
        auto uv=hit.surface==0?std::optional<desktop::Vec2>{hit.uv}:std::nullopt;
        auto barUv=hit.surface==1 && !grabbing?std::optional<desktop::Vec2>{hit.uv}:std::nullopt;
        int hovered=-1;
        if(barUv) hovered=desktop::ToolbarLayout::button(*barUv,collapsed);
        auto trigger=selected.buttons[desktop::Primary];
        bool layoutChanged=false;
        if(barClick.update(hovered>=0 && trigger.has_value(),trigger.value_or(false))==desktop::ClickLatch::Edge::Down) {
            resetPointer();
            switch(hovered) {
            case 0: changeMode(); break;
            case 1: pinned=!pinned; if(pinned) hud.setEnabled(false); grabbing=false; grabTarget=-1; grabLatch.update(false,false); break;
            case 2: toggleKeyboard(); break;
            case desktop::ToolbarLayout::SettingsIndex: settingsOpen=!settingsOpen; settingsClick.update(false,false); break;
            case desktop::ToolbarLayout::PointerIndex:
                pointerEnabled=!pointerEnabled; resetAims(); keyboard.releaseModifiers(); keyboard.resetPointer();
                grabbing=false; grabTarget=-1; grabLatch.update(false,false); screenStick.reset(); break;
            case desktop::ToolbarLayout::RecenterIndex: recenter(); break;
            case desktop::ToolbarLayout::HudIndex: toggleHud(); break;
            case desktop::ToolbarLayout::ToggleIndex: collapsed=!collapsed; resetAims(); barClick.update(false,false); break;
            }
            layoutChanged=hovered==1 || hovered==2 || hovered==desktop::ToolbarLayout::SettingsIndex || hovered==desktop::ToolbarLayout::PointerIndex || hovered==desktop::ToolbarLayout::RecenterIndex || hovered==desktop::ToolbarLayout::HudIndex || hovered==desktop::ToolbarLayout::ToggleIndex;
        }
        int settingsHover=hit.surface==3 && settingsOpen && !grabbing?desktop::SettingsLayout::hit(hit.uv):-1;
        if(settingsClick.update(!layoutChanged && settingsHover>=0 && trigger.has_value(),trigger.value_or(false))==desktop::ClickLatch::Edge::Down) {
            resetPointer(); keyboard.resetPointer();
            if(settingsHover==desktop::SettingsLayout::Close) { settingsOpen=false; layoutChanged=true; }
            else {
                int oldFps=settings.fps,oldResolution=settings.resolutionHeight; float oldScale=settings.scale;
                desktop::adjustSettings(settings,settingsHover);
                resetAims();
                applyQuality(oldFps,oldResolution,oldScale);
            }
        }
        if(layoutChanged) {
            // Rebuild visual hits on the next frame; never place an old UV on resized/collapsed geometry.
            hits={}; uv.reset(); barUv.reset(); hit={}; hovered=-1;
            screenPlacement.position(overlay.handle,screen,hud.enabled()?head:std::nullopt,"Reposition screen",hud.relativePose());
        }
        auto hudHead=hud.enabled()?head:std::nullopt;
        auto hudRelative=hud.relativePose();
        desktopStatus.update(screen,settings.width,height,statusSnapshot,hudHead,
            hudRelative?std::optional<desktop::Transform>{desktop::DesktopStatusLayout::pose(*hudRelative,settings.width,height)}:std::nullopt);
        toolbar.update(Toolbar::pose(screen,settings.width,height,collapsed),settings.width,settings.touchMode,settings.stabilization,settings.deadzonePx,hovered,pinned,collapsed,hud.enabled(),hudHead,
            hudRelative?std::optional<desktop::Transform>{Toolbar::pose(*hudRelative,settings.width,height,collapsed)}:std::nullopt,settingsOpen,pointerEnabled);
        if(!loggedLiveDiag && shown && textureSubmitted && capture.texture()) {
            if(!firstShownAt) firstShownAt=now;
            else if(now-*firstShownAt>=std::chrono::seconds(2)) {
                Overlay::inspectCompositorTexture("screen-live",overlay.handle,capture.device(),capture.texture(),capture.texture());
                Overlay::inspectCompositorTexture("toolbar-live",toolbar.handle(),capture.device(),capture.texture());
                loggedLiveDiag=true;
            }
        }
        if(settingsOpen) settingsPanel.update(settings,rect,layoutChanged?-1:settingsHover,screen,hudHead,hudRelative);
        else settingsPanel.hide();
        std::array<desktop::KeyboardPointerSample,2> keyboardHands{};
        std::array<bool,2> keyboardTargets{};
        for(size_t i=0;i<keyboardHands.size();++i) {
            keyboardTargets[i]=hits[i].surface==2 && pointerEnabled && !grabbing && !layoutChanged && keyboard.isActive();
            if(keyboardTargets[i]) keyboardHands[i].uv=hits[i].uv;
            keyboardHands[i].trigger=activities[i].buttons[desktop::Primary];
        }
        auto keyUv=choice.hand>=0?keyboardHands[size_t(choice.hand)].uv:std::nullopt;
        bool controlsNeutral=controlsActive && pointerEnabled && !grabbing && !grip.shortcutActive &&
            desktop::neutralForPhysicalHandover(activities,choice.hand);
        // Deferred ups must complete before another VR down can own that key.
        controlsNeutral=controlsNeutral && (!inputPriority.paused() || (mouse.inputReleased() && keyboard.inputReleased()));
        auto physicalState=physicalInput.snapshot();
        const bool resumePress=pointerEnabled && !grabbing && !grip.shortcutActive &&
            desktop::resumePressOnTarget(choice,uv.has_value(),keyboardTargets);
        bool desktopInputAllowed=inputPriority.update(!settings.touchMode,physicalState,GetTickCount64(),controlsNeutral,resumePress,resumePress);
        pauseDesktopInput(desktopInputAllowed);
        keyboard.interact(keyboardHands,desktopInputAllowed);
        if(keyboard.takeGeometryChange()) {
            // A local expand/resize control changes the UV mapping. Discard
            // this frame's old hits so neither hand points or clicks through
            // a key at its previous location while the panel is resized.
            resetAims(); hits={}; uv.reset(); barUv.reset(); keyUv.reset(); hit={};
            mouse.release(); touchGesture.reset();
            grabbing=false; grabTarget=-1; grabLatch.update(false,false); screenStick.reset();
        }
        keyboard.update();
        auto displaySurfaces=surfaces(height);
        auto pointerRelative=[&](const desktop::SurfaceHit& pointerHit)->std::optional<desktop::Transform> {
            if(!hudRelative) return {};
            if(pointerHit.surface==0) return hudRelative;
            if(pointerHit.surface==1) return Toolbar::pose(*hudRelative,settings.width,height,collapsed);
            if(pointerHit.surface==3) return desktop::SettingsLayout::pose(*hudRelative);
            return {};
        };
        leftPointer.update(hits[0],displaySurfaces,activities[0].buttons[desktop::Primary].value_or(false),hudHead,pointerRelative(hits[0]));
        rightPointer.update(hits[1],displaySurfaces,activities[1].buttons[desktop::Primary].value_or(false),hudHead,pointerRelative(hits[1]));
        // A physical event arriving during panel rendering also wins this frame.
        desktopInputAllowed=desktopInputAllowed && inputPriority.observe(!settings.touchMode,physicalInput.snapshot(),GetTickCount64());
        pauseDesktopInput(desktopInputAllowed);
        bool eligible=desktopInputAllowed && pointerEnabled && uv.has_value() && !barUv && !keyUv && hit.surface!=3 && !grabbing && inputAvailable;
        if(eligible) {
            if(settings.flipPointerY) uv->y=1-uv->y;
            auto stable=desktop::desktopPixel(*uv,rect);
            auto right=selected.buttons[desktop::Secondary];
            desktop::TouchResult gesture;
            if(settings.touchMode) gesture=touchGesture.update(!right.value_or(false),trigger,stable,elapsed,
                settings.swipeThresholdPx,settings.swipePixelsPerNotch,settings.naturalScroll,settings.tapMaxMs,settings.holdToDragMs,desktop::isWindowDragPoint);
            else { touchGesture.reset(); gesture.cursor=stable; }
            eligible=settings.touchMode?applyTouchMouse(mouse,gesture,right):mouse.move(gesture.cursor);
            if(eligible) {
                if(!settings.touchMode) mouse.buttons(true,trigger,right);
                if(!gesture.held) {
                    mouse.wheel(stickScroll.update(stick.scroll,settings.scrollSpeed,dt));
                } else stickScroll.reset();
            } else resetPointer();
        } else resetPointer();
        // Inspect only completed desktop clicks, asynchronously. Never query
        // another application's accessibility provider on the render thread.
        auto clicked=mouse.takeLeftClick();
        bool autoKeyboard=desktopInputAllowed && controlsActive && pointerEnabled && !grabbing && !grip.shortcutActive && !keyboard.isOpen();
        if(!autoKeyboard || trigger.value_or(false)) textInputFocus.cancel();
        else {
            if(clicked) textInputFocus.requestClick(*clicked);
            if(textInputFocus.consumeOpenRequest()) toggleKeyboard();
        }
        shutdown.waitForQuit(5);
    }
    // Window/keyboard exit sets running directly. Arm the same cleanup deadline
    // as a SteamVR quit before releasing input or destroying driver resources.
    shutdown.requestQuit();
    mouse.release(); setVisible(false);
    saveFinalPreferences(window,root);
    return 0;
    } catch(const RuntimeClosing&) {
        saveFinalPreferences(window,root);
        return 0;
    } catch(const std::exception& error) {
        std::cerr << "ERROR: " << error.what() << '\n';
        window.setStatus(DesktopStatus::Error,errorText(error.what()));
        while(running) { savePendingPreferences(settings,window,root,administratorInput,setup,updater); shutdown.waitForQuit(100); }
        saveFinalPreferences(window,root);
        return 1;
    }
}
}

int wmain(int argc,wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try {
        // Strip the optional explicit file before existing internal-command
        // argument validation. Fixture processes can keep their data isolated.
        std::vector<wchar_t*> arguments{argv[0]};
        bool explicitSettings=false;
        for(int i=1;i<argc;++i) {
            if(std::wstring_view(argv[i])==L"--settings-file") {
                if(explicitSettings || i+1>=argc) return 2;
                setApplicationSettingsFileOverride(argv[++i]); explicitSettings=true;
            } else arguments.push_back(argv[i]);
        }
        argc=int(arguments.size()); arguments.push_back(nullptr); argv=arguments.data();
        initializeDiagnosticConsole(argc>1?std::wstring_view(argv[1]):std::wstring_view{});
        SetConsoleCtrlHandler(consoleSignal,TRUE);
        auto root=executableDirectory();
        std::wstring mode=argc>1?argv[1]:L"";
        if(mode==L"--restart-after") {
            if(argc!=3 && !(argc==4 && std::wstring_view(argv[3])==L"--identity")) return 2;
            wchar_t* end=nullptr; const auto parent=wcstoul(argv[2],&end,10);
            if(!parent || parent==GetCurrentProcessId() || !end || *end) return 2;
            WinHandle process(OpenProcess(SYNCHRONIZE,FALSE,DWORD(parent)));
            if(process.get()) { if(WaitForSingleObject(process.get(),10000)!=WAIT_OBJECT_0) return 3; }
            else if(GetLastError()!=ERROR_INVALID_PARAMETER) return 3;
            mode=L"--desktop";
        }
        if((mode==L"--register-notifications" || mode==L"--enable-notifications" || mode==L"--notification-status-gui") &&
           !notificationSetupOwnerGuard(argc,argv)) return 3;
        // Input helpers use only their authenticated parent/channel. In
        // particular, a scheduled elevated helper must not initialize a
        // different account's preferences or escape an isolated fixture.
        if(mode==L"--admin-receipt-target") {
            if(argc!=4) return 2;
            wchar_t* end=nullptr; auto parent=wcstoul(argv[2],&end,10);
            if(!parent || !end || *end) return 2;
            FreeConsole();
            return runAdministratorReceiptTarget(DWORD(parent),argv[3]);
        }
        if(mode==L"--input-helper" || mode==L"--input-helper-fixture") {
            if(argc!=4) return 2;
            wchar_t* end=nullptr; auto parent=wcstoul(argv[2],&end,10);
            if(!parent || !end || *end) return 2;
            FreeConsole();
            return runInputHelper(DWORD(parent),argv[3],mode==L"--input-helper-fixture");
        }
        const auto settingsPath=applicationSettingsFile(root);
        auto settings=Settings::load(settingsPath);
        desktop::i18n::setLanguageChoice(settings.languageChoice);
        if(mode==L"--desktop-window-test") return desktopWindowSelfTest(root);
        if(mode==L"--desktop-repaint-test") return desktopRepaintSelfTest(root);
        if(mode==L"--text-input-focus-test") return textInputFocusSelfTest();
        if(mode==L"--physical-input-test") return physicalInputSelfTest();
        if(mode==L"--admin-receipt-test") return administratorReceiptSelfTest(root);
        if(mode==L"--admin-window-test") return administratorWindowSelfTest(root);
        if(mode==L"--input-helper-test") return inputHelperSelfTest();
        if(mode==L"--setup-diagnose") {
            DWORD requested=0,size=sizeof(requested);
            RegGetValueW(HKEY_CURRENT_USER,L"Software\\OVRDesktop\\Setup",L"NotificationConsentRequested",RRF_RT_REG_DWORD,nullptr,&requested,&size);
            std::cout << "Automatic notifications: supported=" << notificationRegistrationSupported() << ", enabled=" << settings.notifications
                << ", identityMatches=" << notificationRegistrationMatches(root) << ", consentAttempted=" << requested << "\n";
            return 0;
        }
        if(mode==L"--settings-status") {
            std::wcout << L"Settings file: " << settingsPath.wstring() << L"\n"
                << L"language=" << desktop::i18n::languageCode(settings.languageChoice)
                << L"; touch_mode=" << settings.touchMode << L"; stabilization=" << settings.stabilization
                << L"; deadzone_px=" << settings.deadzonePx << L"; smoothing_ms=" << settings.smoothingMs
                << L"; fps=" << settings.fps << L"; effective_fps=" << settings.effectiveFps()
                << L"; resolution_height=" << settings.resolutionHeight
                << L"; scale=" << settings.scale << L"; notifications=" << settings.notifications << L"\n";
            return 0;
        }
        if(mode==L"--enable-admin-input" || mode==L"--disable-admin-input") return setAdministratorInput(root,mode==L"--enable-admin-input",settingsPath);
        bool identityActivation=false;
        for(int i=2;i<argc;++i) if(std::wstring_view(argv[i])==L"--identity") identityActivation=true;
        if(mode==L"--register-notifications") { FreeConsole(); return registerNotifications(root); }
        if(mode==L"--setup-notifications") { FreeConsole(); return configureNotifications(root); }
        if(mode==L"--notification-status-gui") return notificationStatusGui();
        if(mode==L"--startup-status-gui" || mode==L"--startup-enable-gui" || mode==L"--startup-disable-gui") {
            try {
                if(!vr::VR_IsRuntimeInstalled() || steamVrProcesses(runtimeDirectory(),false).empty()) return 4;
                Runtime runtime(vr::VRApplication_Utility);
                auto* apps=vr::VRApplications();
                if(mode==L"--startup-status-gui") {
                    if(!apps->IsApplicationInstalled(ApplicationKey) || !apps->GetApplicationAutoLaunch(ApplicationKey)) return 3;
                    const auto registered=std::filesystem::u8path(applicationProperty(vr::VRApplicationProperty_BinaryPath_String)).lexically_normal();
                    const auto current=std::filesystem::absolute(root/L"OVRDesktop.exe").lexically_normal();
                    return _wcsicmp(registered.c_str(),current.c_str())==0 && applicationProperty(vr::VRApplicationProperty_Arguments_String)=="--background"?0:3;
                }
                if(mode==L"--startup-enable-gui") { registerApplication(root); setAutoLaunch(true); }
                else if(apps->IsApplicationInstalled(ApplicationKey)) setAutoLaunch(false);
                return 0;
            } catch(...) { return 3; }
        }
        if(mode==L"--help") {
            std::cout << "OVRDesktop [--background | --enable-autostart | --disable-autostart | --startup-status | --diagnose | --capture-test | --cursorless-capture-test | --capture-pipeline-test | --capture-benchmark | --desktop-repaint-test | --panel-test | --vr-smoke | --ui-preview | --help]\nSettings: LocalAppData/OVRDesktop/settings.ini (legacy directory settings migrate once).\n"
                << "--settings-status reports the saved preferences; --settings-file <absolute path> selects an explicit configuration.\n"
                << "--enable-autostart permanently registers this directory and enables SteamVR auto-launch.\n"
                << "--enable-admin-input enables the optional elevated input helper; --disable-admin-input disables it.\n"
                << "--disable-autostart disables auto-launch; --startup-status reports the registered executable.\n"
                << "--capture-test captures adapter 0 for up to 3 seconds without SteamVR or input injection.\n"
                << "--cursorless-capture-test verifies cursor exclusion, live quality changes and capture restart without SteamVR or input injection.\n"
                << "--desktop-repaint-test checks real button pixels after minimize/restore in an isolated window.\n"
                << "--capture-pipeline-test compares exact GPU pixels with the previous full-render path on synthetic images.\n"
                << "--capture-benchmark measures six seconds of live capture after warmup, without SteamVR or input injection.\n"
                << "--panel-test verifies persistent toolbar and keyboard GPU redraws without SteamVR or input injection.\n"
                << "--notification-status checks Windows access; --enable-notifications requests access after package registration.\n"
                << "--notification-test sends one synthetic Windows toast and verifies app name/body delivery without SteamVR.\n"
                << "--vr-smoke initializes SteamVR and submits a hidden overlay; never injects mouse input.\n";
            return 0;
        }
        if(mode==L"--notification-status" || mode==L"--enable-notifications" || mode==L"--notification-test") {
            if(!identityActivation) if(auto activated=activateNotificationIdentity(mode,true)) {
                if(*activated==0 || *activated==3 || mode==L"--notification-test") {
                    std::ifstream report(root/(mode==L"--notification-test"?L"notification-test.txt":L"notification-status.txt"));
                    if(report) std::cout << report.rdbuf();
                }
                return *activated;
            }
            if(mode==L"--notification-test") return notificationSelfTest();
            return notificationSetup(mode==L"--enable-notifications",mode!=L"--enable-notifications");
        }
        if(mode==L"--enable-autostart" || mode==L"--disable-autostart" || mode==L"--startup-status") {
            Runtime runtime(vr::VRApplication_Utility);
            if(mode==L"--enable-autostart") { registerApplication(root); setAutoLaunch(true); }
            if(mode==L"--disable-autostart" && vr::VRApplications()->IsApplicationInstalled(ApplicationKey)) setAutoLaunch(false);
            printStartupStatus();
            return 0;
        }
        if(mode==L"--localization-preview") {
            for(size_t i=0;i<size_t(desktop::i18n::Language::Count);++i) {
                auto lang=desktop::i18n::Language(i);
                auto prefix=L"language-"+std::to_wstring(i);
                ToolbarCanvas bar(lang); bar.draw(true,true,6,-1,true,-1,{},false,true);
                bar.saveBmp(root/(prefix+L"-toolbar.bmp"));
                desktop::KeyboardLayout layout(lang); desktop::KeyboardModifiers mods;
                KeyboardCanvas keys(lang); keys.draw(layout,mods,-1,false,{},true);
                keys.saveBmp(root/(prefix+L"-keyboard.bmp"));
                SettingsCanvas options(lang); options.draw(settings,{0,0,1920,1080},-1); options.saveBmp(root/(prefix+L"-settings.bmp"));
            }
            std::cout << "Eight localized UI previews saved. No SteamVR or input injection.\n"; return 0;
        }
        if(mode==L"--ui-preview") {
            DesktopStatusCanvas status; status.draw({L"12:34",72}); status.saveBmp(root/L"desktop-status-battery.bmp");
            status.draw({L"12:34",std::nullopt}); status.saveBmp(root/L"desktop-status-clock.bmp");
            SettingsCanvas options; options.draw(settings,{0,0,1920,1080},-1); options.saveBmp(root/L"settings-preview.bmp");
            ToolbarCanvas canvas;
            canvas.draw(false,true,6,2,false,0); canvas.saveBmp(root/L"toolbar-mouse.bmp");
            canvas.draw(true,true,12,0,false,1); canvas.saveBmp(root/L"toolbar-touch.bmp");
            canvas.draw(true,true,8,desktop::ToolbarLayout::ToggleIndex,true,-1,{},true); canvas.saveBmp(root/L"toolbar-collapsed-source.bmp");
            canvas.draw(true,true,8,-1,false,-1,{},false,true); canvas.saveBmp(root/L"toolbar-hud.bmp");
            canvas.draw(false,true,6,-1,true,0); canvas.saveBmp(root/L"toolbar-grab.bmp");
            canvas.draw(false,true,6,2,false,0,PanelPointer::at(desktop::Vec2{474,50},ToolbarCanvas::Width,ToolbarCanvas::Height));
            canvas.saveBmp(root/L"toolbar-pointer.bmp");
            KeyboardCanvas keys; desktop::KeyboardLayout layout; desktop::KeyboardModifiers mods;
            keys.draw(layout,mods,16); keys.saveBmp(root/L"keyboard-lower.bmp");
            mods.shift=true; keys.draw(layout,mods,-1); keys.saveBmp(root/L"keyboard-shift.bmp");
            mods={true,false,true,true,true}; keys.draw(layout,mods,-1); keys.saveBmp(root/L"keyboard-held.bmp");
            keys.draw(layout,mods,16,false,PanelPointer::at(desktop::Vec2{262,158},KeyboardCanvas::Width,KeyboardCanvas::Height,true));
            keys.saveBmp(root/L"keyboard-pointer.bmp");
            keys.draw(layout,mods,-1,false,{},true); keys.saveBmp(root/L"keyboard-locked.bmp");
            mods={}; layout.setExpanded(false); keys.draw(layout,mods,-1); keys.saveBmp(root/L"keyboard-collapsed.bmp");
            layout.setExpanded(true); keys.draw(layout,mods,-1); keys.saveBmp(root/L"keyboard-expanded.bmp");
            NotificationCanvas toast; toast.draw({1,0,L"示例应用",L"收到一条新消息\n这里显示通知正文，5 秒后自动消失。"}); toast.saveBmp(root/L"notification-preview.bmp");
            std::cout << "Toolbar and custom keyboard previews saved beside executable. No SteamVR or input injection.\n"; return 0;
        }
        std::cout << "OVRDesktop prototype | Elevated: " << (elevated()?"yes":"no") << '\n';
        if(mode==L"--diagnose") {
            std::cout << "SteamVR installed: " << vr::VR_IsRuntimeInstalled() << " | HMD present: " << vr::VR_IsHmdPresent() << '\n';
            if(vr::VR_IsRuntimeInstalled() && !steamVrProcesses(runtimeDirectory(),false).empty()) {
                try {
                    Runtime runtime(vr::VRApplication_Utility);
                    settings.headsetRefreshHz=desktop::detectedHeadsetRefreshRate(vr::VRSystem());
                    if(const auto battery=desktop::detectedHeadsetBatteryPercent(vr::VRSystem()))
                        std::cout << "Headset battery: " << *battery << "%\n";
                    else std::cout << "Headset battery: unavailable\n";
                } catch(const std::exception& error) {
                    std::cerr << "Headset refresh detection unavailable: " << error.what() << '\n';
                }
            }
            for(int i=0;i<8;++i) { try { DesktopCapture::listOutputs(i); } catch(const std::exception&) { break; } }
            std::cout << "Settings: monitor=" << settings.monitor << ", fps=" << settings.fps
                << ", headset refresh Hz=" << settings.headsetRefreshHz
                << ", effective fps=" << settings.effectiveFps() << ", scale=" << settings.scale << '\n';
            return 0;
        }
        if(mode==L"--capture-test" || mode==L"--cursorless-capture-test") {
            DesktopCapture capture(0,settings);
            const bool cursorlessTest=mode==L"--cursorless-capture-test";
            if(cursorlessTest) {
                if(!CursorlessCapture::supported()) throw std::runtime_error("Cursorless Windows capture is unavailable");
                capture.showCursorMarker(false); capture.hideNativeCursor(true);
            }
            int frames=0; bool qualityTested=false,restartTested=false,recovered=false;
            const auto started=std::chrono::steady_clock::now();
            auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
            while(std::chrono::steady_clock::now()<deadline && running) {
                if(capture.update()) {
                    ++frames;
                    if(cursorlessTest) {
                        if(!capture.nativeCursorExcluded()) throw std::runtime_error("Capture unexpectedly included the native cursor");
                        if(restartTested) recovered=true;
                        const auto elapsed=std::chrono::steady_clock::now()-started;
                        if(!qualityTested && elapsed>=std::chrono::milliseconds(700)) {
                            Settings quality=settings; quality.scale=.5f; quality.resolutionHeight=0;
                            const auto copies=capture.statistics().sourceCopies;
                            capture.configureRendering(quality);
                            auto rect=capture.desktopRect(); const auto size=quality.renderSize(rect.width,rect.height);
                            if(capture.width()!=UINT(size.x) || capture.height()!=UINT(size.y) || capture.statistics().sourceCopies!=copies)
                                throw std::runtime_error("Cursorless quality adjustment changed source capture or output dimensions");
                            capture.configureRendering(settings); qualityTested=true;
                        }
                        if(qualityTested && !restartTested && elapsed>=std::chrono::milliseconds(1400)) {
                            capture.resetDuplication(); restartTested=true;
                            if(capture.texture() || capture.width() || capture.height() || capture.nativeCursorExcluded())
                                throw std::runtime_error("Hidden capture retained desktop or cursorless resources");
                        }
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
            if(!frames) throw std::runtime_error("No desktop frame acquired; interactive desktop/GPU may be unavailable");
            if(cursorlessTest && (!qualityTested || !recovered)) throw std::runtime_error("Cursorless capture did not complete quality and restart checks");
            std::cout << (cursorlessTest?"CURSORLESS CAPTURE PASS: ":"CAPTURE PASS: ") << frames << " valid samples, " << capture.statistics().rendered << " rendered frames, " << capture.width() << 'x' << capture.height()
                << ", checksum=" << capture.readbackChecksum() << '\n'; return 0;
        }
        if(mode==L"--capture-pipeline-test") {
            const auto result=DesktopCapture::verifyPipeline(0);
            std::cout << "CAPTURE PIPELINE PASS: " << result.comparisons << " exact RGBA comparisons, " << result.pixels << " pixels\n"
                << "Synthetic static 1920x1080, " << result.staticFrames << " updates including GPU completion: legacy ms="
                << result.staticLegacyMs << ", optimized ms=" << result.staticOptimizedMs
                << ". This is a capture microbenchmark, not game FPS.\n";
            return 0;
        }
        if(mode==L"--capture-benchmark") { benchmarkCapture(settings,running); return 0; }
        if(mode==L"--panel-test") {
            DesktopCapture capture(0,settings);
            int uploads=verifyPanelTextures(capture.device());
            std::cout << "PANEL PASS: " << uploads << " hover redraws, same GPU textures and exact RGBA readback. No SteamVR or input injection.\n";
            return 0;
        }
        if(mode==L"--vr-smoke") {
            Runtime runtime(vr::VRApplication_Overlay);
            if(!vr::VRApplications()->IsApplicationInstalled(ApplicationKey))
                checkApplication(vr::VRApplications()->AddApplicationManifest((root/L"application.vrmanifest").u8string().c_str(),true),"Register smoke-test manifest");
            ControllerInput controller(root/L"assets"/L"actions.json");
            DesktopCapture capture(adapterIndex(),settings);
            Overlay overlay;
            PanelTexture panel(capture.device(),ToolbarCanvas::Width,ToolbarCanvas::Height);
            KeyboardExitState exitKeyboard;
            Toolbar toolbar(capture.device());
            VrKeyboard keyboard(capture.device(),running,exitKeyboard);
            // Exercise the exact persistent panel submission path while all overlays stay hidden.
            ToolbarCanvas panelCanvas;
            panelCanvas.draw(false,true,6,2); panel.upload(panelCanvas.rgba()); panel.submit(toolbar.handle());
            panel.submit(keyboard.handle());
            int frames=0,headFrames=0,leftHandFrames=0,rightHandFrames=0,inputFrames=0;
            bool smokeLoggedMode=false;
            auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
            while(std::chrono::steady_clock::now()<deadline && running) {
                if(controller.update()) ++inputFrames;
                if(headPose()) ++headFrames;
                if(controller.pose(0)) ++leftHandFrames;
                if(controller.pose(1)) ++rightHandFrames;
                if(capture.update()) {
    
                    Overlay::submit(overlay.handle,capture,"Smoke: submit hidden desktop texture",smokeLoggedMode);
                    ++frames;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
            if(!frames || !inputFrames) throw std::runtime_error("SteamVR smoke test acquired no texture or input frames");
            std::cout << "VR SMOKE PASS: textures=" << frames << ", input updates=" << inputFrames
                << ", valid head poses=" << headFrames << ", valid left poses=" << leftHandFrames << ", valid right poses=" << rightHandFrames << '\n';
            std::cout << "Hidden-overlay API test only. Visual alignment and controller buttons require in-headset verification.\n";
            return 0;
        }
        if(!mode.empty() && mode!=L"--background" && mode!=L"--desktop") throw std::runtime_error("Unknown option. Use --help.");
        FreeConsole(); // Manual launch and SteamVR startup both use the native window.
        HANDLE existing=OpenMutexW(SYNCHRONIZE,FALSE,L"Local\\OVRDesktop.SingleInstance");
        if(existing) {
            CloseHandle(existing);
            WinHandle show(OpenEventW(EVENT_MODIFY_STATE,FALSE,L"Local\\OVRDesktop.ShowWindow"));
            if(show.get()) SetEvent(show.get());
            return 0;
        }
        std::ofstream log(root/L"OVRDesktop.log",std::ios::app);
        if(!log) throw std::runtime_error("Cannot open OVRDesktop.log");
        struct Redirect {
            std::streambuf* out; std::streambuf* err;
            ~Redirect(){ std::cout.rdbuf(out); std::cerr.rdbuf(err); }
        } redirect{std::cout.rdbuf(log.rdbuf()),std::cerr.rdbuf(log.rdbuf())};
        std::cout << "=== OVRDesktop v" << desktop::version::CurrentUtf8 << " | Elevated: " << (elevated()?"yes":"no") << " ===\n" << std::flush;
        std::unique_ptr<ShutdownWatch> startupWatch;
        if(vr::VR_IsRuntimeInstalled()) {
            auto processes=steamVrProcesses(runtimeDirectory(),false);
            if(!processes.empty()) startupWatch=std::make_unique<ShutdownWatch>(running,std::move(processes),[](){forceOwnProcessExit([](){});});
        }
        AdministratorInput administratorInput(root,settingsPath);
        if(settings.notifications && !identityActivation && !elevated()) {
            try { if(auto activated=activateNotificationIdentity(mode==L"--background"?L"--background":L"--desktop",false)) return *activated; }
            catch(const std::exception& error) { std::cerr << "Notification identity unavailable: " << error.what() << '\n'; }
        }
        if(!running) return 0;
        HANDLE instance=CreateMutexW(nullptr,FALSE,L"Local\\OVRDesktop.SingleInstance");
        if(!instance) throw std::runtime_error("Cannot create single-instance mutex");
        struct Close { HANDLE handle; ~Close(){CloseHandle(handle);} } close{instance};
        if(GetLastError()==ERROR_ALREADY_EXISTS) {
            WinHandle show(OpenEventW(EVENT_MODIFY_STATE,FALSE,L"Local\\OVRDesktop.ShowWindow"));
            if(show.get()) SetEvent(show.get());
            return 0;
        }
        DesktopWindow window(settings,running,mode!=L"--background");
        AppUpdater updater(root);
        updater.checkAsync(true);
        IntegrationSetup setup([]() -> std::optional<IntegrationStatus> {
            // The packaged desktop process already has the identity needed to
            // read access on the setup worker; avoid activating a second app.
            if(!notificationIdentityActive()) return {};
            return integrationResult(IntegrationOperation::NotificationsProbe,DWORD(notificationStatusGui()));
        });
        setup.setNotificationsState(settings.notifications?IntegrationState::NeedsAuthorization:IntegrationState::Disabled);
        if(auto state=setup.takeChanges()) window.setIntegrationState(*state);
        if(startupWatch) startupWatch->setQuitNotification(window.shutdownNotifier());
        try {
            if(!vr::VR_IsRuntimeInstalled()) throw std::runtime_error("Install SteamVR to connect your headset.");
            auto runtimePath=runtimeDirectory();
            if(!startupWatch) window.setStatus(DesktopStatus::WaitingSteamVR);
            auto nextRuntimeScan=std::chrono::steady_clock::now();
            while(running && !startupWatch) {
                savePendingPreferences(settings,window,root,administratorInput,setup,updater);
                const auto now=std::chrono::steady_clock::now();
                if(now>=nextRuntimeScan) {
                    auto processes=steamVrProcesses(runtimePath,false);
                    if(!processes.empty()) {
                        startupWatch=std::make_unique<ShutdownWatch>(running,std::move(processes),[](){forceOwnProcessExit([](){});});
                        startupWatch->setQuitNotification(window.shutdownNotifier());
                    }
                    nextRuntimeScan=now+std::chrono::seconds(1);
                }
                if(!startupWatch) Sleep(100);
            }
            if(!running) { saveFinalPreferences(window,root); return 0; }
            window.setStatus(DesktopStatus::Starting);
            if(settings.notifications) notificationFirstRunSetup();
            savePendingPreferences(settings,window,root,administratorInput,setup,updater);
            if(!running) { saveFinalPreferences(window,root); return 0; }
            return runOverlay(settings,root,administratorInput,window,setup,updater,startupWatch);
        } catch(const std::exception& error) {
            std::cerr << "ERROR: " << error.what() << '\n';
            window.setStatus(DesktopStatus::Error,errorText(error.what()));
            while(running) { savePendingPreferences(settings,window,root,administratorInput,setup,updater); Sleep(100); } // Startup watcher still enforces SteamVR shutdown.
            saveFinalPreferences(window,root);
            return 1;
        }
    } catch(const RuntimeClosing&) {
        return 0;
    } catch(const std::exception& error) {
        std::cerr << "ERROR: " << error.what() << '\n'; return 1;
    }
}
