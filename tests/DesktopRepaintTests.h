#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#pragma comment(lib,"dwmapi.lib")

// Run only against the launcher's isolated test fixture. Read the visible child
// surface: WM_PRINTCLIENT would redraw the button and conceal a restore defect.
inline void verifyDesktopRepaint(HWND hwnd,UINT showMessage,int exitId,int homeId,int settingsId,
    int integrationId,UINT refreshMessage,const std::filesystem::path& outputDir) {
    const auto require=[](bool passed,const std::string& message) {
        if(!passed) throw std::runtime_error("Desktop repaint regression: "+message);
    };
    require(IsWindow(hwnd)!=FALSE,"fixture window is unavailable");
    const HWND exit=GetDlgItem(hwnd,exitId);
    require(IsWindow(exit)!=FALSE,"Exit button is unavailable");
    const auto placement=[&]() {
        WINDOWPLACEMENT value{}; value.length=sizeof(value);
        require(GetWindowPlacement(exit,&value)!=FALSE,"cannot read Exit button placement");
        return value.rcNormalPosition;
    };
    const auto equalRect=[](RECT a,RECT b) {
        return a.left==b.left && a.top==b.top && a.right==b.right && a.bottom==b.bottom;
    };
    const auto rectangle=[](RECT value) {
        return std::to_string(value.left)+","+std::to_string(value.top)+","+
            std::to_string(value.right)+","+std::to_string(value.bottom);
    };
    const auto barrier=[&]() { SendMessageW(hwnd,WM_NULL,0,0); };
    const auto settle=[&]() {
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
        do {
            barrier();
            if(!GetUpdateRect(hwnd,nullptr,FALSE) && !GetUpdateRect(exit,nullptr,FALSE)) {
                // The UI thread has consumed its paint requests; wait for that
                // presentation before reading its actual visible GDI surface.
                DwmFlush(); Sleep(16); barrier();
                if(!GetUpdateRect(hwnd,nullptr,FALSE) && !GetUpdateRect(exit,nullptr,FALSE)) return;
            }
            Sleep(10);
        } while(std::chrono::steady_clock::now()<deadline);
        require(false,"fixture paint requests did not settle");
    };
    const auto expose=[&]() {
        require(SetWindowPos(hwnd,HWND_TOP,0,0,0,0,
            SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW|SWP_NOACTIVATE)!=FALSE,"cannot expose fixture surface");
        settle();
    };
    struct Surface {
        HWND window=nullptr;
        HDC source=nullptr,memory=nullptr;
        HBITMAP bitmap=nullptr;
        HGDIOBJ previous=nullptr;
        unsigned char* pixels=nullptr;
        int width=0,height=0;
        ~Surface() {
            if(previous && memory) SelectObject(memory,previous);
            if(bitmap) DeleteObject(bitmap);
            if(memory) DeleteDC(memory);
            if(source) ReleaseDC(window,source);
        }
    };
    size_t visibleChecks=0;
    const auto verifyPixels=[&](const char* phase,const wchar_t* filename=nullptr) {
        require(IsWindowVisible(hwnd)!=FALSE && !IsIconic(hwnd),std::string(phase)+": fixture is not restored");
        require(IsWindowVisible(exit)!=FALSE,std::string(phase)+": Exit button is hidden");
        wchar_t caption[256]{};
        require(GetWindowTextW(exit,caption,int(std::size(caption)))>0,std::string(phase)+": Exit caption is empty");
        RECT client{}; require(GetClientRect(exit,&client)!=FALSE,"cannot read Exit client dimensions");
        Surface surface; surface.window=exit; surface.width=client.right; surface.height=client.bottom;
        require(surface.width>20 && surface.height>12,std::string(phase)+": Exit button has collapsed dimensions");
        surface.source=GetDC(exit); surface.memory=CreateCompatibleDC(surface.source);
        BITMAPINFO info{}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=surface.width; info.bmiHeader.biHeight=-surface.height;
        info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32;
        void* bits=nullptr;
        if(surface.source && surface.memory) surface.bitmap=CreateDIBSection(surface.memory,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        require(surface.source && surface.memory && surface.bitmap && bits,"cannot allocate Exit surface readback");
        surface.pixels=static_cast<unsigned char*>(bits);
        surface.previous=SelectObject(surface.memory,surface.bitmap);
        require(surface.previous && surface.previous!=HGDI_ERROR,"cannot select Exit readback bitmap");
        const auto probe=GetPixel(surface.source,surface.width/2,surface.height/5);
        require(BitBlt(surface.memory,0,0,surface.width,surface.height,surface.source,0,0,SRCCOPY)!=FALSE,
            "cannot read visible Exit surface");
        GdiFlush();
        size_t card=0,bright=0;
        for(int y=2;y<surface.height-2;++y) for(int x=2;x<surface.width-2;++x) {
            const auto offset=(size_t(y)*size_t(surface.width)+size_t(x))*4;
            const auto blue=surface.pixels[offset],green=surface.pixels[offset+1],red=surface.pixels[offset+2];
            if(red==28 && green==35 && blue==47) ++card;
            if(red>170 && green>175 && blue>180) ++bright;
        }
        const size_t interior=size_t(surface.width-4)*size_t(surface.height-4);
        if(filename) {
            std::filesystem::create_directories(outputDir);
            BITMAPFILEHEADER file{}; file.bfType=0x4d42;
            file.bfOffBits=DWORD(sizeof(file)+sizeof(BITMAPINFOHEADER));
            const DWORD bytes=DWORD(size_t(surface.width)*size_t(surface.height)*4);
            file.bfSize=file.bfOffBits+bytes;
            std::ofstream stream(outputDir/filename,std::ios::binary);
            stream.write(reinterpret_cast<const char*>(&file),sizeof(file));
            stream.write(reinterpret_cast<const char*>(&info.bmiHeader),sizeof(info.bmiHeader));
            stream.write(reinterpret_cast<const char*>(surface.pixels),bytes);
            require(bool(stream),"cannot save isolated Exit button preview");
        }
        require(probe==RGB(28,35,47),std::string(phase)+": Exit card probe has wrong color ("+
            std::to_string(GetRValue(probe))+","+std::to_string(GetGValue(probe))+","+
            std::to_string(GetBValue(probe))+")");
        require(card>interior*3/5,std::string(phase)+": Exit card is blank or overwritten");
        require(bright>=8,std::string(phase)+": Exit caption has no visible bright pixels");
        ++visibleChecks;
    };

    // Keep the fixture entirely within its monitor before reading visible pixels.
    // No desktop capture, mouse movement, or user input is performed by this test.
    MONITORINFO monitor{}; monitor.cbSize=sizeof(monitor);
    require(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor)!=FALSE,
        "cannot determine fixture monitor");
    RECT frame{}; require(GetWindowRect(hwnd,&frame)!=FALSE,"cannot read fixture frame");
    const int width=frame.right-frame.left,height=frame.bottom-frame.top;
    const int left=monitor.rcWork.left+((monitor.rcWork.right-monitor.rcWork.left)-width)/2;
    const int top=monitor.rcWork.top+((monitor.rcWork.bottom-monitor.rcWork.top)-height)/2;
    require(SetWindowPos(hwnd,HWND_TOP,left,top,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW)!=FALSE,
        "cannot position fixture for visible readback");
    SendMessageW(hwnd,showMessage,FALSE,0); expose();
    verifyPixels("initial",L"desktop-exit-before.bmp");
    const RECT expected=placement();
    require(expected.top>0 && expected.right>expected.left && expected.bottom>expected.top,
        "initial Exit placement is invalid");
    constexpr int cycles=30;
    const std::array<int,3> pages{homeId,settingsId,integrationId};
    for(int cycle=0;cycle<cycles;++cycle) {
        SendMessageW(hwnd,WM_COMMAND,WPARAM(pages[size_t(cycle%3)]),0);
        SendMessageW(hwnd,refreshMessage,0,0); settle();
        ShowWindow(hwnd,SW_MINIMIZE); barrier();
        require(IsIconic(hwnd)!=FALSE,"minimize did not minimize the fixture");
        auto minimized=placement();
        require(equalRect(minimized,expected),"minimizing changed Exit geometry from "+rectangle(expected)+
            " to "+rectangle(minimized));
        // Refresh and page changes can arrive while minimized. Their layout must
        // retain the normal client geometry, rather than use the iconic zero area.
        SendMessageW(hwnd,WM_COMMAND,WPARAM(pages[size_t((cycle+1)%3)]),0);
        SendMessageW(hwnd,refreshMessage,0,0); barrier();
        minimized=placement();
        require(equalRect(minimized,expected),"minimized navigation changed Exit geometry from "+
            rectangle(expected)+" to "+rectangle(minimized));
        switch(cycle%3) {
        case 0: SendMessageW(hwnd,WM_SYSCOMMAND,SC_RESTORE,0); break;
        case 1: SendMessageW(hwnd,showMessage,FALSE,0); break;
        default:
            SendMessageW(hwnd,WM_CLOSE,0,0); barrier();
            require(IsWindowVisible(hwnd)==FALSE,"fixture close did not hide to tray");
            SendMessageW(hwnd,showMessage,FALSE,0); break;
        }
        expose();
        const auto restored=placement();
        require(equalRect(restored,expected),"restore changed Exit geometry from "+rectangle(expected)+
            " to "+rectangle(restored));
        verifyPixels("restored",cycle==cycles-1?L"desktop-exit-after.bmp":nullptr);
    }
    std::cout << "DESKTOP REPAINT PIXELS PASS: " << visibleChecks
        << " real Exit surface checks, " << cycles << " minimize/restore cycles, 3 pages and 3 restore paths.\n";
}
