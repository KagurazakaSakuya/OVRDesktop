#pragma once
#include "Common.h"
#include "Localization.h"
#include "PointerInteraction.h"
#include "PanelTexture.h"
#include "PanelPointer.h"
#include "PanelPlacement.h"
#include "OverlayState.h"
#include "PanelPixels.h"
#include "DeferredPanelCanvas.h"
#include <array>
#include <fstream>
#include <vector>

class ToolbarCanvas {
    desktop::i18n::Language language_;
    HDC dc_=nullptr;
    HBITMAP bitmap_=nullptr;
    HGDIOBJ oldBitmap_=nullptr,oldFont_=nullptr;
    HFONT font_=nullptr;
    void* bits_=nullptr;
    PanelPixels pixels_{desktop::ToolbarLayout::Width,desktop::ToolbarLayout::Height};
    bool painted_=false,lastTouch_=false,lastStabilize_=false,lastPinned_=false,lastCollapsed_=false,lastHud_=false,lastSettings_=false,lastPointerEnabled_=true;
    int lastRadius_=0,lastHover_=-1;
    PanelPointer lastPointer_;
public:
    static constexpr int Width=desktop::ToolbarLayout::Width,Height=desktop::ToolbarLayout::Height;
    explicit ToolbarCanvas(desktop::i18n::Language language=desktop::i18n::language()):language_(language) {
        dc_=CreateCompatibleDC(nullptr);
        BITMAPINFO info{}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=Width; info.bmiHeader.biHeight=-Height;
        info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32; info.bmiHeader.biCompression=BI_RGB;
        bitmap_=CreateDIBSection(dc_,&info,DIB_RGB_COLORS,&bits_,nullptr,0);
        font_=CreateFontW(-25,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,desktop::i18n::font(language_));
        if(!dc_ || !bitmap_ || !font_) {
            if(font_) DeleteObject(font_); if(bitmap_) DeleteObject(bitmap_); if(dc_) DeleteDC(dc_);
            throw std::runtime_error("Cannot allocate toolbar canvas");
        }
        oldBitmap_=SelectObject(dc_,bitmap_); oldFont_=SelectObject(dc_,font_);
        SetBkMode(dc_,TRANSPARENT);
    }
    ToolbarCanvas(const ToolbarCanvas&)=delete;
    ToolbarCanvas& operator=(const ToolbarCanvas&)=delete;
    ~ToolbarCanvas() {
        SelectObject(dc_,oldFont_); SelectObject(dc_,oldBitmap_);
        DeleteObject(font_); DeleteObject(bitmap_); DeleteDC(dc_);
    }
    void setLanguage(desktop::i18n::Language language) {
        if(language_==language) return;
        HFONT replacement=CreateFontW(-25,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,desktop::i18n::font(language));
        if(!replacement) throw std::runtime_error("Cannot change toolbar font");
        auto previous=SelectObject(dc_,replacement);
        if(!previous || previous==HGDI_ERROR) { DeleteObject(replacement); throw std::runtime_error("Cannot select toolbar font"); }
        DeleteObject(font_); font_=replacement; language_=language; painted_=false;
    }
    void draw(bool touch,bool stabilize,float radius,int hover,bool pinned=false,int=-1,const PanelPointer& pointer={},bool collapsed=false,bool hud=false,bool settingsOpen=false,bool pointerEnabled=true) {
        pixels_.begin(bits_);
        const int displayRadius=int(std::lround(radius));
        bool full=!painted_ || touch!=lastTouch_ || stabilize!=lastStabilize_ || displayRadius!=lastRadius_ ||
            pinned!=lastPinned_ || collapsed!=lastCollapsed_ || hud!=lastHud_ || settingsOpen!=lastSettings_ || pointerEnabled!=lastPointerEnabled_ || pointer.visible() || lastPointer_.visible();
        if(full) { fillPanelRect(dc_,{0,0,Width,Height},RGB(15,21,30)); pixels_.full(); }
        using Layout=desktop::ToolbarLayout;
        using namespace desktop::i18n;
        std::array<std::wstring,Layout::ButtonCount> labels{get(touch?Text::Touch:Text::Mouse,language_),get(pinned?Text::Pinned:Text::Pin,language_),get(Text::Keyboard,language_),
            get(Text::Settings,language_),get(pointerEnabled?Text::DisablePointer:Text::EnablePointer,language_),get(Text::Recenter,language_),get(hud?Text::HudOn:Text::Hud,language_)};
        for(int i=0;i<Layout::ButtonCount;++i) {
            if(!full && (lastHover_==hover || (i!=lastHover_ && i!=hover))) continue;
            RECT box{i*Layout::CellWidth+7,9,(i+1)*Layout::CellWidth-7,78};
            bool selected=(i==0 && touch)||(i==1 && pinned)||(i==Layout::SettingsIndex && settingsOpen)||(i==Layout::PointerIndex && !pointerEnabled)||(i==Layout::HudIndex && hud);
            fillPanelRect(dc_,box,i==hover?RGB(40,124,143):(selected?RGB(28,69,80):RGB(36,44,57)));
            SetTextColor(dc_,RGB(235,242,248));
            desktop::i18n::drawLabel(dc_,labels[size_t(i)].c_str(),box,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            if(!full) pixels_.changed(box);
        }
        if(full || (lastHover_!=hover && (lastHover_==Layout::ToggleIndex || hover==Layout::ToggleIndex))) {
            RECT toggle{Width-Layout::ToggleWidth+7,9,Width-7,78};
            fillPanelRect(dc_,toggle,hover==Layout::ToggleIndex?RGB(40,124,143):RGB(36,44,57));
            SetTextColor(dc_,RGB(235,242,248));
            DrawTextW(dc_,collapsed?L"‹":L"›",-1,&toggle,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            if(!full) pixels_.changed(toggle);
        }
        drawPanelPointer(dc_,pointer);
        GdiFlush();
        painted_=true; lastTouch_=touch; lastStabilize_=stabilize; lastRadius_=displayRadius; lastHover_=hover;
        lastPinned_=pinned; lastCollapsed_=collapsed; lastHud_=hud; lastPointer_=pointer; lastSettings_=settingsOpen; lastPointerEnabled_=pointerEnabled;
    }
    const std::vector<unsigned char>& rgba() const { return pixels_.rgba(bits_); }
    const std::vector<RECT>& dirtyRegions() const { return pixels_.regions(); }
    void invalidate() { painted_=false; }
    void saveBmp(const std::filesystem::path& path) const {
        BITMAPFILEHEADER file{}; file.bfType=0x4d42; file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER);
        file.bfSize=file.bfOffBits+Width*Height*4;
        BITMAPINFOHEADER info{}; info.biSize=sizeof(info); info.biWidth=Width; info.biHeight=-Height;
        info.biPlanes=1; info.biBitCount=32; info.biCompression=BI_RGB;
        std::ofstream out(path,std::ios::binary);
        out.write(reinterpret_cast<const char*>(&file),sizeof(file)); out.write(reinterpret_cast<const char*>(&info),sizeof(info));
        out.write(static_cast<const char*>(bits_),Width*Height*4);
        if(!out) throw std::runtime_error("Cannot write toolbar preview");
    }
};

inline std::vector<unsigned char> collapsedToolbarPixels(const std::vector<unsigned char>& source) {
    constexpr int width=desktop::ToolbarLayout::ToggleWidth;
    std::vector<unsigned char> result(size_t(width)*ToolbarCanvas::Height*4);
    for(int y=0;y<ToolbarCanvas::Height;++y)
        std::memcpy(result.data()+size_t(y)*width*4,source.data()+(size_t(y)*ToolbarCanvas::Width+ToolbarCanvas::Width-width)*4,width*4);
    return result;
}

class Toolbar {
    vr::VROverlayHandle_t handle_=vr::k_ulOverlayHandleInvalid;
    DeferredPanelCanvas<ToolbarCanvas> canvas_;
    PanelTexture texture_;
    PanelTexture collapsedTexture_;
    OverlayPlacementCache placement_;
    bool drawn_=false,lastTouch_=false,lastStabilize_=false,lastPinned_=false,visible_=false,lastCollapsed_=false,lastHud_=false,lastSettings_=false,lastPointerEnabled_=true;
    int lastHover_=-1;
    float lastRadius_=0;
public:
    vr::VROverlayHandle_t handle() const { return handle_; }
    explicit Toolbar(ID3D11Device* device):texture_(device,ToolbarCanvas::Width,ToolbarCanvas::Height),collapsedTexture_(device,desktop::ToolbarLayout::ToggleWidth,ToolbarCanvas::Height) {
        checkOverlay(vr::VROverlay()->CreateOverlay("local.ovrdesktop.toolbar","OVR Desktop controls",&handle_),"Create toolbar");
        vr::VROverlay()->SetOverlayInputMethod(handle_,vr::VROverlayInputMethod_None);
    }
    ~Toolbar() { if(handle_) { vr::VROverlay()->ClearOverlayTexture(handle_); vr::VROverlay()->DestroyOverlay(handle_); } }
    void setLanguage(desktop::i18n::Language language) { canvas_.setLanguage(language); drawn_=false; }
    static float height(float width) { return desktop::ToolbarLayout::height(width); }
    static desktop::Transform pose(const desktop::Transform& screen,float width,float screenHeight,bool collapsed=false) {
        return desktop::ToolbarLayout::pose(screen,width,screenHeight,collapsed);
    }
    void hide() { if(visible_) { vr::VROverlay()->HideOverlay(handle_); visible_=false; } }
    void update(const desktop::Transform& transform,float width,bool touch,bool stabilize,float radius,int hover,bool pinned,bool collapsed,bool hud,
        const std::optional<desktop::Transform>& head={},const std::optional<desktop::Transform>& directHudRelative={},bool settingsOpen=false,bool pointerEnabled=true) {
        if(!drawn_ || touch!=lastTouch_ || stabilize!=lastStabilize_ || radius!=lastRadius_ || hover!=lastHover_ || pinned!=lastPinned_ || collapsed!=lastCollapsed_ || hud!=lastHud_ || settingsOpen!=lastSettings_ || pointerEnabled!=lastPointerEnabled_) {
            auto& canvas=canvas_.get();
            canvas.draw(touch,stabilize,radius,hover,pinned,-1,{},collapsed,hud,settingsOpen,pointerEnabled);
            if(!canvas.dirtyRegions().empty()) {
                const auto& pixels=canvas.rgba();
                if(collapsed) { collapsedTexture_.upload(collapsedToolbarPixels(pixels)); collapsedTexture_.submit(handle_); }
                else { texture_.upload(pixels,canvas.dirtyRegions()); texture_.submit(handle_); }
            }
            drawn_=true; lastTouch_=touch; lastStabilize_=stabilize; lastRadius_=radius; lastHover_=hover; lastPinned_=pinned; lastCollapsed_=collapsed; lastHud_=hud; lastSettings_=settingsOpen; lastPointerEnabled_=pointerEnabled;
        }
        placement_.position(handle_,transform,head,"Position toolbar",directHudRelative);
        placement_.width(handle_,desktop::ToolbarLayout::width(width,collapsed),"Size toolbar");
        if(!visible_) { checkOverlay(vr::VROverlay()->ShowOverlay(handle_),"Show toolbar"); visible_=true; }
    }
};
