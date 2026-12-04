#pragma once
#include "../src/TrayIcon.h"

void testTrayIconLifecycle() {
    std::vector<DWORD> operations;
    bool acceptAdd=true,acceptVersion=true;
    auto shell=[&](DWORD operation,PNOTIFYICONDATAW data)->BOOL {
        operations.push_back(operation);
        require(data->cbSize==sizeof(NOTIFYICONDATAW) && data->uID==TrayIcon::Id,"tray operation identifies its own icon");
        if(operation==NIM_ADD) {
            require(data->hWnd && data->hIcon && data->uCallbackMessage,"tray icon is reachable through its window callback");
            require((data->uFlags&(NIF_MESSAGE|NIF_ICON|NIF_TIP|NIF_SHOWTIP))==(NIF_MESSAGE|NIF_ICON|NIF_TIP|NIF_SHOWTIP),"tray icon includes brand icon and standard tooltip");
            require(std::wstring_view(data->szTip)==L"OVR Desktop","tray tooltip uses software name");
            return acceptAdd;
        }
        if(operation==NIM_SETVERSION) {
            require(data->uVersion==NOTIFYICON_VERSION_4,"tray requests keyboard-accessible callbacks after every add");
            return acceptVersion;
        }
        return TRUE;
    };
    const auto window=reinterpret_cast<HWND>(std::uintptr_t(1));
    const auto icon=reinterpret_cast<HICON>(std::uintptr_t(2));
    {
        TrayIcon tray(shell);
        acceptAdd=false;
        require(!tray.add(window,icon,WM_APP+74) && !tray.present(),"failed tray addition cannot hide the launcher");
        tray.remove(); require(operations==std::vector<DWORD>{NIM_ADD},"failed addition leaves no icon to delete");
        acceptAdd=true;
        require(tray.add(window,icon,WM_APP+74) && tray.present() && tray.version4(),"successful tray creation enables modern callbacks");
        const auto added=operations.size(); tray.add(window,icon,WM_APP+74);
        require(operations.size()==added,"repeated window close cannot duplicate tray icons");
        tray.updateIcon(icon); require(operations.back()==NIM_MODIFY,"DPI/icon refresh modifies existing tray resource");
        tray.focus(); require(operations.back()==NIM_SETFOCUS,"cancelled tray menu returns focus to notification area");
        tray.remove(); require(operations.back()==NIM_DELETE && !tray.present(),"restore removes the hidden-window tray icon");
        const auto removed=operations.size(); tray.remove();
        require(operations.size()==removed,"tray deletion is idempotent");
        acceptVersion=false;
        require(tray.add(window,icon,WM_APP+74) && tray.present() && !tray.version4(),"unsupported callback version keeps a usable legacy icon");
        const auto beforeRestart=operations.size(); tray.shellRestarted();
        require(!tray.present() && !tray.version4() && operations.size()==beforeRestart,"Explorer restart invalidates shell state without deleting a nonexistent icon");
        acceptVersion=true;
        require(tray.add(window,icon,WM_APP+74) && tray.version4(),"Explorer recovery registers the icon and callback version again");
    }
    require(operations.back()==NIM_DELETE,"final cleanup removes the tray icon");
}
