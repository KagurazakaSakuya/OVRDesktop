#include "DesktopWindow.h"
#include "DesktopWindowText.h"
#include "AppResources.h"
#include "TrayIcon.h"
#include <dwmapi.h>
#include <windowsx.h>
#include <array>
#include <chrono>
#include <fstream>
#include <future>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>
#pragma comment(lib,"dwmapi.lib")
#pragma comment(lib,"shell32.lib")

namespace {
constexpr UINT UpdateMessage=WM_APP+71, ShowMessage=WM_APP+72, StopMessage=WM_APP+73, TrayMessage=WM_APP+74;
constexpr UINT TrayShow=200,TrayExit=201;
constexpr int HomeButton=100, SettingsButton=101, ExitButton=102, TouchButton=110, StabilizeButton=111;
constexpr int AdministratorButton=112, LanguageCombo=113;
constexpr int IntegrationButton=103, UpdateButton=104, StartupButton=114, NotificationsButton=115;
constexpr int UpdateCheckButton=116, UpdateInstallButton=117, UpdateOpenRepoButton=118;
constexpr int FirstAdjust=120, LastAdjust=129;
enum PreferenceField : unsigned {
    TouchPreference=1u<<0, StabilizePreference=1u<<1, RadiusPreference=1u<<2,
    SmoothingPreference=1u<<3, ResolutionPreference=1u<<4, RefreshPreference=1u<<5,
    ScalePreference=1u<<6, LanguagePreference=1u<<7
};
void mergePreferences(Settings& target,const Settings& edit,unsigned fields) {
    if(fields&TouchPreference) target.touchMode=edit.touchMode;
    if(fields&StabilizePreference) target.stabilization=edit.stabilization;
    if(fields&RadiusPreference) target.deadzonePx=edit.deadzonePx;
    if(fields&SmoothingPreference) target.smoothingMs=edit.smoothingMs;
    if(fields&ResolutionPreference) target.resolutionHeight=edit.resolutionHeight;
    if(fields&RefreshPreference) target.fps=edit.fps;
    if(fields&ScalePreference) target.scale=edit.scale;
    if(fields&LanguagePreference) target.languageChoice=edit.languageChoice;
}
constexpr COLORREF Background=RGB(17,21,29), Sidebar=RGB(23,29,39), Card=RGB(28,35,47);
constexpr COLORREF Foreground=RGB(235,241,250), Muted=RGB(145,160,181), Accent=RGB(101,210,226);
using WText=desktop::windowtext::Text;
using IText=desktop::i18n::Text;
const wchar_t* wt(WText value) { return desktop::windowtext::get(value); }
const wchar_t* it(IText value) { return desktop::i18n::get(value); }
void fill(HDC dc,RECT rect,COLORREF color) {
    const auto previous=SetDCBrushColor(dc,color);
    FillRect(dc,&rect,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetDCBrushColor(dc,previous);
}
void rounded(HDC dc,RECT rect,COLORREF color,int radius) {
    const auto previous=SetDCBrushColor(dc,color);
    auto oldBrush=SelectObject(dc,GetStockObject(DC_BRUSH));
    auto oldPen=SelectObject(dc,GetStockObject(NULL_PEN));
    RoundRect(dc,rect.left,rect.top,rect.right,rect.bottom,radius,radius);
    SelectObject(dc,oldPen); SelectObject(dc,oldBrush); SetDCBrushColor(dc,previous);
}
template<class T,size_t N> T nextValue(T current,int direction,const std::array<T,N>& values) {
    if(direction>0) { for(auto value:values) if(value>current) return value; return values.back(); }
    for(auto i=values.rbegin();i!=values.rend();++i) if(*i<current) return *i;
    return values.front();
}
}

struct DesktopWindow::Impl {
    struct StopSignal {
        static WPARAM nextToken() {
            static std::atomic<WPARAM> sequence{1};
            return sequence.fetch_add(1,std::memory_order_relaxed);
        }
        const WPARAM token=nextToken();
        HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        std::atomic<HWND> window{nullptr};
        void request() {
            SetEvent(event);
            // Popup menus run a nested message loop, so also post a wakeup.
            // The identity token makes a late post harmless if HWND is reused.
            if(auto hwnd=window.load()) PostMessageW(hwnd,StopMessage,token,0);
        }
        ~StopSignal() { if(event) CloseHandle(event); }
    };
    std::atomic<bool>& running;
    std::atomic<HWND> window{nullptr};
    std::atomic<bool> pending{false};
    std::atomic<bool> updatePosted{false};
    std::atomic<bool> administratorPending{false};
    std::atomic<bool> integrationPending{false};
    std::atomic<bool> updateActionPending{false};
    std::mutex mutex;
    Settings settings;
    desktop::Rect source{0,0,1920,1080};
    std::optional<Settings> changes;
    unsigned changedFields=0;
    std::optional<bool> administratorRequest;
    AdministratorInputState administratorState=AdministratorInputState::Disabled;
    IntegrationSnapshot integration;
    std::vector<DesktopIntegrationAction> integrationActions;
    desktop::updater::Snapshot updateState;
    std::vector<DesktopUpdateAction> updateActions;
    DesktopStatus status=DesktopStatus::Starting;
    std::wstring detail;
    std::thread thread;
    HANDLE showEvent=nullptr;
    std::wstring showEventName;
    std::shared_ptr<StopSignal> stopSignal=std::make_shared<StopSignal>();
    TrayIcon tray;
    UINT taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    HICON largeIcon=nullptr,smallIcon=nullptr;
    bool activate=true, settingsPage=false,integrationPage=false,updatePage=false;
    int dpi=96;
    desktop::i18n::Language displayedLanguage=desktop::i18n::Language::Count;
    desktop::i18n::Language fontLanguage=desktop::i18n::Language::Count;
    std::array<HFONT,5> fonts{};
    std::array<HWND,32> buttons{};
    size_t buttonCount=0;

    explicit Impl(Settings initial,std::atomic<bool>& active,bool foreground,std::wstring eventName)
        :running(active),settings(initial),showEventName(std::move(eventName)),activate(foreground) {
        if(!stopSignal->event) throw std::runtime_error("Cannot create desktop shutdown event");
        std::promise<bool> ready; auto result=ready.get_future();
        thread=std::thread([this,ready=std::move(ready)]() mutable { run(std::move(ready)); });
        if(!result.get()) { thread.join(); throw std::runtime_error("Cannot create desktop startup window"); }
    }
    ~Impl() {
        stopSignal->request();
        if(thread.joinable()) thread.join();
    }
    int px(int value) const { return MulDiv(value,dpi,96); }
    RECT rect(int x,int y,int width,int height) const { return {px(x),px(y),px(x+width),px(y+height)}; }
    void post() {
        if(auto hwnd=window.load()) {
            // One queued refresh is enough: it reads the latest model state.
            if(updatePosted.exchange(true,std::memory_order_acq_rel)) return;
            if(!PostMessageW(hwnd,UpdateMessage,0,0)) updatePosted.store(false,std::memory_order_release);
        }
    }
    void makeFonts() {
        for(auto font:fonts) if(font) DeleteObject(font);
        constexpr std::array<int,5> sizes{14,17,30,43,22};
        for(size_t i=0;i<fonts.size();++i) fonts[i]=CreateFontW(-px(sizes[i]),0,0,0,i==4?FW_BOLD:FW_MEDIUM,
            FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,
            DEFAULT_PITCH,desktop::i18n::font());
        fontLanguage=desktop::i18n::language();
        if(auto child=GetDlgItem(window.load(),LanguageCombo)) {
            SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(fonts[0]),TRUE);
            SendMessageW(child,CB_SETITEMHEIGHT,WPARAM(-1),px(26));
            SendMessageW(child,CB_SETITEMHEIGHT,0,px(26));
        }
    }
    void label(HDC dc,std::wstring_view text,RECT box,int font=0,COLORREF color=Foreground,UINT flags=DT_LEFT|DT_SINGLELINE|DT_VCENTER,bool fit=false) const {
        auto previous=SelectObject(dc,fonts[size_t(font)]); SetBkMode(dc,TRANSPARENT); SetTextColor(dc,color);
        if((flags&DT_VCENTER) && !(flags&DT_SINGLELINE)) {
            RECT measured=box;
            DrawTextW(dc,text.data(),int(text.size()),&measured,(flags&~DT_VCENTER)|DT_CALCRECT|DT_NOPREFIX);
            box.top+=std::max(0L,(box.bottom-box.top-(measured.bottom-measured.top))/2);
            flags&=~DT_VCENTER;
        }
        if(fit) desktop::i18n::drawLabel(dc,std::wstring(text).c_str(),box,flags);
        else DrawTextW(dc,text.data(),int(text.size()),&box,flags|DT_NOPREFIX);
        SelectObject(dc,previous);
    }
    void button(int id,const wchar_t* name) {
        auto hwnd=CreateWindowExW(0,L"BUTTON",name,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,
            0,0,0,0,window.load(),reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
        buttons[buttonCount++]=hwnd;
    }
    void position(int id,int x,int y,int width,int height,bool visible=true) const {
        HWND child=GetDlgItem(window.load(),id);
        MoveWindow(child,px(x),px(y),px(width),px(height),FALSE);
        ShowWindow(child,visible?SW_SHOWNA:SW_HIDE);
    }
    void layout() const {
        const auto hwnd=window.load();
        RECT client{};
        if(!hwnd || IsIconic(hwnd) || !GetClientRect(hwnd,&client) || client.right<=0 || client.bottom<=0) return;
        position(HomeButton,16,111,176,46); position(SettingsButton,16,165,176,46);
        position(IntegrationButton,16,219,176,46); position(UpdateButton,16,273,176,46);
        const int height=MulDiv(client.bottom,96,dpi);
        position(ExitButton,16,height-70,176,42);
        position(LanguageCombo,644,122,248,270,settingsPage);
        position(TouchButton,716,166,176,36,settingsPage);
        position(StabilizeButton,716,210,176,36,settingsPage);
        position(StartupButton,716,142,176,36,integrationPage);
        position(NotificationsButton,716,250,176,36,integrationPage);
        position(AdministratorButton,716,358,176,36,integrationPage);
        position(UpdateCheckButton,276,272,184,40,updatePage);
        position(UpdateInstallButton,476,272,204,40,updatePage);
        position(UpdateOpenRepoButton,696,272,170,40,updatePage);
        for(int i=0;i<10;++i) {
            int row=i/2;
            position(FirstAdjust+i,i%2?850:644,254+row*44+(row>=2?22:0),42,36,settingsPage);
        }
        // MoveWindow deliberately batches painting. The parent's clipping
        // excludes child controls, so invalidate those controls as well.
        RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    }
    void refresh() {
        bool touch=false,stabilize=false; AdministratorInputState administrator; int languageChoice=0;
        IntegrationSnapshot setup;
        desktop::updater::Snapshot update;
        {
            std::lock_guard<std::mutex> lock(mutex);
            touch=settings.touchMode; stabilize=settings.stabilization; administrator=administratorState; languageChoice=settings.languageChoice;
            setup=integration; update=updateState;
        }
        // Native controls can synchronously re-enter WM_DRAWITEM when their
        // text or enabled state changes. Never hold the model mutex here.
        const auto language=desktop::i18n::language();
        const auto combo=GetDlgItem(window.load(),LanguageCombo);
        if(displayedLanguage!=language) {
            displayedLanguage=language;
            if(fontLanguage!=language) makeFonts();
            SetWindowTextW(GetDlgItem(window.load(),HomeButton),wt(WText::Home));
            SetWindowTextW(GetDlgItem(window.load(),SettingsButton),wt(WText::Settings));
            SetWindowTextW(GetDlgItem(window.load(),IntegrationButton),wt(WText::Integration));
            SetWindowTextW(GetDlgItem(window.load(),UpdateButton),wt(WText::Update));
            SetWindowTextW(GetDlgItem(window.load(),ExitButton),wt(WText::Exit));
            SetWindowTextW(GetDlgItem(window.load(),UpdateCheckButton),wt(WText::UpdateCheckNow));
            SetWindowTextW(GetDlgItem(window.load(),UpdateInstallButton),wt(WText::UpdateDownloadInstall));
            SetWindowTextW(GetDlgItem(window.load(),UpdateOpenRepoButton),wt(WText::UpdateOpenGitHub));
            constexpr std::array<IText,5> names{IText::Radius,IText::Smoothing,IText::Resolution,IText::Refresh,IText::RenderScale};
            for(int i=0;i<10;++i) {
                const auto caption=std::wstring(it(names[size_t(i/2)]))+(i%2?L" +":L" −");
                SetWindowTextW(GetDlgItem(window.load(),FirstAdjust+i),caption.c_str());
            }
            SendMessageW(combo,CB_RESETCONTENT,0,0);
            SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(wt(WText::Automatic)));
            for(const auto* name:desktop::i18n::NativeLanguageNames) SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
        }
        if(SendMessageW(combo,CB_GETCURSEL,0,0)!=languageChoice) SendMessageW(combo,CB_SETCURSEL,WPARAM(languageChoice),0);
        auto caption=[&](int id,const wchar_t* value) {
            const auto child=GetDlgItem(window.load(),id); wchar_t current[256]{};
            GetWindowTextW(child,current,int(std::size(current)));
            if(std::wstring_view(current)!=value) SetWindowTextW(child,value);
        };
        caption(TouchButton,it(touch?IText::On:IText::Off));
        caption(StabilizeButton,it(stabilize?IText::On:IText::Off));
        caption(AdministratorButton,wt(administrator==AdministratorInputState::Enabled?WText::Disable:WText::Authorize));
        caption(StartupButton,setup.startup.state==IntegrationState::Enabled?it(IText::Off):it(IText::On));
        caption(NotificationsButton,wt(setup.notifications.state==IntegrationState::NeedsRestart?WText::Restart:
            setup.notifications.state==IntegrationState::Enabled?WText::Disable:WText::Authorize));
        const bool setupEnabled=!setup.busy && administrator!=AdministratorInputState::Starting;
        EnableWindow(GetDlgItem(window.load(),StartupButton),setupEnabled && setup.startup.state!=IntegrationState::Starting);
        EnableWindow(GetDlgItem(window.load(),NotificationsButton),setupEnabled && setup.notifications.state!=IntegrationState::Unavailable &&
            setup.notifications.state!=IntegrationState::Starting);
        const auto administratorButton=GetDlgItem(window.load(),AdministratorButton);
        const bool administratorEnabled=administrator!=AdministratorInputState::Starting && !setup.busy;
        if((IsWindowEnabled(administratorButton)!=FALSE)!=administratorEnabled) EnableWindow(administratorButton,administratorEnabled);
        EnableWindow(GetDlgItem(window.load(),UpdateCheckButton),!update.busy);
        EnableWindow(GetDlgItem(window.load(),UpdateInstallButton),!update.busy && update.state==desktop::updater::State::Available);
        EnableWindow(GetDlgItem(window.load(),UpdateOpenRepoButton),TRUE);
        InvalidateRect(window.load(),nullptr,FALSE);
        for(size_t i=0;i<buttonCount;++i) if(IsWindowVisible(buttons[i])) InvalidateRect(buttons[i],nullptr,FALSE);
    }
    void command(int id,int notification=BN_CLICKED) {
        if(id==int(TrayShow)) { showNow(true); return; }
        if(id==int(TrayExit)) id=ExitButton;
        if(id==HomeButton || id==SettingsButton || id==IntegrationButton || id==UpdateButton) {
            const bool enteringIntegration=id==IntegrationButton && !integrationPage;
            const bool enteringUpdate=id==UpdateButton && !updatePage;
            settingsPage=id==SettingsButton; integrationPage=id==IntegrationButton; updatePage=id==UpdateButton;
            if(enteringIntegration) {
                std::lock_guard<std::mutex> lock(mutex);
                integrationActions.push_back(DesktopIntegrationAction::Probe);
                integrationPending.store(true,std::memory_order_release);
            }
            if(enteringUpdate) {
                std::lock_guard<std::mutex> lock(mutex);
                if(updateState.state==desktop::updater::State::Idle && !updateState.busy) {
                    updateActions.push_back(DesktopUpdateAction::Check);
                    updateState.state=desktop::updater::State::Checking;
                    updateState.busy=true;
                    updateActionPending.store(true,std::memory_order_release);
                }
            }
            layout(); refresh(); return;
        }
        if(id==UpdateCheckButton) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                if(updateState.busy) return;
                updateActions.push_back(DesktopUpdateAction::Check);
                updateState.state=desktop::updater::State::Checking;
                updateState.busy=true;
                updateState.errorMessage.clear();
                updateActionPending.store(true,std::memory_order_release);
            }
            refresh(); return;
        }
        if(id==UpdateInstallButton) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                if(updateState.busy || updateState.state!=desktop::updater::State::Available) return;
                updateActions.push_back(DesktopUpdateAction::Install);
                updateState.state=desktop::updater::State::Downloading;
                updateState.busy=true;
                updateState.progressPercent=0;
                updateState.errorMessage.clear();
                updateActionPending.store(true,std::memory_order_release);
            }
            refresh(); return;
        }
        if(id==UpdateOpenRepoButton) {
            std::wstring url;
            {
                std::lock_guard<std::mutex> lock(mutex);
                url=updateState.releaseUrl.empty()?std::wstring(desktop::version::GitHubReleasesUrl):updateState.releaseUrl;
            }
            ShellExecuteW(window.load(),L"open",url.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
            return;
        }
        if(id==ExitButton) { running.store(false); DestroyWindow(window.load()); return; }
        if(id==LanguageCombo) {
            if(notification!=CBN_SELCHANGE) return;
            const auto selected=SendMessageW(GetDlgItem(window.load(),LanguageCombo),CB_GETCURSEL,0,0);
            if(selected<0 || selected>int(desktop::i18n::Language::Count)) return;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if(settings.languageChoice==int(selected)) return;
                settings.languageChoice=int(selected); changes=settings; changedFields|=LanguagePreference;
                pending.store(true,std::memory_order_release);
            }
            // The runtime applies the shared language and acknowledges this edit.
            // Keeping it the sole writer prevents an older acknowledgement from
            // racing a subsequent choice made in this window.
            return;
        }
        if(id==AdministratorButton) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                if(administratorState==AdministratorInputState::Starting || integration.busy) return;
                administratorRequest=administratorState!=AdministratorInputState::Enabled;
                administratorState=*administratorRequest?AdministratorInputState::Starting:AdministratorInputState::Disabled;
                administratorPending.store(true,std::memory_order_release);
            }
            refresh(); return;
        }
        if(id==StartupButton || id==NotificationsButton) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                if(integration.busy || administratorState==AdministratorInputState::Starting) return;
                if((id==StartupButton?integration.startup.state:integration.notifications.state)==IntegrationState::Starting) return;
                DesktopIntegrationAction action;
                if(id==StartupButton) {
                    action=integration.startup.state==IntegrationState::Enabled?DesktopIntegrationAction::StartupDisable:DesktopIntegrationAction::StartupEnable;
                    integration.startup.state=IntegrationState::Starting;
                } else {
                    if(integration.notifications.state==IntegrationState::Unavailable) return;
                    action=integration.notifications.state==IntegrationState::NeedsRestart?DesktopIntegrationAction::Restart:
                        integration.notifications.state==IntegrationState::Enabled?DesktopIntegrationAction::NotificationsDisable:DesktopIntegrationAction::NotificationsEnable;
                    integration.notifications.state=IntegrationState::Starting;
                }
                integrationActions.push_back(action); integration.busy=true;
                integrationPending.store(true,std::memory_order_release);
            }
            refresh(); return;
        }
        if(id!=TouchButton && id!=StabilizeButton && (id<FirstAdjust || id>LastAdjust)) return;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if(id==TouchButton) { settings.touchMode=!settings.touchMode; changedFields|=TouchPreference; }
            else if(id==StabilizeButton) { settings.stabilization=!settings.stabilization; changedFields|=StabilizePreference; }
            else {
                const int row=(id-FirstAdjust)/2,direction=(id-FirstAdjust)%2?1:-1;
                constexpr std::array<unsigned,5> fields{RadiusPreference,SmoothingPreference,ResolutionPreference,RefreshPreference,ScalePreference};
                changedFields|=fields[size_t(row)];
                switch(row) {
                case 0: settings.deadzonePx=std::clamp(settings.deadzonePx+direction*2.f,0.f,40.f); break;
                case 1: settings.smoothingMs=std::clamp(settings.smoothingMs+direction*2.f,0.f,100.f); break;
                case 2: settings.resolutionHeight=nextValue(settings.resolutionHeight,direction,std::array<int,5>{0,720,1080,1440,2160}); break;
                case 3: settings.fps=nextValue(settings.fps,direction,std::array<int,12>{0,10,15,20,30,45,60,72,80,90,120,144}); break;
                case 4: settings.scale=nextValue(settings.scale,direction,std::array<float,8>{.25f,.5f,.75f,1.f,1.25f,1.5f,1.75f,2.f}); break;
                }
            }
            changes=settings; pending.store(true,std::memory_order_release);
        }
        refresh();
    }
    void drawButton(HDC dc,RECT bounds,int id,UINT state) {
        const bool selected=(id==HomeButton && !settingsPage && !integrationPage && !updatePage) || (id==SettingsButton && settingsPage) ||
            (id==IntegrationButton && integrationPage) || (id==UpdateButton && updatePage);
        bool enabled=false,updateAvailable=false;
        { std::lock_guard<std::mutex> lock(mutex);
          updateAvailable=updateState.state==desktop::updater::State::Available;
          enabled=(id==TouchButton && settings.touchMode) || (id==StabilizeButton && settings.stabilization) ||
              (id==StartupButton && integration.startup.state==IntegrationState::Enabled) ||
              (id==NotificationsButton && integration.notifications.state==IntegrationState::Enabled) ||
              (id==AdministratorButton && administratorState==AdministratorInputState::Enabled) ||
              (id==UpdateInstallButton && updateAvailable); }
        const bool onUpdateCard=id==UpdateCheckButton || id==UpdateInstallButton || id==UpdateOpenRepoButton;
        fill(dc,bounds,id<=UpdateButton?Sidebar:(onUpdateCard?Card:Background));
        COLORREF color=selected?RGB(34,66,80):enabled?RGB(31,69,76):(onUpdateCard?RGB(38,48,64):Card);
        if(state&ODS_SELECTED) color=RGB(46,99,111);
        rounded(dc,bounds,color,px(10));
        wchar_t caption[256]{}; GetWindowTextW(GetDlgItem(window.load(),id),caption,int(std::size(caption)));
        const wchar_t* text=id>=FirstAdjust && id<=LastAdjust?(id%2?L"+":L"−"):caption;
        RECT inset=bounds; inset.left+=px(12); inset.right-=px(12);
        label(dc,text,inset,0,state&ODS_DISABLED?Muted:selected||enabled?Accent:Foreground,DT_CENTER|DT_VCENTER|DT_SINGLELINE,true);
        if(id==UpdateButton && updateAvailable) {
            const int dot=px(8);
            const int cx=bounds.right-px(18);
            const int cy=(bounds.top+bounds.bottom)/2;
            rounded(dc,{cx-dot/2,cy-dot/2,cx+dot/2,cy+dot/2},Accent,dot);
        }
        if(state&ODS_FOCUS) { InflateRect(&inset,-px(1),-px(7)); DrawFocusRect(dc,&inset); }
    }
    void drawLanguageItem(const DRAWITEMSTRUCT& item) {
        const bool selected=(item.itemState&ODS_SELECTED)!=0;
        fill(item.hDC,item.rcItem,selected?RGB(34,66,80):Card);
        wchar_t caption[128]{};
        if(item.itemID!=UINT(-1)) SendMessageW(item.hwndItem,CB_GETLBTEXT,item.itemID,reinterpret_cast<LPARAM>(caption));
        RECT inset=item.rcItem; inset.left+=px(10); inset.right-=px(6);
        label(item.hDC,caption,inset,0,selected?Accent:Foreground);
        if(item.itemState&ODS_FOCUS) { InflateRect(&inset,-px(1),-px(3)); DrawFocusRect(item.hDC,&inset); }
    }
    void paint(HDC dc,bool includeButtons=false) {
        RECT client{}; GetClientRect(window.load(),&client);
        fill(dc,client,Background); fill(dc,{0,0,px(208),client.bottom},Sidebar);
        fill(dc,{px(207),0,px(208),client.bottom},RGB(41,49,63));
        label(dc,L"OVR Desktop",rect(25,31,170,31),1);
        label(dc,std::wstring(L"v")+desktop::version::Current,rect(25,62,170,22),0,Muted);
        Settings copy; DesktopStatus currentStatus; std::wstring currentDetail; AdministratorInputState administrator;
        IntegrationState startupState,notificationState;
        desktop::updater::Snapshot update;
        { std::lock_guard<std::mutex> lock(mutex); copy=settings; currentStatus=status; currentDetail=detail; administrator=administratorState;
          startupState=integration.startup.state; notificationState=integration.notifications.state; update=updateState; }
        if(settingsPage) {
            label(dc,wt(WText::Settings),rect(248,31,520,49),2);
            label(dc,wt(WText::Language),rect(250,118,370,40),1);
            fill(dc,rect(250,159,642,1),RGB(35,44,57));
            const std::array<const wchar_t*,7> names{wt(WText::Touch),it(IText::Stabilize),it(IText::Radius),it(IText::Smoothing),it(IText::Resolution),it(IText::Refresh),it(IText::RenderScale)};
            std::array<std::array<wchar_t,64>,5> values{};
            swprintf_s(values[0].data(),values[0].size(),L"%d px",int(std::lround(copy.deadzonePx)));
            swprintf_s(values[1].data(),values[1].size(),L"%d ms",int(std::lround(copy.smoothingMs)));
            if(copy.resolutionHeight) swprintf_s(values[2].data(),values[2].size(),L"%dp",copy.resolutionHeight);
            else swprintf_s(values[2].data(),values[2].size(),L"%s",it(IText::Native));
            const auto refreshRate=desktop::i18n::refreshRateLabel(copy.fps==0,copy.effectiveFps());
            swprintf_s(values[3].data(),values[3].size(),L"%s",refreshRate.c_str());
            swprintf_s(values[4].data(),values[4].size(),L"%.2f ×",double(copy.scale));
            for(int i=0;i<7;++i) {
                int y=162+i*44+(i>=4?22:0);
                label(dc,names[size_t(i)],rect(250,y,i>=2?386:442,43),1);
                if(i>=2) label(dc,values[size_t(i-2)].data(),rect(690,y,155,43),0,Foreground,DT_CENTER|DT_SINGLELINE|DT_VCENTER,true);
                fill(dc,rect(250,y+42,642,1),RGB(35,44,57));
            }
        } else if(integrationPage) {
            label(dc,wt(WText::Integration),rect(248,31,640,49),2);
            auto setupStatus=[&](IntegrationState value) {
                switch(value) {
                case IntegrationState::Disabled: return WText::DisabledState;
                case IntegrationState::Starting: return WText::Processing;
                case IntegrationState::Enabled: return WText::EnabledState;
                case IntegrationState::NeedsAuthorization: return WText::AdminNeeded;
                case IntegrationState::NeedsRestart: return WText::RestartNeeded;
                case IntegrationState::Unavailable: return WText::Unavailable;
                default: return WText::SetupFailed;
                }
            };
            label(dc,wt(WText::Startup),rect(250,142,442,36),1);
            label(dc,wt(startupState==IntegrationState::Unavailable?WText::WaitingSteamVR:setupStatus(startupState)),rect(250,183,642,28),0,
                startupState==IntegrationState::Enabled?Accent:Muted);
            label(dc,wt(WText::Notifications),rect(250,250,442,36),1);
            label(dc,wt(setupStatus(notificationState)),rect(250,291,642,28),0,notificationState==IntegrationState::Enabled?Accent:Muted);
            label(dc,wt(WText::AdminAccess),rect(250,358,442,36),1);
            WText administratorText=WText::AdminDisabled;
            switch(administrator) {
            case AdministratorInputState::Disabled: break;
            case AdministratorInputState::Starting: administratorText=WText::AdminStarting; break;
            case AdministratorInputState::Enabled: administratorText=WText::AdminEnabled; break;
            case AdministratorInputState::NeedsAuthorization: administratorText=WText::AdminNeeded; break;
            }
            label(dc,wt(administratorText),rect(250,399,640,28),0,administrator==AdministratorInputState::Enabled?Accent:Muted);
        } else if(updatePage) {
            label(dc,wt(WText::Update),rect(248,31,640,49),2);
            rounded(dc,rect(250,108,642,228),Card,px(18));
            const std::wstring currentLabel=std::wstring(wt(WText::UpdateCurrentVersion))+L": v"+update.currentVersion;
            std::wstring latestDisplay=update.latestVersion.empty()?L"—":
                ((update.latestVersion[0]==L'v'||update.latestVersion[0]==L'V')?update.latestVersion:(L"v"+update.latestVersion));
            const std::wstring latestLabel=std::wstring(wt(WText::UpdateLatestVersion))+L": "+latestDisplay;
            label(dc,currentLabel,rect(276,128,290,30),1,Foreground,DT_LEFT|DT_SINGLELINE|DT_VCENTER,true);
            label(dc,latestLabel,rect(576,128,290,30),1,
                update.state==desktop::updater::State::Available?Accent:Foreground,DT_LEFT|DT_SINGLELINE|DT_VCENTER,true);
            const std::wstring repoLine=std::wstring(L"GitHub: ")+desktop::version::GitHubOwner+L"/"+desktop::version::GitHubRepo;
            label(dc,repoLine,rect(276,162,590,24),0,Muted);

            std::wstring statusLine;
            COLORREF statusColor=Muted;
            switch(update.state) {
            case desktop::updater::State::Idle:
                statusLine=wt(WText::UpdateIdle); break;
            case desktop::updater::State::Checking:
                statusLine=wt(WText::UpdateChecking); statusColor=Accent; break;
            case desktop::updater::State::UpToDate:
                statusLine=wt(WText::UpdateUpToDate); statusColor=RGB(116,223,181); break;
            case desktop::updater::State::Available:
                statusLine=wt(WText::UpdateAvailable); statusColor=Accent; break;
            case desktop::updater::State::Downloading: {
                wchar_t buf[128]{};
                if(update.bytesTotal>0) {
                    swprintf_s(buf,L"%s %d%% (%.1f / %.1f MB)",wt(WText::UpdateDownloading),update.progressPercent,
                        double(update.bytesDownloaded)/(1024.0*1024.0),double(update.bytesTotal)/(1024.0*1024.0));
                } else {
                    swprintf_s(buf,L"%s %.1f MB",wt(WText::UpdateDownloading),double(update.bytesDownloaded)/(1024.0*1024.0));
                }
                statusLine=buf; statusColor=Accent; break;
            }
            case desktop::updater::State::Applying:
                statusLine=wt(WText::UpdateApplying); statusColor=Accent; break;
            case desktop::updater::State::Error:
                statusLine=wt(WText::UpdateFailed);
                if(!update.errorMessage.empty()) statusLine+=L" "+update.errorMessage;
                statusColor=RGB(245,154,132); break;
            }
            label(dc,statusLine,rect(276,196,590,34),0,statusColor,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
            if(update.state==desktop::updater::State::Downloading || update.state==desktop::updater::State::Applying) {
                rounded(dc,rect(276,240,590,12),RGB(41,52,68),px(6));
                const int pct=std::clamp(update.progressPercent,0,100);
                const int fillWidth=std::max(pct>0?12:0,590*pct/100);
                if(fillWidth>0) rounded(dc,rect(276,240,fillWidth,12),Accent,px(6));
            }
            rounded(dc,rect(250,356,642,250),Card,px(18));
            std::wstring notesHeading=wt(WText::UpdateReleaseNotes);
            if(!update.releaseTitle.empty()) notesHeading+=L" · "+update.releaseTitle;
            label(dc,notesHeading,rect(276,372,590,30),1,Foreground,DT_LEFT|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
            fill(dc,rect(276,408,590,1),RGB(41,52,68));
            const bool hasNotes=!update.releaseNotes.empty();
            label(dc,hasNotes?std::wstring_view(update.releaseNotes):std::wstring_view(wt(WText::UpdateNoNotes)),
                rect(276,422,590,168),0,hasNotes?Foreground:Muted,DT_LEFT|DT_WORDBREAK|DT_END_ELLIPSIS);
        } else {
            label(dc,wt(WText::Home),rect(248,31,520,49),2);
            const bool ready=currentStatus==DesktopStatus::Ready;
            const bool error=currentStatus==DesktopStatus::Error;
            const COLORREF statusColor=error?RGB(245,154,132):ready?RGB(116,223,181):Accent;
            rounded(dc,rect(250,147,642,187),Card,px(20));
            rounded(dc,rect(278,185,76,76),ready?RGB(29,69,57):RGB(35,54,72),px(76));
            if(ready) {
                HPEN pen=CreatePen(PS_SOLID,px(4),statusColor); auto old=SelectObject(dc,pen);
                MoveToEx(dc,px(297),px(223),nullptr); LineTo(dc,px(310),px(236)); LineTo(dc,px(334),px(210));
                SelectObject(dc,old); DeleteObject(pen);
            } else label(dc,error?L"!":L"…",rect(278,182,76,78),3,statusColor,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            WText statusText=WText::Starting;
            switch(currentStatus) {
            case DesktopStatus::Starting: break;
            case DesktopStatus::WaitingSteamVR: statusText=WText::WaitingSteamVR; break;
            case DesktopStatus::WaitingHeadset: statusText=WText::WaitingHeadset; break;
            case DesktopStatus::Ready: statusText=WText::Ready; break;
            case DesktopStatus::Error: statusText=WText::Error; break;
            }
            label(dc,wt(statusText),rect(378,180,486,89),2,statusColor,DT_LEFT|DT_WORDBREAK);
            if(!currentDetail.empty()) label(dc,currentDetail,rect(278,279,585,40),0,Muted,DT_LEFT|DT_WORDBREAK|DT_END_ELLIPSIS);
            rounded(dc,rect(250,361,642,171),RGB(25,40,51),px(18));
            label(dc,wt(WText::Gesture),rect(278,402,586,80),4,Foreground,DT_CENTER|DT_VCENTER|DT_WORDBREAK);
            label(dc,wt(WText::Background),rect(250,570,642,52),0,Muted,DT_LEFT|DT_WORDBREAK);
        }
        if(includeButtons) for(size_t i=0;i<buttonCount;++i) {
            if(!IsWindowVisible(buttons[i])) continue;
            RECT bounds{}; GetWindowRect(buttons[i],&bounds); MapWindowPoints(nullptr,window.load(),reinterpret_cast<POINT*>(&bounds),2);
            drawButton(dc,bounds,GetDlgCtrlID(buttons[i]),0);
        }
        if(includeButtons && settingsPage) {
            const auto combo=GetDlgItem(window.load(),LanguageCombo);
            RECT bounds{}; GetWindowRect(combo,&bounds); MapWindowPoints(nullptr,window.load(),reinterpret_cast<POINT*>(&bounds),2);
            const int saved=SaveDC(dc); SetViewportOrgEx(dc,bounds.left,bounds.top,nullptr);
            SendMessageW(combo,WM_PRINT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT|PRF_NONCLIENT|PRF_CHILDREN);
            RestoreDC(dc,saved);
        }
    }
    void showNow(bool foreground) {
        HWND hwnd=window.load();
        if(!hwnd || !running.load()) return;
        tray.remove();
        ShowWindow(hwnd,foreground?SW_SHOWNORMAL:SW_SHOWNOACTIVATE);
        // Windows can override the first ShowWindow with STARTUPINFO's hidden
        // flag (SteamVR/background launchers). The requested native window must
        // still appear, without activating when launched in the background.
        SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_SHOWWINDOW|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        if(foreground) SetForegroundWindow(hwnd);
        RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    }
    void loadIcons() {
        const auto module=GetModuleHandleW(nullptr);
        largeIcon=static_cast<HICON>(LoadImageW(module,MAKEINTRESOURCEW(IDI_OVRDESKTOP),IMAGE_ICON,
            GetSystemMetricsForDpi(SM_CXICON,UINT(dpi)),GetSystemMetricsForDpi(SM_CYICON,UINT(dpi)),LR_SHARED));
        smallIcon=static_cast<HICON>(LoadImageW(module,MAKEINTRESOURCEW(IDI_OVRDESKTOP),IMAGE_ICON,
            GetSystemMetricsForDpi(SM_CXSMICON,UINT(dpi)),GetSystemMetricsForDpi(SM_CYSMICON,UINT(dpi)),LR_SHARED));
        if(!largeIcon) largeIcon=LoadIconW(nullptr,IDI_APPLICATION);
        if(!smallIcon) smallIcon=largeIcon;
        if(auto hwnd=window.load()) {
            SendMessageW(hwnd,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(largeIcon));
            SendMessageW(hwnd,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(smallIcon));
        }
        tray.updateIcon(smallIcon);
    }
    void hideToTray() {
        const auto hwnd=window.load();
        if(!running.load()) { DestroyWindow(hwnd); return; }
        // Leave the launcher reachable if Explorer cannot accept the icon.
        if(tray.add(hwnd,smallIcon,TrayMessage)) ShowWindow(hwnd,SW_HIDE);
        else std::cerr<<"Cannot add the OVR Desktop tray icon; window remains visible.\n";
    }
    void trayMenu() {
        HMENU menu=CreatePopupMenu();
        if(!menu) { showNow(true); return; }
        AppendMenuW(menu,MF_STRING,TrayShow,wt(WText::ShowWindow));
        AppendMenuW(menu,MF_STRING,TrayExit,wt(WText::Exit));
        SetMenuDefaultItem(menu,TrayShow,FALSE);
        const auto hwnd=window.load(); POINT point{}; GetCursorPos(&point);
        NOTIFYICONIDENTIFIER identifier{}; identifier.cbSize=sizeof(identifier); identifier.hWnd=hwnd; identifier.uID=TrayIcon::Id;
        RECT iconRect{};
        if(SUCCEEDED(Shell_NotifyIconGetRect(&identifier,&iconRect))) { point.x=iconRect.left; point.y=iconRect.top; }
        SetForegroundWindow(hwnd);
        const auto selected=TrackPopupMenu(menu,TPM_RIGHTBUTTON|TPM_RETURNCMD|TPM_NONOTIFY,point.x,point.y,0,hwnd,nullptr);
        DestroyMenu(menu);
        if(selected==TrayShow || selected==TrayExit) command(int(selected));
        else tray.focus();
        if(IsWindow(hwnd)) PostMessageW(hwnd,WM_NULL,0,0);
    }
    static LRESULT CALLBACK procedure(HWND hwnd,UINT message,WPARAM wp,LPARAM lp) {
        try { return dispatch(hwnd,message,wp,lp); }
        catch(const std::exception& error) { std::cerr << "Desktop window failed: " << error.what() << '\n'; }
        catch(...) { std::cerr << "Desktop window failed with an unknown error.\n"; }
        // Exceptions must never cross a Windows callback boundary.
        if(auto self=reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA))) self->running.store(false);
        if(message!=WM_NCCREATE && message!=WM_DESTROY) PostMessageW(hwnd,StopMessage,0,0);
        return 0;
    }
    static LRESULT dispatch(HWND hwnd,UINT message,WPARAM wp,LPARAM lp) {
        auto self=reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE) {
            self=static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self)); self->window.store(hwnd);
            self->stopSignal->window.store(hwnd);
        }
        if(!self) return DefWindowProcW(hwnd,message,wp,lp);
        if(self->taskbarCreated && message==self->taskbarCreated) {
            self->tray.shellRestarted();
            if(self->running.load() && !IsWindowVisible(hwnd) && !self->tray.add(hwnd,self->smallIcon,TrayMessage))
                self->showNow(false);
            return 0;
        }
        switch(message) {
        case WM_CLOSE: self->hideToTray(); return 0;
        case StopMessage:
            if(wp && wp!=self->stopSignal->token) return 0;
            EndMenu(); DestroyWindow(hwnd); return 0;
        case ShowMessage: self->showNow(wp!=0); return 0;
        case UpdateMessage:
            self->updatePosted.store(false,std::memory_order_release);
            self->refresh(); return 0;
        case WM_COMMAND: self->command(LOWORD(wp),HIWORD(wp)); return 0;
        case TrayMessage: {
            if(!self->tray.present()) return 0;
            const bool modern=self->tray.version4();
            const UINT icon=modern?HIWORD(lp):UINT(wp),event=modern?LOWORD(lp):UINT(lp);
            if(icon!=TrayIcon::Id) return 0;
            if(event==NIN_SELECT || event==NIN_KEYSELECT || event==WM_LBUTTONDBLCLK || (!modern && event==WM_LBUTTONUP))
                self->showNow(true);
            else if(event==WM_CONTEXTMENU || (!modern && event==WM_RBUTTONUP)) self->trayMenu();
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_SIZE: if(wp!=SIZE_MINIMIZED && self->buttonCount) self->layout(); return 0;
        case WM_MEASUREITEM: {
            auto item=reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
            if(item->CtlID==LanguageCombo) { item->itemHeight=UINT(self->px(26)); return TRUE; }
            break;
        }
        case WM_CTLCOLORLISTBOX: {
            auto dc=reinterpret_cast<HDC>(wp); SetTextColor(dc,Foreground); SetBkColor(dc,Card); SetDCBrushColor(dc,Card);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        case WM_DRAWITEM: {
            auto item=reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            if(item->CtlID==LanguageCombo) { self->drawLanguageItem(*item); return TRUE; }
            self->drawButton(item->hDC,item->rcItem,int(item->CtlID),item->itemState); return TRUE;
        }
        case WM_PRINTCLIENT: self->paint(reinterpret_cast<HDC>(wp),true); GdiFlush(); return 0;
        case WM_PAINT: {
            PAINTSTRUCT paint{}; HDC dc=BeginPaint(hwnd,&paint);
            const int width=paint.rcPaint.right-paint.rcPaint.left,height=paint.rcPaint.bottom-paint.rcPaint.top;
            if(width>0 && height>0) {
                // Keep buffering transient and bounded by the damaged region.
                // A small exposed strip must not allocate a full-window bitmap.
                HDC buffer=CreateCompatibleDC(dc); HBITMAP bitmap=CreateCompatibleBitmap(dc,width,height);
                if(buffer && bitmap) {
                    auto old=SelectObject(buffer,bitmap);
                    SetViewportOrgEx(buffer,-paint.rcPaint.left,-paint.rcPaint.top,nullptr);
                    self->paint(buffer);
                    BitBlt(dc,paint.rcPaint.left,paint.rcPaint.top,width,height,buffer,paint.rcPaint.left,paint.rcPaint.top,SRCCOPY);
                    SelectObject(buffer,old);
                } else self->paint(dc);
                if(bitmap) DeleteObject(bitmap);
                if(buffer) DeleteDC(buffer);
            }
            EndPaint(hwnd,&paint); return 0;
        }
        case WM_DPICHANGED: {
            self->dpi=HIWORD(wp); self->makeFonts(); self->loadIcons(); auto bounds=reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd,nullptr,bounds->left,bounds->top,bounds->right-bounds->left,bounds->bottom-bounds->top,SWP_NOACTIVATE|SWP_NOZORDER);
            self->layout(); return 0;
        }
        case WM_GETMINMAXINFO: {
            auto info=reinterpret_cast<MINMAXINFO*>(lp);
            info->ptMinTrackSize={self->px(956),self->px(680)}; return 0;
        }
        case WM_DESTROY:
            self->stopSignal->window.store(nullptr);
            self->tray.remove(); self->window.store(nullptr); PostQuitMessage(0); return 0;
        }
        return DefWindowProcW(hwnd,message,wp,lp);
    }
    void run(std::promise<bool> ready) {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        dpi=int(GetDpiForSystem()); makeFonts(); loadIcons();
        WNDCLASSEXW wc{}; wc.cbSize=sizeof(wc); wc.lpfnWndProc=procedure; wc.hInstance=GetModuleHandleW(nullptr);
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.hIcon=largeIcon; wc.hIconSm=smallIcon;
        wc.lpszClassName=L"OVRDesktop.LauncherWindow"; RegisterClassExW(&wc);
        RECT frame=rect(0,0,936,646); constexpr DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
        AdjustWindowRectExForDpi(&frame,style,FALSE,0,UINT(dpi));
        const int width=frame.right-frame.left,height=frame.bottom-frame.top;
        HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"OVR Desktop",style,
            (GetSystemMetrics(SM_CXSCREEN)-width)/2,(GetSystemMetrics(SM_CYSCREEN)-height)/2,width,height,nullptr,nullptr,wc.hInstance,this);
        if(!hwnd) { ready.set_value(false); for(auto font:fonts) if(font) DeleteObject(font); return; }
        // Explorer remains able to restore the tray after a restart when the
        // user explicitly launches the main program as administrator.
        ChangeWindowMessageFilterEx(hwnd,TrayMessage,MSGFLT_ALLOW,nullptr);
        if(taskbarCreated) ChangeWindowMessageFilterEx(hwnd,taskbarCreated,MSGFLT_ALLOW,nullptr);
        loadIcons();
        const BOOL dark=TRUE; DwmSetWindowAttribute(hwnd,20,&dark,sizeof(dark));
        // refresh() supplies localized captions once before the parent is shown.
        button(HomeButton,L""); button(SettingsButton,L""); button(ExitButton,L""); button(IntegrationButton,L""); button(UpdateButton,L"");
        button(TouchButton,L""); button(StabilizeButton,L"");
        button(AdministratorButton,L"");
        button(StartupButton,L""); button(NotificationsButton,L"");
        button(UpdateCheckButton,L""); button(UpdateInstallButton,L""); button(UpdateOpenRepoButton,L"");
        auto combo=CreateWindowExW(0,L"COMBOBOX",L"",WS_CHILD|WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL,
            0,0,0,0,hwnd,reinterpret_cast<HMENU>(INT_PTR(LanguageCombo)),wc.hInstance,nullptr);
        if(!combo) { DestroyWindow(hwnd); ready.set_value(false); for(auto font:fonts) if(font) DeleteObject(font); return; }
        SendMessageW(combo,WM_SETFONT,reinterpret_cast<WPARAM>(fonts[0]),FALSE);
        SendMessageW(combo,CB_SETITEMHEIGHT,WPARAM(-1),px(26));
        SendMessageW(combo,CB_SETITEMHEIGHT,0,px(26));
        SendMessageW(combo,CB_SETMINVISIBLE,9,0);
        for(int i=0;i<10;++i) button(FirstAdjust+i,L"");
        layout(); refresh();
        showEvent=CreateEventW(nullptr,FALSE,FALSE,showEventName.c_str());
        showNow(activate); ready.set_value(true);
        // A named event restores the single instance. Wait for it alongside
        // window messages so an idle/hidden launcher needs no polling timer.
        HANDLE waitHandles[]{stopSignal->event,showEvent};
        const DWORD eventCount=showEvent?2:1;
        bool quit=false; MSG message{};
        while(!quit) {
            const auto result=MsgWaitForMultipleObjectsEx(eventCount,waitHandles,
                INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            if(result==WAIT_FAILED) {
                running.store(false); DestroyWindow(hwnd); break;
            }
            if(result==WAIT_OBJECT_0) { if(IsWindow(hwnd)) DestroyWindow(hwnd); break; }
            if(showEvent && result==WAIT_OBJECT_0+1) showNow(true);
            while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) {
                if(message.message==WM_QUIT) { quit=true; break; }
                if(!IsDialogMessageW(hwnd,&message)) { TranslateMessage(&message); DispatchMessageW(&message); }
            }
        }
        if(showEvent) CloseHandle(showEvent);
        for(auto font:fonts) if(font) DeleteObject(font);
    }
};

DesktopWindow::DesktopWindow(Settings initial,std::atomic<bool>& running,bool activate)
    :DesktopWindow(initial,running,activate,L"Local\\OVRDesktop.ShowWindow") {}
DesktopWindow::DesktopWindow(Settings initial,std::atomic<bool>& running,bool activate,std::wstring showEventName)
    :impl_(std::make_unique<Impl>(initial,running,activate,std::move(showEventName))) {}
DesktopWindow::~DesktopWindow()=default;
void DesktopWindow::setStatus(DesktopStatus status,std::wstring detail) {
    { std::lock_guard<std::mutex> lock(impl_->mutex);
      if(impl_->status==status && impl_->detail==detail) return;
      impl_->status=status; impl_->detail=std::move(detail); }
    impl_->post();
}
void DesktopWindow::setSettings(const Settings& settings,desktop::Rect source) {
    { std::lock_guard<std::mutex> lock(impl_->mutex);
      impl_->settings=settings; impl_->source=source;
      // The VR loop can acknowledge an earlier edit while another click arrives.
      // Retain only fields the window actually edited. An unrelated pending
      // language/quality edit must not undo a newer VR toolbar preference.
      if(impl_->changes) {
          mergePreferences(impl_->settings,*impl_->changes,impl_->changedFields);
          impl_->changes=impl_->settings;
      } }
    impl_->post();
}
std::optional<Settings> DesktopWindow::takeSettings() {
    if(!impl_->pending.load(std::memory_order_acquire)) return {};
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto result=std::move(impl_->changes); impl_->changes.reset(); impl_->changedFields=0;
    impl_->pending.store(false,std::memory_order_release); return result;
}
void DesktopWindow::setAdministratorState(AdministratorInputState state) {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if(impl_->administratorRequest || impl_->administratorState==state) return;
        impl_->administratorState=state;
    }
    impl_->post();
}
std::optional<bool> DesktopWindow::takeAdministratorRequest() {
    if(!impl_->administratorPending.load(std::memory_order_acquire)) return {};
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto result=impl_->administratorRequest; impl_->administratorRequest.reset();
    impl_->administratorPending.store(false,std::memory_order_release); return result;
}
void DesktopWindow::show() { if(auto hwnd=impl_->window.load()) PostMessageW(hwnd,ShowMessage,TRUE,0); }
void DesktopWindow::setIntegrationState(const IntegrationSnapshot& state) {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if(!impl_->integrationActions.empty()) return;
        if(impl_->integration.startup.state==state.startup.state && impl_->integration.notifications.state==state.notifications.state && impl_->integration.busy==state.busy) return;
        impl_->integration=state;
    }
    impl_->post();
}
std::optional<DesktopIntegrationAction> DesktopWindow::takeIntegrationAction() {
    if(!impl_->integrationPending.load(std::memory_order_acquire)) return {};
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if(impl_->integrationActions.empty()) return {};
    const auto action=impl_->integrationActions.front(); impl_->integrationActions.erase(impl_->integrationActions.begin());
    impl_->integrationPending.store(!impl_->integrationActions.empty(),std::memory_order_release);
    return action;
}
void DesktopWindow::setUpdateState(const desktop::updater::Snapshot& state) {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if(!impl_->updateActions.empty()) return;
        impl_->updateState=state;
    }
    impl_->post();
}
std::optional<DesktopUpdateAction> DesktopWindow::takeUpdateAction() {
    if(!impl_->updateActionPending.load(std::memory_order_acquire)) return {};
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if(impl_->updateActions.empty()) return {};
    const auto action=impl_->updateActions.front(); impl_->updateActions.erase(impl_->updateActions.begin());
    impl_->updateActionPending.store(!impl_->updateActions.empty(),std::memory_order_release);
    return action;
}
bool DesktopWindow::valid() const { return impl_->window.load()!=nullptr; }
std::function<void()> DesktopWindow::shutdownNotifier() const {
    return [signal=impl_->stopSignal]() { signal->request(); };
}

#include "../tests/DesktopRepaintTests.h"

int desktopRepaintSelfTest(const std::filesystem::path& outputDir) {
    std::filesystem::create_directories(outputDir);
    desktop::i18n::setLanguageChoice(0);
    const auto fixtureEvent=L"Local\\OVRDesktop.Test.Repaint."+std::to_wstring(GetCurrentProcessId());
    std::atomic<bool> running{true}; DesktopWindow window(Settings{},running,false,fixtureEvent);
    if(!window.valid()) throw std::runtime_error("Repaint fixture could not create its window");
    verifyDesktopRepaint(window.impl_->window.load(),ShowMessage,ExitButton,HomeButton,SettingsButton,IntegrationButton,UpdateMessage,outputDir);
    std::cout << "DESKTOP REPAINT PASS: minimized layout, native restore, tray restore, page changes and visible exit-button pixels.\n";
    return 0;
}

int desktopWindowSelfTest(const std::filesystem::path& outputDir) {
    std::filesystem::create_directories(outputDir);
    desktop::i18n::setLanguageChoice(0);
    const auto fixtureEvent=L"Local\\OVRDesktop.Test.ShowWindow."+std::to_wstring(GetCurrentProcessId());
    std::atomic<bool> running{true}; DesktopWindow window(Settings{},running,false,fixtureEvent);
    if(!window.valid()) throw std::runtime_error("Desktop window creation failed");
    auto hwnd=window.impl_->window.load();
    if(!FindResourceW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDI_OVRDESKTOP),RT_GROUP_ICON) ||
       !SendMessageW(hwnd,WM_GETICON,ICON_BIG,0) || !SendMessageW(hwnd,WM_GETICON,ICON_SMALL,0))
        throw std::runtime_error("Embedded application/window icons unavailable");
    auto save=[&](const wchar_t* filename) {
        SendMessageW(hwnd,UpdateMessage,0,0);
        RECT client{}; GetClientRect(hwnd,&client); HDC dc=CreateCompatibleDC(nullptr);
        BITMAPINFO info{}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER); info.bmiHeader.biWidth=client.right;
        info.bmiHeader.biHeight=-client.bottom; info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32;
        void* pixels=nullptr; HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
        if(!dc || !bitmap || !pixels) throw std::runtime_error("Desktop window capture allocation failed");
        auto old=SelectObject(dc,bitmap); SendMessageW(hwnd,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT|PRF_CHILDREN); GdiFlush();
        BITMAPFILEHEADER file{}; file.bfType=0x4d42; file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER);
        const DWORD bytes=DWORD(client.right*client.bottom*4); file.bfSize=file.bfOffBits+bytes;
        std::ofstream stream(outputDir/filename,std::ios::binary);
        stream.write(reinterpret_cast<const char*>(&file),sizeof(file));
        stream.write(reinterpret_cast<const char*>(&info.bmiHeader),sizeof(info.bmiHeader));
        stream.write(static_cast<const char*>(pixels),bytes);
        const bool succeeded=bool(stream); SelectObject(dc,old); DeleteObject(bitmap); DeleteDC(dc);
        if(!succeeded) throw std::runtime_error("Cannot save desktop window preview");
    };
    window.setStatus(DesktopStatus::Ready); save(L"desktop-home.bmp");
    SendMessageW(hwnd,WM_COMMAND,SettingsButton,0); save(L"desktop-settings.bmp");
    Settings automaticRate;
    if(automaticRate.fps!=0 || automaticRate.effectiveFps()!=60.f) throw std::runtime_error("Refresh rate must default to automatic with a 60 Hz fallback");
    automaticRate.headsetRefreshHz=90.f; window.setSettings(automaticRate); save(L"desktop-settings-auto-90.bmp");
    if(window.takeSettings()) throw std::runtime_error("Headset refresh detection produced a preference edit");
    SendMessageW(hwnd,WM_COMMAND,FirstAdjust+7,0);
    automaticRate.headsetRefreshHz=120.f; window.setSettings(automaticRate);
    auto refreshEdit=window.takeSettings();
    if(!refreshEdit || refreshEdit->fps!=10 || refreshEdit->effectiveFps()!=10.f || refreshEdit->headsetRefreshHz!=120.f)
        throw std::runtime_error("A headset update overwrote a pending manual refresh preference");
    SendMessageW(hwnd,WM_COMMAND,FirstAdjust+6,0); refreshEdit=window.takeSettings();
    if(!refreshEdit || refreshEdit->fps!=0 || refreshEdit->effectiveFps()!=120.f)
        throw std::runtime_error("Refresh controls cannot return to the detected automatic rate");
    for(const auto choice:std::array<int,2>{6,8}) {
        automaticRate.languageChoice=choice; automaticRate.headsetRefreshHz=119.88f;
        desktop::i18n::setLanguageChoice(choice); window.setSettings(automaticRate);
        save(choice==6?L"desktop-settings-auto-de.bmp":L"desktop-settings-auto-es.bmp");
    }
    desktop::i18n::setLanguageChoice(0); window.setSettings(Settings{});
    SendMessageW(hwnd,WM_COMMAND,IntegrationButton,0);
    if(window.takeIntegrationAction()!=DesktopIntegrationAction::Probe || !IsWindowVisible(GetDlgItem(hwnd,AdministratorButton)) ||
        IsWindowVisible(GetDlgItem(hwnd,LanguageCombo))) throw std::runtime_error("Integration navigation did not expose in-app setup");
    if(!IsWindowEnabled(GetDlgItem(hwnd,AdministratorButton))) throw std::runtime_error("Read-only navigation blocks administrator setup");
    SendMessageW(hwnd,WM_COMMAND,IntegrationButton,0);
    if(window.takeIntegrationAction()) throw std::runtime_error("Clicking the current setup page repeats its permission probe");
    IntegrationSnapshot setupState;
    setupState.startup.state=IntegrationState::Starting; setupState.notifications.state=IntegrationState::Enabled;
    window.setIntegrationState(setupState); SendMessageW(hwnd,UpdateMessage,0,0);
    if(IsWindowEnabled(GetDlgItem(hwnd,StartupButton)) || !IsWindowEnabled(GetDlgItem(hwnd,NotificationsButton)) ||
        !IsWindowEnabled(GetDlgItem(hwnd,AdministratorButton))) throw std::runtime_error("A startup read-only probe blocks unrelated setup controls");
    SendMessageW(hwnd,WM_COMMAND,StartupButton,0);
    if(window.takeIntegrationAction()) throw std::runtime_error("Unknown startup state accepted a premature toggle");
    setupState.startup.state=IntegrationState::Enabled; setupState.notifications.state=IntegrationState::NeedsAuthorization;
    window.setIntegrationState(setupState); SendMessageW(hwnd,UpdateMessage,0,0);
    save(L"desktop-integration.bmp");
    SendMessageW(hwnd,WM_COMMAND,UpdateButton,0);
    if(window.takeUpdateAction()!=DesktopUpdateAction::Check || !IsWindowVisible(GetDlgItem(hwnd,UpdateCheckButton)))
        throw std::runtime_error("Opening Updates page did not trigger initial GitHub check");
    desktop::updater::Snapshot updateFixture;
    updateFixture.state=desktop::updater::State::Available;
    updateFixture.latestVersion=L"v1.1.0";
    updateFixture.releaseTitle=L"OVR Desktop v1.1.0";
    updateFixture.releaseNotes=L"- Fix Pico 4 Ultra overlay transparency\r\n- Add GitHub OTA auto-update";
    updateFixture.assetName=L"OVRDesktop-win64.zip";
    window.setUpdateState(updateFixture); SendMessageW(hwnd,UpdateMessage,0,0);
    if(!IsWindowEnabled(GetDlgItem(hwnd,UpdateInstallButton)))
        throw std::runtime_error("Available update did not enable Download & update button");
    save(L"desktop-update-available.bmp");
    SendMessageW(hwnd,WM_COMMAND,UpdateInstallButton,0);
    if(window.takeUpdateAction()!=DesktopUpdateAction::Install)
        throw std::runtime_error("Clicking Download & update did not queue update install");
    updateFixture.state=desktop::updater::State::Downloading;
    updateFixture.busy=true; updateFixture.progressPercent=62; updateFixture.bytesDownloaded=1600000; updateFixture.bytesTotal=2580000;
    window.setUpdateState(updateFixture); SendMessageW(hwnd,UpdateMessage,0,0);
    if(IsWindowEnabled(GetDlgItem(hwnd,UpdateCheckButton)) || IsWindowEnabled(GetDlgItem(hwnd,UpdateInstallButton)))
        throw std::runtime_error("Downloading update left update action buttons enabled");
    save(L"desktop-update-downloading.bmp");
    updateFixture.state=desktop::updater::State::UpToDate; updateFixture.busy=false;
    window.setUpdateState(updateFixture); SendMessageW(hwnd,UpdateMessage,0,0);
    SendMessageW(hwnd,WM_COMMAND,IntegrationButton,0);
    (void)window.takeIntegrationAction();
    window.setIntegrationState(setupState); SendMessageW(hwnd,UpdateMessage,0,0);
    SendMessageW(hwnd,WM_COMMAND,StartupButton,0);
    if(window.takeIntegrationAction()!=DesktopIntegrationAction::StartupDisable) throw std::runtime_error("Startup toggle did not queue the in-app operation");
    SendMessageW(hwnd,WM_COMMAND,NotificationsButton,0);
    if(window.takeIntegrationAction()) throw std::runtime_error("Busy setup accepted a second authorization");
    SendMessageW(hwnd,WM_COMMAND,AdministratorButton,0);
    if(window.takeAdministratorRequest()) throw std::runtime_error("Busy setup accepted a concurrent administrator authorization");
    setupState.notifications.state=IntegrationState::NeedsRestart;
    window.setIntegrationState(setupState); SendMessageW(hwnd,UpdateMessage,0,0);
    SendMessageW(hwnd,WM_COMMAND,NotificationsButton,0);
    if(window.takeIntegrationAction()!=DesktopIntegrationAction::Restart) throw std::runtime_error("Notification setup has no in-app restart action");
    setupState.notifications.state=IntegrationState::Enabled;
    window.setIntegrationState(setupState); SendMessageW(hwnd,UpdateMessage,0,0);
    SendMessageW(hwnd,WM_COMMAND,NotificationsButton,0);
    if(window.takeIntegrationAction()!=DesktopIntegrationAction::NotificationsDisable) throw std::runtime_error("Notifications cannot be disabled from the app");
    setupState.notifications.state=IntegrationState::Disabled;
    window.setIntegrationState(setupState); SendMessageW(hwnd,UpdateMessage,0,0);
    SendMessageW(hwnd,WM_COMMAND,NotificationsButton,0);
    if(window.takeIntegrationAction()!=DesktopIntegrationAction::NotificationsEnable) throw std::runtime_error("Notifications cannot be authorized from the app");
    window.setIntegrationState(setupState); SendMessageW(hwnd,UpdateMessage,0,0);
    SendMessageW(hwnd,WM_COMMAND,SettingsButton,0);
    if(window.takeSettings()) throw std::runtime_error("Navigation changed settings");
    const auto combo=GetDlgItem(hwnd,LanguageCombo);
    if(SendMessageW(combo,CB_GETCOUNT,0,0)!=9 || SendMessageW(combo,CB_GETCURSEL,0,0)!=0)
        throw std::runtime_error("Desktop language selector must default to automatic with eight languages");
    auto selectLanguage=[&](int choice) {
        SendMessageW(combo,CB_SETCURSEL,WPARAM(choice),0);
        SendMessageW(hwnd,WM_COMMAND,MAKEWPARAM(LanguageCombo,CBN_SELCHANGE),reinterpret_cast<LPARAM>(combo));
    };
    auto acknowledgeLanguage=[&](const Settings& settings) {
        desktop::i18n::setLanguageChoice(settings.languageChoice);
        window.setSettings(settings); SendMessageW(hwnd,UpdateMessage,0,0);
    };
    auto requireCaption=[&](int id,const wchar_t* expected) {
        wchar_t text[256]{}; GetWindowTextW(GetDlgItem(hwnd,id),text,int(std::size(text)));
        if(std::wstring_view(text)!=expected) throw std::runtime_error("Desktop navigation did not change language");
    };
    selectLanguage(1);
    auto english=window.takeSettings();
    if(!english || english->languageChoice!=1) throw std::runtime_error("English selection did not produce a preference edit");
    selectLanguage(2);
    acknowledgeLanguage(*english);
    if(SendMessageW(combo,CB_GETCURSEL,0,0)!=2) throw std::runtime_error("An older settings acknowledgement overwrote a newer language selection");
    requireCaption(HomeButton,L"Home"); requireCaption(SettingsButton,L"Settings"); requireCaption(ExitButton,L"Exit");
    auto chinese=window.takeSettings();
    if(!chinese || chinese->languageChoice!=2) throw std::runtime_error("Simplified Chinese selection was lost");
    acknowledgeLanguage(*chinese);
    requireCaption(HomeButton,L"主页"); requireCaption(SettingsButton,L"设置"); requireCaption(ExitButton,L"退出软件");
    save(L"desktop-settings-zh.bmp");
    selectLanguage(1); english=window.takeSettings();
    if(!english || english->languageChoice!=1) throw std::runtime_error("Second English selection failed");
    acknowledgeLanguage(*english); save(L"desktop-settings-en.bmp");
    selectLanguage(0);
    auto automatic=window.takeSettings();
    if(!automatic || automatic->languageChoice!=0) throw std::runtime_error("Automatic language selection failed");
    acknowledgeLanguage(*automatic);
    if(desktop::i18n::language()!=desktop::i18n::detectLanguage() || SendMessageW(combo,CB_GETCURSEL,0,0)!=0)
        throw std::runtime_error("Automatic language selection did not restore the system language");
    save(L"desktop-settings.bmp");
    if(window.takeAdministratorRequest()) throw std::runtime_error("Navigation requested administrator access");
    SendMessageW(hwnd,WM_COMMAND,AdministratorButton,0);
    auto administrator=window.takeAdministratorRequest();
    if(!administrator || !*administrator || window.takeAdministratorRequest()) throw std::runtime_error("Administrator enable request failed");
    window.setAdministratorState(AdministratorInputState::Enabled); SendMessageW(hwnd,UpdateMessage,0,0);
    SendMessageW(hwnd,WM_COMMAND,AdministratorButton,0);
    administrator=window.takeAdministratorRequest();
    if(!administrator || *administrator) throw std::runtime_error("Administrator disable request failed");
    window.setAdministratorState(AdministratorInputState::Disabled);
    SendMessageW(hwnd,WM_COMMAND,TouchButton,0);
    SendMessageW(hwnd,WM_COMMAND,FirstAdjust+1,0);
    auto changed=window.takeSettings();
    if(!changed || changed->touchMode || changed->deadzonePx!=8 || window.takeSettings()) throw std::runtime_error("Desktop window preference updates failed");
    SendMessageW(hwnd,WM_COMMAND,LastAdjust,0);
    changed=window.takeSettings();
    if(!changed || changed->scale!=1.25f) throw std::runtime_error("Desktop window scale control failed");
    // The control already holds this edit. A redundant posted refresh could
    // interleave the two synthetic selection messages below, unlike a real
    // user selection whose notification runs synchronously on the UI thread.
    selectLanguage(1);
    auto runtimeSettings=*changed;
    runtimeSettings.touchMode=true; runtimeSettings.scale=1.5f; runtimeSettings.monitor=2;
    window.setSettings(runtimeSettings);
    changed=window.takeSettings();
    if(!changed || changed->languageChoice!=1 || !changed->touchMode || changed->scale!=1.5f || changed->monitor!=2)
        throw std::runtime_error("Pending language edit overwrote newer runtime input/capture preferences");
    acknowledgeLanguage(*changed);
    SendMessageW(hwnd,WM_COMMAND,StabilizeButton,0);
    runtimeSettings=*changed; runtimeSettings.languageChoice=2; runtimeSettings.fps=90;
    window.setSettings(runtimeSettings);
    changed=window.takeSettings();
    if(!changed || changed->stabilization || changed->languageChoice!=2 || changed->fps!=90)
        throw std::runtime_error("Pending input edit overwrote newer runtime language/refresh preferences");
    acknowledgeLanguage(*changed);
    SendMessageW(hwnd,WM_CLOSE,0,0);
    if(IsWindowVisible(hwnd) || !running.load() || !window.impl_->tray.present())
        throw std::runtime_error("Closing desktop window did not keep VR running in the tray");
    SendMessageW(hwnd,WM_CLOSE,0,0); // Repeated close must reuse the same item.
    // The single-instance signal must wake a blocked message loop, including
    // while the window is hidden and no timer is driving the UI thread.
    HANDLE showEvent=OpenEventW(EVENT_MODIFY_STATE,FALSE,fixtureEvent.c_str());
    if(!showEvent) throw std::runtime_error("Desktop show event unavailable");
    const bool signaled=SetEvent(showEvent)!=FALSE; CloseHandle(showEvent);
    if(!signaled) throw std::runtime_error("Cannot signal desktop show event");
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(!IsWindowVisible(hwnd) && std::chrono::steady_clock::now()<deadline) Sleep(10);
    SendMessageW(hwnd,WM_NULL,0,0);
    if(!IsWindowVisible(hwnd) || window.impl_->tray.present()) throw std::runtime_error("Named event did not restore/remove the tray icon");
    auto selectTray=[&](UINT event) {
        const bool modern=window.impl_->tray.version4();
        SendMessageW(hwnd,TrayMessage,modern?0:TrayIcon::Id,modern?MAKELPARAM(event,TrayIcon::Id):LPARAM(event));
    };
    SendMessageW(hwnd,WM_CLOSE,0,0); selectTray(NIN_SELECT);
    if(!IsWindowVisible(hwnd) || window.impl_->tray.present()) throw std::runtime_error("Tray mouse activation did not restore the window");
    SendMessageW(hwnd,WM_CLOSE,0,0); selectTray(NIN_KEYSELECT);
    if(!IsWindowVisible(hwnd) || window.impl_->tray.present()) throw std::runtime_error("Tray keyboard activation did not restore the window");
    SendMessageW(hwnd,WM_CLOSE,0,0);
    // Simulate only this item's loss after Explorer restarts; other tray icons
    // and the real Explorer process are never stopped by this fixture.
    NOTIFYICONDATAW lost{}; lost.cbSize=sizeof(lost); lost.hWnd=hwnd; lost.uID=TrayIcon::Id;
    if(!Shell_NotifyIconW(NIM_DELETE,&lost)) throw std::runtime_error("Cannot remove the fixture tray item to simulate shell recreation");
    // Explorer may still be processing the deletion when the other thread
    // receives TaskbarCreated. Wait for this fixture's item to disappear first.
    NOTIFYICONIDENTIFIER lostIdentifier{}; lostIdentifier.cbSize=sizeof(lostIdentifier);
    lostIdentifier.hWnd=hwnd; lostIdentifier.uID=TrayIcon::Id;
    RECT lostBounds{};
    const auto shellDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(SUCCEEDED(Shell_NotifyIconGetRect(&lostIdentifier,&lostBounds)) && std::chrono::steady_clock::now()<shellDeadline) Sleep(10);
    if(SUCCEEDED(Shell_NotifyIconGetRect(&lostIdentifier,&lostBounds)))
        throw std::runtime_error("Fixture tray item remained present after simulated shell loss");
    SendMessageW(hwnd,window.impl_->taskbarCreated,0,0);
    // A live shell can reject the replacement item. The production guarantee
    // is reachability: either the tray entry returns or the window is shown.
    if((window.impl_->tray.present() && IsWindowVisible(hwnd)) ||
       (!window.impl_->tray.present() && !IsWindowVisible(hwnd)))
        throw std::runtime_error("Launcher became unreachable after shell recreation");
    SendMessageW(hwnd,WM_COMMAND,TrayShow,0);
    if(!IsWindowVisible(hwnd) || window.impl_->tray.present()) throw std::runtime_error("Tray Show command did not restore the launcher");
    SendMessageW(hwnd,WM_CLOSE,0,0);
    SendMessageW(hwnd,ShowMessage,FALSE,0);
    if(!IsWindowVisible(hwnd)) throw std::runtime_error("Desktop window did not reopen");
    SendMessageW(hwnd,WM_CLOSE,0,0);
    SendMessageW(hwnd,WM_COMMAND,TrayExit,0);
    if(running.load() || window.impl_->tray.present()) throw std::runtime_error("Tray Exit did not stop runtime/remove the icon");
    std::function<void()> retainedStop;
    {
        std::atomic<bool> idleRunning{true}; HWND idleWindow=nullptr;
        {
            DesktopWindow idle(Settings{},idleRunning,false,fixtureEvent);
            retainedStop=idle.shutdownNotifier();
            idleWindow=idle.impl_->window.load();
            SendMessageW(idleWindow,WM_CLOSE,0,0);
            // A sent message is a synchronization barrier before destruction.
            SendMessageW(idleWindow,WM_NULL,0,0);
        }
        if(IsWindow(idleWindow) || !idleRunning.load()) throw std::runtime_error("Idle desktop destruction did not wake cleanly");
    }
    retainedStop(); // A watcher can safely outlive its window owner.
    for(auto status:{DesktopStatus::Ready,DesktopStatus::WaitingHeadset,DesktopStatus::Error}) {
        std::atomic<bool> active{true}; DesktopWindow hidden(Settings{},active,false,fixtureEvent);
        hidden.setStatus(status); const auto target=hidden.impl_->window.load();
        SendMessageW(target,WM_CLOSE,0,0);
        if(!hidden.impl_->tray.present()) throw std::runtime_error("Shutdown fixture did not enter tray");
        active=false; hidden.shutdownNotifier()();
        const auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(400);
        while(hidden.valid() && std::chrono::steady_clock::now()<until) Sleep(1);
        if(hidden.valid()) throw std::runtime_error("Runtime shutdown did not wake/remove the hidden tray window");
    }
    {
        std::atomic<bool> active{true}; DesktopWindow modal(Settings{},active,false,fixtureEvent);
        const auto target=modal.impl_->window.load();
        SendMessageW(target,StopMessage,modal.impl_->stopSignal->token+1,0);
        if(!modal.valid()) throw std::runtime_error("A stale shutdown token closed a different window");
        SendMessageW(target,WM_CLOSE,0,0);
        const bool modern=modal.impl_->tray.version4();
        PostMessageW(target,TrayMessage,modern?0:TrayIcon::Id,
            modern?MAKELPARAM(WM_CONTEXTMENU,TrayIcon::Id):LPARAM(WM_RBUTTONUP));
        const auto threadId=GetWindowThreadProcessId(target,nullptr);
        bool menuEntered=false;
        const auto menuDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
        do {
            GUITHREADINFO info{}; info.cbSize=sizeof(info);
            menuEntered=GetGUIThreadInfo(threadId,&info) && (info.flags&GUI_POPUPMENUMODE);
            if(menuEntered) break;
            Sleep(1);
        } while(std::chrono::steady_clock::now()<menuDeadline);
        if(!menuEntered) throw std::runtime_error("Tray shutdown fixture did not open its popup menu");
        active=false; modal.shutdownNotifier()();
        const auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(400);
        while(modal.valid() && std::chrono::steady_clock::now()<until) Sleep(1);
        if(modal.valid()) throw std::runtime_error("Runtime shutdown stalled in the open tray menu");
    }
    std::cout<<"DESKTOP WINDOW PASS: embedded icons, Home/Settings/Startup & access, setup actions/busy/restart, languages/preferences, close-to-tray, click/keyboard/menu/named-event restore, shell recovery, tray Exit, idle destruction and runtime shutdown in ready/headset-wait/error states and open tray menu.\n";
    return 0;
}
