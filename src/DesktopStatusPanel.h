#pragma once
#include "DesktopStatus.h"
#include "PanelTexture.h"
#include "PanelPixels.h"
#include "OverlayState.h"
#include <fstream>
#include <memory>

class DesktopStatusCanvas {
    HDC dc_=nullptr;
    HBITMAP bitmap_=nullptr;
    HGDIOBJ oldBitmap_=nullptr,oldFont_=nullptr;
    HFONT font_=nullptr;
    void* bits_=nullptr;
    std::vector<unsigned char> rgba_;
    std::vector<RECT> dirtyRegions_;
    desktop::DesktopStatusSnapshot last_;
    bool painted_=false;
    RECT battery(int percent) {
        const int y=22,w=54,h=28,tip=5,gap=10;
        const auto label=std::to_wstring(percent)+L"%";
        SIZE labelSize{};
        if(!GetTextExtentPoint32W(dc_,label.c_str(),int(label.size()),&labelSize))
            throw std::runtime_error("Cannot measure desktop battery label");
        const int x=Width-24-labelSize.cx-gap-tip-w;
        fillPanelRect(dc_,{x,y,x+w,y+h},RGB(255,255,255));
        fillPanelRect(dc_,{x+w,y+8,x+w+tip,y+h-8},RGB(255,255,255));
        fillPanelRect(dc_,{x+3,y+3,x+w-3,y+h-3},RGB(0,0,0));
        const int fill=int(std::lround(float(w-10)*std::clamp(percent,0,100)/100.f));
        if(fill>0) fillPanelRect(dc_,{x+5,y+5,x+5+fill,y+h-5},RGB(255,255,255));
        RECT text{x+w+tip+gap,0,Width-24,Height};
        DrawTextW(dc_,label.c_str(),-1,&text,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
        return {x,y,x+w+tip,y+h};
    }
public:
    static constexpr int Width=desktop::DesktopStatusLayout::Width,Height=desktop::DesktopStatusLayout::Height;
    DesktopStatusCanvas():rgba_(size_t(Width)*Height*4) {
        dirtyRegions_.reserve(1);
        dc_=CreateCompatibleDC(nullptr);
        BITMAPINFO info{}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=Width; info.bmiHeader.biHeight=-Height;
        info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32; info.bmiHeader.biCompression=BI_RGB;
        bitmap_=CreateDIBSection(dc_,&info,DIB_RGB_COLORS,&bits_,nullptr,0);
        font_=CreateFontW(-38,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        if(!dc_ || !bitmap_ || !font_) {
            if(font_) DeleteObject(font_);
            if(bitmap_) DeleteObject(bitmap_);
            if(dc_) DeleteDC(dc_);
            throw std::runtime_error("Cannot allocate desktop status canvas");
        }
        oldBitmap_=SelectObject(dc_,bitmap_); oldFont_=SelectObject(dc_,font_);
        SetBkMode(dc_,TRANSPARENT);
    }
    DesktopStatusCanvas(const DesktopStatusCanvas&)=delete;
    DesktopStatusCanvas& operator=(const DesktopStatusCanvas&)=delete;
    ~DesktopStatusCanvas() {
        SelectObject(dc_,oldFont_); SelectObject(dc_,oldBitmap_);
        DeleteObject(font_); DeleteObject(bitmap_); DeleteDC(dc_);
    }
    bool draw(const desktop::DesktopStatusSnapshot& status) {
        dirtyRegions_.clear();
        if(painted_ && status==last_) return false;
        // GDI does not produce useful alpha. Render a white coverage mask,
        // then assign straight-alpha colors so transparent edges stay clean.
        std::memset(bits_,0,rgba_.size());
        SetTextColor(dc_,RGB(255,255,255));
        RECT clock{Width/2-180,0,Width/2+180,Height};
        DrawTextW(dc_,status.time.c_str(),-1,&clock,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
        const auto icon=status.batteryPercent?std::optional<RECT>{battery(*status.batteryPercent)}:std::nullopt;
        GdiFlush();
        const auto* mask=static_cast<const unsigned char*>(bits_);
        const auto iconColor=status.batteryPercent && *status.batteryPercent<=15?RGB(255,173,103):RGB(91,214,230);
        for(int y=0;y<Height;++y) for(int x=0;x<Width;++x) {
            const size_t index=(size_t(y)*Width+x)*4;
            const auto alpha=std::max({mask[index],mask[index+1],mask[index+2]});
            const auto color=icon && x>=icon->left && x<icon->right && y>=icon->top && y<icon->bottom?
                iconColor:RGB(235,242,248);
            rgba_[index]=alpha?GetRValue(color):0;
            rgba_[index+1]=alpha?GetGValue(color):0;
            rgba_[index+2]=alpha?GetBValue(color):0;
            rgba_[index+3]=alpha;
        }
        dirtyRegions_.push_back({0,0,Width,Height}); last_=status; painted_=true;
        return true;
    }
    const std::vector<unsigned char>& rgba() const { return rgba_; }
    const std::vector<RECT>& dirtyRegions() const { return dirtyRegions_; }
    void invalidate() { painted_=false; }
    void saveBmp(const std::filesystem::path& path) const {
        BITMAPFILEHEADER file{}; file.bfType=0x4d42; file.bfOffBits=sizeof(file)+sizeof(BITMAPV4HEADER);
        file.bfSize=file.bfOffBits+Width*Height*4;
        BITMAPV4HEADER info{}; info.bV4Size=sizeof(info); info.bV4Width=Width; info.bV4Height=-Height;
        info.bV4Planes=1; info.bV4BitCount=32; info.bV4V4Compression=BI_BITFIELDS;
        info.bV4RedMask=0x00ff0000; info.bV4GreenMask=0x0000ff00;
        info.bV4BlueMask=0x000000ff; info.bV4AlphaMask=0xff000000; info.bV4CSType=LCS_sRGB;
        auto bgra=rgba_;
        for(size_t index=0;index<bgra.size();index+=4) std::swap(bgra[index],bgra[index+2]);
        std::ofstream out(path,std::ios::binary);
        out.write(reinterpret_cast<const char*>(&file),sizeof(file));
        out.write(reinterpret_cast<const char*>(&info),sizeof(info));
        out.write(reinterpret_cast<const char*>(bgra.data()),std::streamsize(bgra.size()));
        if(!out) throw std::runtime_error("Cannot write desktop status preview");
    }
};

class DesktopStatusPanel {
    vr::VROverlayHandle_t handle_=vr::k_ulOverlayHandleInvalid;
    std::unique_ptr<DesktopStatusCanvas> canvas_;
    PanelTexture texture_;
    OverlayPlacementCache placement_;
    desktop::DesktopStatusSnapshot last_;
    bool drawn_=false,visible_=false;
public:
    explicit DesktopStatusPanel(ID3D11Device* device):texture_(device,DesktopStatusCanvas::Width,DesktopStatusCanvas::Height) {
        checkOverlay(vr::VROverlay()->CreateOverlay("local.ovrdesktop.status","OVR Desktop status",&handle_),"Create desktop status");
        vr::VROverlay()->SetOverlayInputMethod(handle_,vr::VROverlayInputMethod_None);
    }
    DesktopStatusPanel(const DesktopStatusPanel&)=delete;
    DesktopStatusPanel& operator=(const DesktopStatusPanel&)=delete;
    ~DesktopStatusPanel() {
        if(handle_) { vr::VROverlay()->ClearOverlayTexture(handle_); vr::VROverlay()->DestroyOverlay(handle_); }
    }
    vr::VROverlayHandle_t handle() const { return handle_; }
    void hide() {
        if(visible_) { vr::VROverlay()->HideOverlay(handle_); visible_=false; }
    }
    void update(const desktop::Transform& screen,float screenWidth,float screenHeight,const desktop::DesktopStatusSnapshot& status,
        const std::optional<desktop::Transform>& head={},const std::optional<desktop::Transform>& directHudRelative={}) {
        if(!drawn_ || status!=last_) {
            if(!canvas_) canvas_=std::make_unique<DesktopStatusCanvas>();
            if(canvas_->draw(status)) {
                texture_.upload(canvas_->rgba(),canvas_->dirtyRegions()); texture_.submit(handle_);
            }
            last_=status; drawn_=true;
        }
        placement_.position(handle_,desktop::DesktopStatusLayout::pose(screen,screenWidth,screenHeight),head,
            "Position desktop status",directHudRelative);
        placement_.width(handle_,screenWidth,"Size desktop status");
        if(!visible_) { checkOverlay(vr::VROverlay()->ShowOverlay(handle_),"Show desktop status"); visible_=true; }
    }
};
