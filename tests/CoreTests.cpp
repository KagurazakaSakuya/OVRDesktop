#include "../src/Settings.h"
#include "../src/DesktopWindowText.h"
#include "../src/NotificationRegistration.h"
#include "../src/PointerInteraction.h"
#include "../src/KeyboardInput.h"
#include "../src/ScreenGrab.h"
#include "../src/HandSelection.h"
#include "../src/GripShortcut.h"
#include "../src/RuntimeLifecycle.h"
#include "../src/PanelPlacement.h"
#include "../src/NotificationState.h"
#include <fstream>
#include <random>

int checks=0;
void require(bool ok,const char* message) { ++checks; if(!ok) throw std::runtime_error(message); }
void expectNear(float a,float b,const char* message) { require(std::abs(a-b)<.002f,message); }
#include "InteractionTests.h"
#include "DetachedPanelTests.h"
#include "HudTests.h"
#include "CaptureTests.h"
#include "CaptureRefreshRateTests.h"
#include "HeadsetRefreshRateTests.h"
#include "DesktopStatusTests.h"
#include "NotificationPerformanceTests.h"
#include "InteractionFixTests.h"
#include "SettingsPanelTests.h"
#include "SettingsLocationTests.h"
#include "ClipboardTests.h"
#include "LanguagePreferenceTests.h"
#include "PhysicalInputPriorityTests.h"
#include "PhysicalInputReleaseTests.h"
#include "TrayIconTests.h"
#include "WindowDragTargetTests.h"
#include "TouchGestureRegressionTests.h"
#include "DualHandRoutingTests.h"
#include "DualKeyboardTests.h"
#include "IntegrationSetupTests.h"
#include "StickScrollTests.h"
#include "UpdaterTests.h"
void testGripShortcut() {
    using namespace desktop;
    GripShortcut shortcut;
    auto step=[&](std::optional<bool> left,std::optional<bool> right,double time) {
        return shortcut.update({left,right},time);
    };
    auto noGrab=[](const GripResult& result) { return !result.grab[0].value_or(false) && !result.grab[1].value_or(false); };
    step(false,false,0);
    require(!step(true,true,.1).toggle,"first simultaneous squeeze does not toggle");
    require(noGrab(step(true,true,.15)),"paired squeeze cannot start either screen grab");
    step(false,false,.2);
    auto result=step(true,true,.3);
    require(result.toggle && result.shortcutActive && noGrab(result),"second simultaneous squeeze toggles once without dragging");
    require(!step(true,true,.31).toggle,"holding second squeeze never repeats toggle");
    step(false,false,.4);
    require(!step(true,true,.5).toggle,"third squeeze starts a new gesture rather than overlapping");
    step(false,false,.55);
    require(step(true,true,.65).toggle,"fourth squeeze can complete next deliberate double squeeze");

    for(int leading=0;leading<2;++leading) {
        shortcut.reset();
        auto ordered=[&](std::optional<bool> first,std::optional<bool> other,double time) {
            return leading==0?step(first,other,time):step(other,first,time);
        };
        ordered(false,false,1);
        result=ordered(true,false,1.1);
        require(!result.toggle && noGrab(result),"single initial grip waits for possible chord");
        result=ordered(true,true,1.2);
        require(!result.toggle && result.shortcutActive && noGrab(result),"100ms hand skew accepted and consumes first chord");
        ordered(false,false,1.24);
        ordered(false,true,1.3);
        result=ordered(true,true,1.4);
        require(result.toggle && noGrab(result),"hand ordering may reverse between synchronized squeezes");

        shortcut.reset(); ordered(false,false,2); ordered(true,false,2.1);
        result=ordered(true,false,2.23);
        require(result.grab[size_t(leading)].value_or(false) && !result.toggle,"single hold becomes screen grab after sync window");
        require(!ordered(true,true,2.24).toggle,"late second hand during an established grab is not a shortcut");
        ordered(true,false,2.28); ordered(true,true,2.32);
        require(!ordered(true,false,2.36).toggle,"double clicking other hand while one held cannot hide screen");
        ordered(false,false,2.4);
        ordered(true,false,2.45); ordered(false,false,2.5);
        require(!ordered(true,false,2.6).toggle,"one hand double press never toggles");

        shortcut.reset(); ordered(false,false,3); ordered(true,false,3.1);
        ordered(false,false,3.15); ordered(false,true,3.18); ordered(false,false,3.2);
        ordered(true,false,3.25); ordered(false,false,3.28);
        require(!ordered(false,true,3.3).toggle,"alternating nonoverlapping hand presses never form chords");

        shortcut.reset(); ordered(false,false,4); ordered(true,true,4.1);
        ordered(false,true,4.15); ordered(true,true,4.2); ordered(true,false,4.25);
        require(!ordered(true,true,4.3).toggle,"both grips must release before second paired squeeze");
        result=ordered(true,true,4.6);
        require(!result.toggle && noGrab(result),"held failed chord cannot fall through to dragging after timeout");
        ordered(false,false,4.7); ordered(true,false,4.8);
        require(ordered(true,false,4.94).grab[size_t(leading)].value_or(false),"release after failed chord restores single hand grab");

        shortcut.reset(); ordered(false,false,5); ordered(true,true,5.1); ordered(false,false,5.15);
        ordered(true,false,5.2);
        result=ordered(true,false,5.34);
        require(!result.toggle && noGrab(result) && result.shortcutActive,"incomplete second pair is consumed rather than dragging");
        require(!ordered(true,true,5.36).toggle,"late other hand cannot rescue expired synchronization window");

        shortcut.reset(); ordered(false,false,6); ordered(true,true,6.1); ordered(false,false,6.2);
        result=ordered(true,true,6.46);
        require(!result.toggle && noGrab(result),"350ms double window expires without turning new pair into grab");
        ordered(false,false,6.5);
        require(ordered(true,true,6.6).toggle,"pair after timeout can start the next valid gesture");

        shortcut.reset(); ordered(true,true,7);
        require(!ordered(true,true,7.2).toggle && noGrab(ordered(true,true,7.3)),"already held grips at startup are disarmed");
        ordered(false,false,7.4); ordered(true,true,7.5); ordered(false,false,7.6);
        shortcut.reset();
        require(!ordered(true,true,7.7).toggle,"focus/dashboard reset discards pending gesture and held presses");

        shortcut.reset(); ordered(false,false,8); ordered(true,true,8.1); ordered(false,false,8.2);
        ordered(std::nullopt,false,8.25); ordered(true,true,8.3);
        require(!ordered(true,true,8.4).toggle,"inactive action cancels pending gesture and is not a release");
        ordered(false,false,8.45); ordered(true,true,8.5); ordered(false,false,8.55);
        require(ordered(true,true,8.65).toggle,"fresh release and double squeeze recover after inactive input");

        shortcut.reset(); ordered(false,std::nullopt,9); ordered(true,std::nullopt,9.1);
        result=ordered(true,std::nullopt,9.24);
        require(result.grab[size_t(leading)].value_or(false) && !result.grab[size_t(1-leading)].has_value(),"one connected hand can still grab without the other controller");
    }

    shortcut.reset(); step(false,false,10); step(true,true,10.1); step(false,false,10.2);
    require(!step(true,true,10.9).toggle,"long sampling gap cancels shortcut and held input");
    shortcut.reset(); step(false,false,11); step(true,true,11.1); step(false,false,11.2);
    require(!step(true,true,11.15).toggle,"backwards clock resets pending shortcut");
    require(!step(true,true,std::numeric_limits<double>::quiet_NaN()).toggle,"nonfinite timestamp cannot toggle");

    shortcut.reset(); step(false,false,20); step(true,false,20.1);
    require(step(true,true,20.22).shortcutActive,"exact 120ms synchronization boundary accepted");
    step(false,false,20.3); step(false,true,20.45);
    require(step(true,true,20.57).toggle,"exact 350ms double boundary and 120ms skew accepted");
    shortcut.reset(); step(false,false,21); step(true,false,21.1);
    result=step(true,true,21.221);
    require(!result.shortcutActive && !result.toggle,"121ms skew is outside simultaneous window");
    shortcut.reset(); step(false,false,22); step(true,true,22.1); step(false,false,22.2);
    require(!step(true,true,22.451).toggle,"351ms interval is outside double window");
    shortcut.reset(); step(false,false,23); step(true,true,23.1); step(false,false,23.15);
    step(true,false,23.2); step(false,false,23.23);
    require(!step(true,true,23.3).toggle,"unpaired extra tap invalidates pending double squeeze");

    // Exercise the actual grab latch with hand selection: no first-chord screen movement,
    // no new grab from the second press after showing, and normal grab recovers on release.
    for(int owner=0;owner<2;++owner) {
        shortcut.reset(); HandSelection selection; ClickLatch grab;
        auto routed=[&](bool left,bool right,double time) {
            auto input=step(left,right,time);
            std::array<HandActivity,2> hands{};
            if(input.shortcutActive) { selection.reset(); grab.update(false,false); }
            else for(size_t i=0;i<2;++i) {
                hands[i].tracked=true; hands[i].aimed=int(i)==owner;
                hands[i].buttons.fill(false); hands[i].buttons[Grab]=input.grab[i];
                hands[i].stick=Vec2{0,0};
            }
            auto choice=selection.update(hands);
            if(choice.changed) { grab.update(false,false); if(choice.pressed[Grab]) grab.update(true,false); }
            auto state=choice.hand>=0?hands[size_t(choice.hand)].buttons[Grab]:std::nullopt;
            auto edge=grab.update(state.has_value(),state.value_or(false));
            return edge==ClickLatch::Edge::Down;
        };
        require(!routed(false,false,12),"grip routing arms without dragging");
        require(!routed(owner==0,owner==1,12.1),"leading hand cannot move screen before chord is known");
        require(!routed(true,true,12.18),"first full chord consumes grab");
        require(!routed(false,false,12.2),"first release does not create grab");
        require(!routed(true,true,12.3),"toggle press cannot grab newly visible screen");
        require(!routed(true,true,12.45),"holding toggle press cannot later become grab");
        routed(false,false,12.5); routed(false,false,12.6);
        routed(owner==0,owner==1,12.7);
        require(routed(owner==0,owner==1,12.84),"ordinary single hold routes exactly one fresh grab after release");
        require(!routed(owner==0,owner==1,12.9),"continued hold does not restart grab");
    }
}
WinHandle testProcess(const wchar_t* argument) {
    auto executable=executableDirectory()/L"CoreTests.exe";
    std::wstring command=L"\""+executable.wstring()+L"\" "+argument;
    STARTUPINFOW startup{}; startup.cb=sizeof(startup);
    PROCESS_INFORMATION process{};
    if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process))
        throw std::runtime_error("Cannot create lifecycle test fixture");
    CloseHandle(process.hThread);
    return WinHandle(process.hProcess);
}
void testLocalization() {
    using namespace desktop::i18n;
    for(auto locale:{L"en-US",L"en-GB",L"pt-BR",L"ru-RU",L"ar-SA",L"",L"unknown",L"deceptive"})
        require(fromLocale(locale)==Language::English,"unsupported locales fall back to English");
    for(auto locale:{L"zh-CN",L"zh-SG",L"zh-Hans",L"zh-Hans-HK",L"zh"})
        require(fromLocale(locale)==Language::SimplifiedChinese,"simplified Chinese display language");
    for(auto locale:{L"zh-TW",L"zh-HK",L"zh-MO",L"zh-Hant",L"zh-Hant-CN",L"ZH_tw"})
        require(fromLocale(locale)==Language::TraditionalChinese,"traditional Chinese display language");
    for(auto entry:{std::pair{L"ja-JP",Language::Japanese},std::pair{L"ko-KR",Language::Korean},
                   std::pair{L"de-AT",Language::German},std::pair{L"fr-CA",Language::French},std::pair{L"es-MX",Language::Spanish}})
        require(fromLocale(entry.first)==entry.second,"regional variants select supported language");
    desktop::KeyboardLayout baseline(Language::English);
    for(size_t l=0;l<size_t(Language::Count);++l) {
        auto lang=Language(l);
        for(size_t t=0;t<size_t(Text::Count);++t) require(wcslen(get(Text(t),lang))>0,"every UI translation present");
        for(auto label:desktop::windowtext::Strings[l]) require(label && wcslen(label)>0,"desktop startup text exists in every supported language");
        desktop::KeyboardLayout localized(lang);
        require(localized.keys().size()==baseline.keys().size(),"translation preserves keyboard keys");
        for(size_t k=0;k<baseline.keys().size();++k) {
            const auto& a=baseline.keys()[k]; const auto& b=localized.keys()[k];
            require(EqualRect(&a.box,&b.box) && a.code==b.code && a.kind==b.kind,"translation preserves hit targets and injected keys");
        }
    }
    require(std::wstring(get(Text::Keyboard,Language(999)))==L"Keyboard","invalid language falls back safely");
    wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
    if(LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(),SORT_DEFAULT),name,LOCALE_NAME_MAX_LENGTH,0))
        require(language()==fromLocale(name),"automatic selection matches actual Windows UI language");
}

void testAutomaticNotificationSetup() {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    struct Apartment {~Apartment(){winrt::uninit_apartment();}} apartment;
    const auto key=L"Software\\OVRDesktopTests\\Setup-"+std::to_wstring(GetCurrentProcessId());
    struct Cleanup {
        std::wstring key;
        ~Cleanup(){RegDeleteKeyW(HKEY_CURRENT_USER,key.c_str()); RegDeleteKeyW(HKEY_CURRENT_USER,L"Software\\OVRDesktopTests");}
    } cleanup{key};
    require(!notificationConsentAttempted(key.c_str()),"new users are eligible for the first notification prompt");
    saveNotificationConsentAttempt(true,key.c_str());
    require(notificationConsentAttempted(key.c_str()),"consent attempt persists for later SteamVR sessions including denial/dismissal");
    saveNotificationConsentAttempt(false,key.c_str());
    require(!notificationConsentAttempted(key.c_str()),"fresh package registration resets first-run consent state");
    for(const auto& name:{L"OVR Desktop",L"VR 桌面 & 通知",L"[VR] #1 + 100%"}) {
        auto path=std::filesystem::temp_directory_path()/name/L"Notifications.msix";
        auto uri=packageFileUri(path); wchar_t restored[32768]{}; DWORD length=DWORD(std::size(restored));
        require(uri.Fragment().empty() && uri.Query().empty(),"file paths cannot become URI fragments or queries");
        require(SUCCEEDED(PathCreateFromUrlW(uri.AbsoluteUri().c_str(),restored,&length,0)),"package URI supports international portable directories");
        require(_wcsicmp(path.lexically_normal().c_str(),std::filesystem::path(restored).lexically_normal().c_str())==0,"package URI preserves spaces Unicode and reserved characters exactly");
        require(!notificationRegistrationMatches(path.parent_path()),"unregistered folders cannot activate another directory's notification identity");
    }
}

int main(int argc,char** argv) {
    try {
        if(argc==2 && std::string(argv[1])=="--runtime-fixture") { Sleep(200); return 0; }
        if(argc==2 && (std::string(argv[1])=="--shutdown-hang" || std::string(argv[1])=="--input-cleanup-hang")) {
            bool inputHang=std::string(argv[1])=="--input-cleanup-hang";
            std::atomic<bool> active{true};
            ShutdownWatch watch(active,{},[inputHang](){ forceOwnProcessExit([inputHang](){ if(inputHang) Sleep(5000); },73); });
            watch.setQuitNotification([](){ throw std::runtime_error("Simulated failed UI notification"); });
            watch.requestQuit();
            Sleep(5000); // Simulated blocked render thread; the watchdog must end only this fixture.
            return 1;
        }
        require(runtimeQuitEvent(vr::VREvent_Quit),"global or overlay Quit exits");
        require(runtimeQuitEvent(vr::VREvent_DriverRequestedQuit),"driver-requested exit stops overlay");
        require(runtimeQuitEvent(vr::VREvent_RestartRequested),"runtime restart stops old overlay");
        require(!runtimeQuitEvent(vr::VREvent_ProcessQuit),"unrelated game exit does not stop overlay");
        require(!runtimeQuitEvent(vr::VREvent_TrackedDeviceDeactivated),"headset disconnect is not runtime exit");
        require(!runtimeQuitEvent(vr::VREvent_DashboardDeactivated),"closing dashboard is not runtime exit");
        require(waitingForHeadset(vr::VRInitError_Driver_WirelessHmdNotConnected),"wireless startup waits for connection");
        require(waitingForHeadset(vr::VRInitError_Init_HmdNotFound),"startup may precede headset detection");
        require(waitingForHeadset(vr::VRInitError_Init_HmdNotFoundPresenceFailed),"presence detection can recover");
        require(!waitingForHeadset(vr::VRInitError_Init_InterfaceNotFound),"incompatible runtime fails without endless retry");
        {
            std::atomic<bool> active{true}; std::atomic<int> forced{0};
            { ShutdownWatch watch(active,{},[&](){ ++forced; }); watch.requestQuit(); watch.requestQuit();
              require(!active,"quit immediately disables further input"); }
            require(forced==0,"successful cleanup cancels forced termination");
        }
        {
            std::atomic<bool> active{true}; std::atomic<int> forced{0};
            { ShutdownWatch watch(active,{},[&](){ ++forced; }); }
            require(active && forced==0,"ordinary destruction does not signal runtime loss");
        }
        {
            std::atomic<bool> active{true}; std::atomic<int> forced{0},notified{0};
            WinHandle uiStop(CreateEventW(nullptr,TRUE,FALSE,nullptr));
            require(uiStop.get()!=nullptr,"create isolated UI-stop event");
            {
                ShutdownWatch watch(active,{},[&](){ ++forced; });
                watch.requestQuit(); // Runtime loss may precede desktop construction.
                watch.setQuitNotification([&](){ ++notified; SetEvent(uiStop.get()); });
                require(WaitForSingleObject(uiStop.get(),200)==WAIT_OBJECT_0,"late notification wakes an already-quitting UI");
                watch.requestQuit();
            }
            require(notified==1 && forced==0,"late UI notification is delivered once and graceful cleanup cancels deadline");
        }
        for(int attempt=0;attempt<16;++attempt) {
            std::atomic<bool> active{true}; std::atomic<int> notified{0};
            WinHandle uiStop(CreateEventW(nullptr,TRUE,FALSE,nullptr));
            require(uiStop.get()!=nullptr,"create racing UI-stop event");
            ShutdownWatch watch(active,{},[](){},1000);
            std::thread install([&](){ watch.setQuitNotification([&](){ ++notified; SetEvent(uiStop.get()); }); });
            watch.requestQuit();
            install.join();
            require(WaitForSingleObject(uiStop.get(),200)==WAIT_OBJECT_0,"runtime loss concurrent with notifier registration wakes UI");
            watch.requestQuit();
            require(notified==1,"registration race delivers one UI notification");
        }
        {
            std::atomic<bool> active{true}; std::atomic<int> forced{0};
            WinHandle uiStop(CreateEventW(nullptr,TRUE,FALSE,nullptr));
            require(uiStop.get()!=nullptr,"create process-loss UI-stop event");
            auto child=testProcess(L"--runtime-fixture");
            HANDLE duplicate=nullptr;
            require(DuplicateHandle(GetCurrentProcess(),child.get(),GetCurrentProcess(),&duplicate,0,FALSE,DUPLICATE_SAME_ACCESS)!=FALSE,"duplicate fixture lifetime handle");
            std::vector<WinHandle> watched; watched.emplace_back(duplicate);
            {
                ShutdownWatch watch(active,std::move(watched),[&](){ ++forced; });
                watch.setQuitNotification([&](){ SetEvent(uiStop.get()); });
                require(WaitForSingleObject(child.get(),3000)==WAIT_OBJECT_0,"fixture exits without touching SteamVR");
                auto end=GetTickCount64()+250;
                while(active && GetTickCount64()<end) Sleep(1);
                require(!active,"process exit signals shutdown independently of the render thread");
                require(WaitForSingleObject(uiStop.get(),200)==WAIT_OBJECT_0,"runtime process loss wakes the hidden UI without a polling timer");
            }
            require(forced==0,"runtime loss allows graceful cleanup");
        }
        {
            std::atomic<bool> active{true}; std::atomic<int> forced{0};
            std::vector<WinHandle> watched; watched.push_back(testProcess(L"--runtime-fixture"));
            ShutdownWatch watch(active,std::move(watched),[&](){ ++forced; },30);
            auto end=GetTickCount64()+3000;
            while(!forced && GetTickCount64()<end) Sleep(1);
            require(!active && forced==1,"runtime loss forces exit once when main thread never cleans up");
        }
        for(const auto* scenario:{L"--shutdown-hang",L"--input-cleanup-hang"}) {
            auto start=GetTickCount64();
            auto child=testProcess(scenario);
            require(WaitForSingleObject(child.get(),2000)==WAIT_OBJECT_0,"blocked fixture is terminated within shutdown bound");
            DWORD result=0;
            require(GetExitCodeProcess(child.get(),&result) && result==73,"watchdog terminates only its own process");
            std::cout << "Shutdown watchdog fixture: " << GetTickCount64()-start << " ms (500 ms grace plus process startup).\n";
        }
        using namespace desktop;
        Transform head;
        auto screen=inFront(head,1.2f);
        auto hit=intersect(screen,head,1.6f,.9f);
        require(hit.has_value(),"forward ray must hit screen"); expectNear(hit->x,.5f,"center x"); expectNear(hit->y,.5f,"center y");
        Transform topLeft; topLeft.m[0][3]=-.8f; topLeft.m[1][3]=.45f;
        hit=intersect(screen,topLeft,1.6f,.9f);
        require(hit.has_value(),"top-left ray"); expectNear(hit->x,0,"top-left x"); expectNear(hit->y,0,"top-left y");
        Transform miss; miss.m[0][3]=2;
        require(!intersect(screen,miss,1.6f,.9f),"off-screen ray must not move mouse");
        Transform back=rotation(0,180,0); back.m[2][3]=-2;
        require(!intersect(screen,back,1.6f,.9f),"back-face ray must not hit");
        require(!intersect(screen,rotation(0,90,0),1.6f,.9f),"parallel ray");
        require(!intersect(screen,head,0,.9f),"zero width");
        for(float roll:{-90.f,90.f,180.f}) {
            auto tilted=rotation(0,0,roll); auto tiltedScreen=inFront(tilted,1.2f);
            expectNear(tiltedScreen.m[0][1],tilted.m[0][1],"screen must preserve head roll");
            hit=intersect(tiltedScreen,multiply(tilted,topLeft),1.6f,.9f);
            require(hit.has_value(),"sideways screen can be aimed at"); expectNear(hit->x,0,"tilted top-left x"); expectNear(hit->y,0,"tilted top-left y");
        }
        std::mt19937 random(73); std::uniform_real_distribution<float> angle(-179,179),position(-5,5);
        for(int i=0;i<1000;++i) {
            auto world=rotation(angle(random),angle(random),angle(random));
            world.m[0][3]=position(random); world.m[1][3]=position(random); world.m[2][3]=position(random);
            hit=intersect(multiply(world,screen),world,1.6f,.9f);
            require(hit.has_value(),"rigid world change must preserve ray hit"); expectNear(hit->x,.5f,"rotated ray x"); expectNear(hit->y,.5f,"rotated ray y");
            auto identity=multiply(inverse(world),world);
            for(int r=0;r<3;++r) for(int c=0;c<4;++c) expectNear(identity.m[r][c],r==c?1.f:0.f,"rigid inverse");
        }
        Rect secondary{-1920,-200,1920,1080}, virtualScreen{-1920,-200,4480,1640};
        auto p=desktopPixel({0,0},secondary); expectNear(p.x,-1920,"negative monitor origin"); expectNear(p.y,-200,"negative monitor y");
        auto normalized=absoluteMouse(p,virtualScreen); expectNear(normalized.x,0,"virtual origin x"); expectNear(normalized.y,0,"virtual origin y");
        p=desktopPixel({1,1},secondary); expectNear(p.x,-1,"last pixel x"); expectNear(p.y,879,"last pixel y");
        normalized=absoluteMouse({2559,1439},virtualScreen); expectNear(normalized.x,65535,"virtual right endpoint"); expectNear(normalized.y,65535,"virtual bottom endpoint");
        using Edge=ClickLatch::Edge;
        ClickLatch click;
        require(click.update(true,true)==Edge::None,"held trigger on show must not click");
        require(click.update(true,false)==Edge::None,"release arms input");
        require(click.update(true,true)==Edge::Down,"new click");
        require(click.update(true,true)==Edge::None,"held click does not repeat");
        require(click.update(false,true)==Edge::Up,"tracking loss releases drag");
        require(click.update(true,true)==Edge::None,"re-entry while held must not click");
        click.update(true,false); require(click.update(true,true)==Edge::Down,"rearmed click");
        require(click.update(true,false)==Edge::Up,"normal release");
        require(click.update(false,false)==Edge::None,"hide after release");
        for(int initial=0;initial<2;++initial) {
            int other=1-initial;
            HandSelection selector;
            std::array<HandActivity,2> hands{};
            for(auto& sample:hands) { sample.tracked=true; sample.buttons.fill(false); sample.stick=Vec2{0,0}; }
            hands[size_t(initial)].aimed=true;
            auto chosen=selector.update(hands);
            require(chosen.hand==initial && chosen.changed,"either hand can be the sole initial pointer");
            hands[size_t(other)].aimed=true;
            for(int i=0;i<120;++i) {
                chosen=selector.update(hands);
                require(chosen.hand==initial && !chosen.changed,"two idle aiming hands never alternate the pointer");
            }
            hands[size_t(other)].buttons[Primary]=true;
            chosen=selector.update(hands);
            require(chosen.hand==other && chosen.changed && chosen.pressed[Primary],"fresh click hands off to either hand without losing first press");
            ClickLatch clickAfterSwitch;
            clickAfterSwitch.update(false,false);
            if(chosen.pressed[Primary]) clickAfterSwitch.update(true,false);
            require(clickAfterSwitch.update(true,true)==Edge::Down,"handoff accepts verified fresh mouse press");
            TouchGesture touchAfterSwitch;
            touchAfterSwitch.armForFreshPress();
            auto touchStart=touchAfterSwitch.update(true,true,{20,20},.01f,12,60,true,500);
            require(touchStart.held,"handoff fresh press starts touch gesture");
            hands[size_t(initial)].buttons[Grab]=true;
            chosen=selector.update(hands);
            require(chosen.hand==other && !chosen.changed && !chosen.pressed[Grab],"other grip cannot steal a held mouse or touch press");
            hands[size_t(other)].buttons[Primary]=false;
            require(selector.update(hands).hand==other,"release frame stays with owner to deliver matching mouse-up");
            require(selector.update(hands).hand==other,"ignored other-hand held press is not replayed after release");
            hands[size_t(initial)].buttons[Grab]=false; selector.update(hands);
            hands[size_t(initial)].buttons[Grab]=true;
            chosen=selector.update(hands);
            require(chosen.hand==initial && chosen.pressed[Grab],"new grip press can claim screen after previous interaction ends");
            hands[size_t(initial)].stick=Vec2{.75f,.5f}; hands[size_t(other)].stick=Vec2{-1,-1};
            hands[size_t(other)].buttons[Primary]=true;
            chosen=selector.update(hands);
            require(chosen.hand==initial,"grab owner stays locked against other hand trigger and stick");
            ScreenStick sameHandStick;
            auto routed=sameHandStick.update(true,hands[size_t(chosen.hand)].stick,.2f);
            require(routed.grab.x>0 && routed.grab.y>0,"grab resizing reads the owner stick, never the opposite hand");
            hands[size_t(initial)].tracked=false;
            chosen=selector.update(hands);
            require(chosen.hand==other && chosen.changed && !chosen.pressed[Primary],"lost grab hand cancels ownership; other held trigger is not a fresh click");
            clickAfterSwitch.update(false,false);
            require(clickAfterSwitch.update(true,true)==Edge::None,"tracking-loss handoff does not inject a held trigger");
            hands[size_t(other)].buttons[Primary]=false; selector.update(hands);
            hands[size_t(other)].buttons[Primary]=true;
            require(selector.update(hands).pressed[Primary],"release then click works on replacement hand");
            selector.reset();
            chosen=selector.update(hands);
            require(!chosen.pressed[Primary],"hidden or keyboard-open reset disarms held buttons");
        }
        {
            HandSelection selector;
            std::array<HandActivity,2> hands{};
            for(auto& sample:hands) { sample.tracked=sample.aimed=true; sample.buttons.fill(false); sample.stick=Vec2{0,0}; }
            auto selected=selector.update(hands); int owner=selected.hand;
            hands[0].buttons[Primary]=hands[1].buttons[Primary]=true;
            selected=selector.update(hands);
            require(selected.hand==owner && !selected.changed,"simultaneous fresh clicks keep existing owner");
            hands[0].buttons[Primary]=hands[1].buttons[Primary]=false;
            selector.update(hands); selector.update(hands);
            int other=1-owner;
            hands[size_t(other)].stick=Vec2{0,1};
            selected=selector.update(hands);
            require(selected.hand==other && selected.changed && selected.stickPressed,"fresh scrolling can claim idle pointer");
            ScreenStick stickOnSwitch; stickOnSwitch.reset();
            if(selected.stickPressed) stickOnSwitch.armForFreshMovement();
            require(stickOnSwitch.update(false,hands[size_t(other)].stick,.2f).scroll>0,"first deliberate scroll after handoff is not discarded");
            hands[0].tracked=hands[1].tracked=false;
            selected=selector.update(hands); require(selected.hand==-1 && selected.changed,"losing both hands clears pointer ownership");
        }
        testGripShortcut();
        testInputRouting();
        testDetachedPanels();
        testSettingsPanel();
        testSettingsLocation();
        testClipboardShortcuts();
        testHudAttachment();
        testCaptureFrameState();
        testCaptureRefreshRate();
        testHeadsetRefreshRate();
        testDesktopStatus();
        testNotificationPerformance();
        testKeyboardRetargetAndPlacement();
        testKeyboardDesktopVisibility();
        testLocalization();
        testLanguagePreferences();
        testPhysicalInputPriority();
        testPhysicalInputReleases();
        testTrayIconLifecycle();
        testAutomaticNotificationSetup();
        testTouchDragging();
        testWindowDragTargets();
        testTouchDragIntent();
        testDualHandKeyboardRouting();
        testDualKeyboardInput();
        testIntegrationSetupStates();
        testNotificationInbox();
        testCustomKeyboard();
        testStickScroll();
        expectNear(stickAxis(.19f,.2f),0,"stick drift stays in deadzone");
        expectNear(stickAxis(-.2f,.2f),0,"stick deadzone boundary");
        expectNear(stickAxis(.6f,.2f),.5f,"stick movement ramps smoothly beyond deadzone");
        expectNear(stickAxis(-2,.2f),-1,"stick input bounded");
        expectNear(stickAxis(std::numeric_limits<float>::quiet_NaN(),.2f),0,"invalid stick value ignored");
        ScreenStick routing;
        auto command=routing.update(true,Vec2{1,1},.2f);
        expectNear(command.grab.x,1,"grab horizontal resize route"); expectNear(command.grab.y,1,"grab vertical distance route");
        expectNear(command.scroll,0,"grabbing never emits wheel input");
        command=routing.update(false,Vec2{0,1},.2f);
        expectNear(command.scroll,0,"release grip with held stick must not scroll");
        expectNear(command.grab.y,0,"release grip stops distance change");
        routing.update(false,Vec2{0,0},.2f);
        expectNear(routing.update(false,Vec2{0,1},.2f).scroll,1,"center then push restores scrolling");
        routing.update(true,Vec2{-1,-1},.2f);
        routing.update(false,std::nullopt,.2f);
        expectNear(routing.update(false,Vec2{0,-1},.2f).scroll,0,"tracking loss retains scroll guard");
        routing.update(false,Vec2{0,0},.2f);
        expectNear(routing.update(false,Vec2{0,-1},.2f).scroll,-1,"scroll restored after tracking and neutral");
        routing.reset(); expectNear(routing.update(false,Vec2{0,1},.2f).scroll,0,"keyboard or hide resets wheel routing");
        command=routing.update(true,std::nullopt,.2f);
        expectNear(command.grab.x,0,"inactive action does not resize"); expectNear(command.grab.y,0,"inactive action does not change depth");
        Transform offset=rotation(17,-29,90); offset.m[0][3]=.2f; offset.m[1][3]=-.3f; offset.m[2][3]=-1.2f;
        const auto originalOffset=offset;
        float screenWidth=1.6f;
        for(int i=0;i<100;++i) adjustGrab(offset,screenWidth,{1,1},.01f,.8f,1.2f);
        expectNear(screenWidth,2.4f,"right stick increases physical width per second");
        expectNear(offset.m[2][3],-2.4f,"up stick pushes away along negative controller Z");
        expectNear(offset.m[0][3],.2f,"distance preserves lateral grab offset");
        expectNear(offset.m[1][3],-.3f,"distance preserves vertical grab offset");
        for(int r=0;r<3;++r) for(int c=0;c<3;++c) expectNear(offset.m[r][c],originalOffset.m[r][c],"stick changes preserve full screen rotation");
        for(int i=0;i<100;++i) adjustGrab(offset,screenWidth,{-1,-1},.01f,.8f,1.2f);
        expectNear(screenWidth,1.6f,"left stick shrinks width"); expectNear(offset.m[2][3],-1.2f,"down stick pulls closer");
        Transform offset60=originalOffset,offset120=originalOffset;
        float width60=1.6f,width120=1.6f;
        for(int i=0;i<60;++i) adjustGrab(offset60,width60,{.5f,.75f},1.f/60,.8f,1.2f);
        for(int i=0;i<120;++i) adjustGrab(offset120,width120,{.5f,.75f},1.f/120,.8f,1.2f);
        expectNear(width60,width120,"resize speed independent of polling rate");
        expectNear(offset60.m[2][3],offset120.m[2][3],"distance speed independent of polling rate");
        for(int i=0;i<1000;++i) adjustGrab(offset,screenWidth,{1,1},.05f,4,5);
        expectNear(screenWidth,6,"maximum width"); expectNear(offset.m[2][3],-10,"maximum controller-relative depth");
        for(int i=0;i<1000;++i) adjustGrab(offset,screenWidth,{-1,-1},.05f,4,5);
        expectNear(screenWidth,.3f,"minimum width"); expectNear(offset.m[2][3],-.25f,"minimum depth prevents pulling through controller");
        offset=originalOffset; screenWidth=1.6f;
        adjustGrab(offset,screenWidth,{1,1},10,.8f,1.2f);
        expectNear(screenWidth,1.64f,"long stall cannot cause huge resize"); expectNear(offset.m[2][3],-1.26f,"long stall cannot cause huge depth jump");
        offset.m[2][3]=-.1f;
        adjustGrab(offset,screenWidth,{0,0},.01f,.8f,1.2f); expectNear(offset.m[2][3],-.1f,"neutral grab does not snap an unusually close screen");
        adjustGrab(offset,screenWidth,{0,-1},.01f,.8f,1.2f); expectNear(offset.m[2][3],-.1f,"out-of-range screen cannot move farther outside");
        adjustGrab(offset,screenWidth,{0,1},.01f,.8f,1.2f); expectNear(offset.m[2][3],-.112f,"out-of-range screen returns gradually");
        auto tiltedHand=rotation(30,40,90); tiltedHand.m[0][3]=2; tiltedHand.m[1][3]=1; tiltedHand.m[2][3]=3;
        offset=originalOffset;
        auto beforeAdjust=multiply(tiltedHand,offset);
        adjustGrab(offset,screenWidth,{0,1},.05f,.8f,1.2f);
        auto afterAdjust=multiply(tiltedHand,offset);
        for(int r=0;r<3;++r) expectNear(afterAdjust.m[r][3]-beforeAdjust.m[r][3],-.06f*tiltedHand.m[r][2],"push direction follows rotated controller, not world horizon");
        auto regrabOffset=multiply(inverse(tiltedHand),afterAdjust);
        auto regrabScreen=multiply(tiltedHand,regrabOffset);
        for(int r=0;r<3;++r) for(int c=0;c<4;++c) expectNear(regrabScreen.m[r][c],afterAdjust.m[r][c],"release and re-grab retains changed screen pose");
        PointerFilter filter;
        filter.update({100,100},.01f,6,18);
        std::uniform_real_distribution<float> jitter(-3,3);
        for(int i=0;i<600;++i) {
            auto stable=filter.update({100+jitter(random),100+jitter(random)},1.f/120,6,18);
            expectNear(stable.x,100,"jitter inside circular range must not move x");
            expectNear(stable.y,100,"jitter inside circular range must not move y");
        }
        expectNear(filter.update({106,100},.01f,6,0).x,100,"exact radius boundary holds");
        expectNear(filter.update({112,100},.01f,6,0).x,106,"outside radius follows continuously");
        expectNear(filter.update({120,100},.01f,0,18).x,120,"disabled filter follows raw input");
        filter.reset(); expectNear(filter.update({-1200,-50},.01f,6,18).x,-1200,"re-entry does not interpolate from stale target");
        PointerFilter slow,fast; slow.update({0,0},0,6,18); fast.update({0,0},0,6,18);
        Vec2 slowPoint{},fastPoint{};
        for(int i=0;i<60;++i) slowPoint=slow.update({18,0},1.f/60,6,18);
        for(int i=0;i<120;++i) fastPoint=fast.update({18,0},1.f/120,6,18);
        expectNear(slowPoint.x,fastPoint.x,"filter settles consistently at different polling rates");
        require(slowPoint.x>11.9f && slowPoint.x<=12.001f,"filter does not overshoot deadzone target");
        TouchGesture touch;
        auto gesture=[&](bool eligible,std::optional<bool> down,Vec2 p,float dt=.01f,bool natural=true) {
            return touch.update(eligible,down,p,dt,12,60,natural,500);
        };
        gesture(true,false,{100,100});
        auto touchResult=gesture(true,true,{100,100}); require(touchResult.held && !touchResult.tap,"touch down delays left click");
        touchResult=gesture(true,true,{102,103}); require(touchResult.wheel==0,"small touch movement is not a scroll");
        touchResult=gesture(true,false,{102,103}); require(touchResult.tap,"short stationary touch clicks on release");
        gesture(true,true,{100,100});
        touchResult=gesture(true,true,{100,70}); require(touchResult.scrolling && touchResult.wheel==-36,"upward natural swipe scrolls down beyond threshold");
        expectNear(touchResult.cursor.y,70,"touch cursor follows hand during swipe");
        expectNear(touchResult.wheelTarget.y,100,"wheel target stays at touch-down location");
        touchResult=gesture(true,true,{100,40}); require(touchResult.wheel==-60,"continued swipe uses displacement");
        expectNear(touchResult.cursor.y,40,"continued swipe keeps following the hand");
        expectNear(touchResult.wheelTarget.y,100,"continued swipe retains original scroll target");
        touchResult=gesture(true,false,{100,40}); require(!touchResult.tap && touchResult.wheel==0,"swipe release must not click or add scroll");
        gesture(true,true,{100,100});
        touchResult=gesture(false,true,{100,70}); require(!touchResult.tap && touchResult.wheel==0,"tracking loss cancels gesture");
        touchResult=gesture(true,true,{100,40}); require(!touchResult.held && !touchResult.tap,"held trigger after re-entry cannot start gesture");
        gesture(true,false,{100,100}); gesture(true,true,{100,100});
        touchResult=gesture(true,std::nullopt,{100,100}); require(!touchResult.tap,"inactive action is not a release click");
        gesture(true,false,{100,100}); gesture(true,true,{100,100}); gesture(true,true,{100,100},.6f);
        require(!gesture(true,false,{100,100}).tap,"long stationary hold does not become a short tap");
        gesture(true,true,{100,100}); gesture(true,true,{130,100});
        require(!gesture(true,false,{130,100}).tap,"horizontal swipe never becomes an accidental tap");
        gesture(true,true,{100,100});
        require(gesture(true,true,{100,70},.01f,false).wheel==36,"scroll direction can be reversed");
        touch.reset(); require(!gesture(true,false,{100,100}).tap,"mode switch cancels pending tap");
        require(Settings{}.touchMode,"new installations default to touch mode");
        auto temp=std::filesystem::temp_directory_path()/(L"ovrdesktop-settings-test-"+std::to_wstring(GetCurrentProcessId())+L".ini");
        { std::ofstream f(temp); f << "[capture]\nfps=999\nscale=nan\nmonitor=-1\n[screen]\nwidth_m=garbage\ndistance_m=0\n[input]\ndeadzone_px=999\nsmoothing_ms=nan\nswipe_pixels_per_notch=0\ngrab_stick_deadzone=1\ngrab_resize_m_per_second=nan\ngrab_distance_m_per_second=-1\n"; }
        auto settings=Settings::load(temp);
        require(settings.fps==144,"fps bounded"); expectNear(settings.scale,1,"reject NaN scale"); require(settings.monitor==0,"monitor bounded");
        expectNear(settings.width,1.6f,"reject invalid width"); expectNear(settings.distance,.25f,"distance bounded");
        expectNear(settings.deadzonePx,40,"deadzone range bounded"); expectNear(settings.smoothingMs,18,"invalid smoothing falls back");
        expectNear(settings.swipePixelsPerNotch,5,"swipe denominator bounded");
        expectNear(settings.grabStickDeadzone,.8f,"grab stick deadzone bounded below one");
        expectNear(settings.grabResizeSpeed,.8f,"invalid grab resize speed falls back");
        expectNear(settings.grabDistanceSpeed,.05f,"grab distance speed stays positive");
        settings.touchMode=true; settings.stabilization=false; settings.deadzonePx=14;
        require(settings.saveInteraction(temp),"persist input preferences");
        auto reloaded=Settings::load(temp);
        require(reloaded.touchMode && !reloaded.stabilization,"mode and filter toggles restored");
        expectNear(reloaded.deadzonePx,14,"radius restored"); require(reloaded.fps==144,"saving input preserves capture preferences");
        std::filesystem::remove(temp);
        testUpdater();
        std::cout << "PASS: " << checks << " checks (dual grip, runtime shutdown, geometry, both hands, input release, grab stick, jitter, swipe, toolbar, keyboard, settings)\n";
        return 0;
    } catch(const std::exception& error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
