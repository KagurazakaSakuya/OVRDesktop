#pragma once
#include "Settings.h"
#include "Toolbar.h"

namespace desktop {
struct SettingsLayout {
    static constexpr int Width=960,Height=590,Rows=6,Close=11;
    static RECT box(int button) {
        if(button==Close) return {828,16,936,72};
        int row=button==0?0:(button+1)/2;
        int top=100+row*68;
        if(button==0) return {660,top,936,top+56};
        return button%2?RECT{660,top,736,top+56}:RECT{840,top,936,top+56};
    }
    static int hit(Vec2 uv) {
        if(!std::isfinite(uv.x) || !std::isfinite(uv.y) || uv.x<0 || uv.x>=1 || uv.y<0 || uv.y>=1) return -1;
        float x=uv.x*Width,y=uv.y*Height;
        for(int i=0;i<=Close;++i) { auto r=box(i); if(x>=r.left && x<r.right && y>=r.top && y<r.bottom) return i; }
        return -1;
    }
    static float width(float screenWidth) { return std::min(1.5f,screenWidth*.9f); }
    static float height(float screenWidth) { return width(screenWidth)*Height/Width; }
    static Transform pose(const Transform& screen) {
        Transform offset; offset.m[2][3]=.015f; return multiply(screen,offset);
    }
};
template<class T,size_t N> T stepped(T current,int direction,const std::array<T,N>& choices) {
    if(direction>0) { for(auto value:choices) if(value>current) return value; return choices.back(); }
    for(auto i=choices.rbegin();i!=choices.rend();++i) if(*i<current) return *i;
    return choices.front();
}
inline bool adjustSettings(Settings& settings,int button) {
    if(button<0 || button>=SettingsLayout::Close) return false;
    int direction=button%2?-1:1;
    switch(button) {
    case 0: settings.stabilization=!settings.stabilization; break;
    case 1: case 2: settings.deadzonePx=std::clamp(settings.deadzonePx+direction*2.f,0.f,40.f); break;
    case 3: case 4: settings.smoothingMs=std::clamp(settings.smoothingMs+direction*2.f,0.f,100.f); break;
    case 5: case 6: settings.resolutionHeight=stepped(settings.resolutionHeight,direction,std::array<int,5>{0,720,1080,1440,2160}); break;
    case 7: case 8: settings.fps=stepped(settings.fps,direction,std::array<int,12>{0,10,15,20,30,45,60,72,80,90,120,144}); break;
    case 9: case 10: settings.scale=stepped(settings.scale,direction,std::array<float,8>{.25f,.5f,.75f,1,1.25f,1.5f,1.75f,2}); break;
    }
    return true;
}
// A disabled desktop/keyboard never captures game input. Controls stay reachable
// so the user can re-enable pointing without hiding or restarting the overlay.
inline bool pointerSurfaceEnabled(int surface,bool enabled) { return enabled || surface==1 || surface==3; }
}

class SettingsCanvas {
    desktop::i18n::Language language_;
    HDC dc_=nullptr;
    HBITMAP bitmap_=nullptr;
    HFONT font_=nullptr;
    HGDIOBJ oldBitmap_=nullptr,oldFont_=nullptr;
    void* bits_=nullptr;
    PanelPixels pixels_{desktop::SettingsLayout::Width,desktop::SettingsLayout::Height};
    std::array<std::wstring,desktop::SettingsLayout::Rows+1> lastValues_{};
    Settings lastSettings_;
    desktop::Rect lastSource_{};
    bool painted_=false;
    int lastHover_=-1;
public:
    static constexpr int Width=desktop::SettingsLayout::Width,Height=desktop::SettingsLayout::Height;
    explicit SettingsCanvas(desktop::i18n::Language language=desktop::i18n::language()):language_(language) {
        dc_=CreateCompatibleDC(nullptr);
        BITMAPINFO info{}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER); info.bmiHeader.biWidth=Width; info.bmiHeader.biHeight=-Height;
        info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32; info.bmiHeader.biCompression=BI_RGB;
        bitmap_=CreateDIBSection(dc_,&info,DIB_RGB_COLORS,&bits_,nullptr,0);
        font_=CreateFontW(-28,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,
            ANTIALIASED_QUALITY,DEFAULT_PITCH,desktop::i18n::font(language_));
        if(!dc_ || !bitmap_ || !font_) {
            if(font_) DeleteObject(font_); if(bitmap_) DeleteObject(bitmap_); if(dc_) DeleteDC(dc_);
            throw std::runtime_error("Cannot allocate settings canvas");
        }
        oldBitmap_=SelectObject(dc_,bitmap_); oldFont_=SelectObject(dc_,font_); SetBkMode(dc_,TRANSPARENT);
    }
    SettingsCanvas(const SettingsCanvas&)=delete;
    SettingsCanvas& operator=(const SettingsCanvas&)=delete;
    ~SettingsCanvas() { SelectObject(dc_,oldFont_); SelectObject(dc_,oldBitmap_); DeleteObject(font_); DeleteObject(bitmap_); DeleteDC(dc_); }
    void setLanguage(desktop::i18n::Language language) {
        if(language_==language) return;
        HFONT replacement=CreateFontW(-28,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,
            ANTIALIASED_QUALITY,DEFAULT_PITCH,desktop::i18n::font(language));
        if(!replacement) throw std::runtime_error("Cannot change settings font");
        auto previous=SelectObject(dc_,replacement);
        if(!previous || previous==HGDI_ERROR) { DeleteObject(replacement); throw std::runtime_error("Cannot select settings font"); }
        DeleteObject(font_); font_=replacement; language_=language; painted_=false;
    }
    void draw(const Settings& settings,desktop::Rect source,int hover) {
        using namespace desktop::i18n;
        using Layout=desktop::SettingsLayout;
        pixels_.begin(bits_);
        // Avoid formatting seven strings and flushing GDI at input frequency
        // when the display values and hover have not changed.
        if(painted_ && hover==lastHover_ && source.width==lastSource_.width && source.height==lastSource_.height &&
           settings.stabilization==lastSettings_.stabilization && settings.deadzonePx==lastSettings_.deadzonePx &&
           settings.smoothingMs==lastSettings_.smoothingMs && settings.resolutionHeight==lastSettings_.resolutionHeight &&
           settings.fps==lastSettings_.fps && settings.effectiveFps()==lastSettings_.effectiveFps() && settings.scale==lastSettings_.scale) return;
        auto output=settings.renderSize(source.width,source.height);
        wchar_t scale[32]{}; swprintf_s(scale,L"%.2f ×",double(settings.scale));
        std::array<std::wstring,Layout::Rows+1> values{
            get(settings.stabilization?Text::On:Text::Off,language_),
            std::to_wstring(int(std::lround(settings.deadzonePx)))+L" px",
            std::to_wstring(int(std::lround(settings.smoothingMs)))+L" ms",
            settings.resolutionHeight?std::to_wstring(settings.resolutionHeight)+L"p":get(Text::Native,language_),
            refreshRateLabel(settings.fps==0,settings.effectiveFps(),language_),scale,
            std::wstring(get(Text::Output,language_))+L": "+std::to_wstring(int(output.x))+L" × "+std::to_wstring(int(output.y))};
        bool full=!painted_ || values!=lastValues_;
        if(full) {
            fillPanelRect(dc_,{0,0,Width,Height},RGB(15,21,30)); pixels_.full();
            SetTextColor(dc_,RGB(235,242,248));
            drawLabel(dc_,get(Text::Settings,language_),{24,16,800,72},DT_LEFT|DT_VCENTER|DT_SINGLELINE);
            constexpr std::array<Text,Layout::Rows> labels{Text::Stabilize,Text::Radius,Text::Smoothing,Text::Resolution,Text::Refresh,Text::RenderScale};
            for(int row=0;row<Layout::Rows;++row) {
                int top=100+row*68;
                drawLabel(dc_,get(labels[size_t(row)],language_),{24,top,360,top+56},DT_LEFT|DT_VCENTER|DT_SINGLELINE);
                if(row>0) drawLabel(dc_,values[size_t(row)].c_str(),{360,top,644,top+56},DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            }
            SetTextColor(dc_,RGB(166,186,200)); drawLabel(dc_,values.back().c_str(),{24,528,936,574},DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        }
        for(int button=0;button<=Layout::Close;++button) {
            if(!full && (lastHover_==hover || (button!=lastHover_ && button!=hover))) continue;
            auto box=Layout::box(button);
            bool selected=button==0 && settings.stabilization;
            fillPanelRect(dc_,box,hover==button?RGB(40,124,143):(selected?RGB(28,69,80):RGB(36,44,57)));
            SetTextColor(dc_,RGB(235,242,248));
            const wchar_t* label=button==Layout::Close?get(Text::Close,language_):(button==0?values[0].c_str():(button==5?L"‹":(button==6?L"›":(button%2?L"−":L"+"))));
            drawLabel(dc_,label,box,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            if(!full) pixels_.changed(box);
        }
        GdiFlush(); painted_=true; lastValues_=std::move(values); lastHover_=hover; lastSettings_=settings; lastSource_=source;
    }
    const std::vector<unsigned char>& rgba() const { return pixels_.rgba(bits_); }
    const std::vector<RECT>& dirtyRegions() const { return pixels_.regions(); }
    void invalidate() { painted_=false; }
    void saveBmp(const std::filesystem::path& path) const {
        BITMAPFILEHEADER file{}; file.bfType=0x4d42; file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER); file.bfSize=file.bfOffBits+Width*Height*4;
        BITMAPINFOHEADER info{}; info.biSize=sizeof(info); info.biWidth=Width; info.biHeight=-Height; info.biPlanes=1; info.biBitCount=32; info.biCompression=BI_RGB;
        std::ofstream out(path,std::ios::binary); out.write(reinterpret_cast<const char*>(&file),sizeof(file)); out.write(reinterpret_cast<const char*>(&info),sizeof(info));
        out.write(static_cast<const char*>(bits_),Width*Height*4); if(!out) throw std::runtime_error("Cannot save settings preview");
    }
};

class VrSettingsPanel {
    vr::VROverlayHandle_t handle_=0;
    DeferredPanelCanvas<SettingsCanvas> canvas_;
    PanelTexture texture_;
    OverlayPlacementCache placement_;
    bool visible_=false;
public:
    explicit VrSettingsPanel(ID3D11Device* device):texture_(device,SettingsCanvas::Width,SettingsCanvas::Height) {
        checkOverlay(vr::VROverlay()->CreateOverlay("local.ovrdesktop.settings","OVR Desktop settings",&handle_),"Create settings");
        // Match the desktop/keyboard sort order so depth-based input agrees
        // with visible occlusion when the detached keyboard crosses this panel.
        vr::VROverlay()->SetOverlayInputMethod(handle_,vr::VROverlayInputMethod_None);
    }
    ~VrSettingsPanel() { if(handle_) { vr::VROverlay()->ClearOverlayTexture(handle_); vr::VROverlay()->DestroyOverlay(handle_); } }
    void setLanguage(desktop::i18n::Language language) { canvas_.setLanguage(language); }
    void hide() { if(visible_) vr::VROverlay()->HideOverlay(handle_); visible_=false; }
    void update(const Settings& settings,desktop::Rect source,int hover,const desktop::Transform& screen,
        const std::optional<desktop::Transform>& head,const std::optional<desktop::Transform>& relative) {
        auto& canvas=canvas_.get();
        canvas.draw(settings,source,hover);
        if(!canvas.dirtyRegions().empty()) { texture_.upload(canvas.rgba(),canvas.dirtyRegions()); texture_.submit(handle_); }
        placement_.position(handle_,desktop::SettingsLayout::pose(screen),head,"Position settings",relative?std::optional<desktop::Transform>{desktop::SettingsLayout::pose(*relative)}:std::nullopt);
        placement_.width(handle_,desktop::SettingsLayout::width(settings.width),"Size settings");
        if(!visible_) { checkOverlay(vr::VROverlay()->ShowOverlay(handle_),"Show settings"); visible_=true; }
    }
};
