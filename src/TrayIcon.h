#pragma once
#include <windows.h>
#include <shellapi.h>
#include <functional>
#include <utility>

// All shell operations stay on the window thread. There is no tray timer.
class TrayIcon {
public:
    using Notify=std::function<BOOL(DWORD,PNOTIFYICONDATAW)>;
    static constexpr UINT Id=1;
private:
    Notify notify_;
    NOTIFYICONDATAW data_{};
    bool present_=false,version4_=false;
public:
    explicit TrayIcon(Notify notify=Shell_NotifyIconW):notify_(std::move(notify)) {}
    ~TrayIcon() { remove(); }
    TrayIcon(const TrayIcon&)=delete;
    TrayIcon& operator=(const TrayIcon&)=delete;
    bool present() const { return present_; }
    bool version4() const { return version4_; }
    bool add(HWND window,HICON icon,UINT callback) {
        if(present_) return true;
        data_={}; data_.cbSize=sizeof(data_); data_.hWnd=window; data_.uID=Id;
        data_.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP|NIF_SHOWTIP;
        data_.uCallbackMessage=callback; data_.hIcon=icon;
        wcscpy_s(data_.szTip,L"OVR Desktop");
        if(!notify_(NIM_ADD,&data_)) return false;
        present_=true; data_.uVersion=NOTIFYICON_VERSION_4;
        version4_=notify_(NIM_SETVERSION,&data_)!=FALSE;
        return true;
    }
    void remove() {
        if(!present_) return;
        data_.uFlags=0; notify_(NIM_DELETE,&data_);
        present_=false; version4_=false;
    }
    void shellRestarted() { present_=false; version4_=false; }
    void updateIcon(HICON icon) {
        data_.hIcon=icon;
        if(present_) { data_.uFlags=NIF_ICON; notify_(NIM_MODIFY,&data_); }
    }
    void focus() { if(present_) { data_.uFlags=0; notify_(NIM_SETFOCUS,&data_); } }
};
