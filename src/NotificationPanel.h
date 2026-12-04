#pragma once
#include "PanelTexture.h"
#include "Notifications.h"
#include "Localization.h"
#include <chrono>
#include <fstream>

class NotificationCanvas {
    desktop::i18n::Language language_;
    HDC dc_=nullptr;
    HBITMAP bitmap_=nullptr;
    HGDIOBJ oldBitmap_=nullptr;
    void* bits_=nullptr;
public:
    static constexpr int Width=900,Height=270;
    explicit NotificationCanvas(desktop::i18n::Language language=desktop::i18n::language()):language_(language) {
        dc_=CreateCompatibleDC(nullptr);
        BITMAPINFO info{}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=Width; info.bmiHeader.biHeight=-Height;
        info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32; info.bmiHeader.biCompression=BI_RGB;
        bitmap_=CreateDIBSection(dc_,&info,DIB_RGB_COLORS,&bits_,nullptr,0);
        if(!dc_ || !bitmap_) {
            if(bitmap_) DeleteObject(bitmap_); if(dc_) DeleteDC(dc_);
            throw std::runtime_error("Cannot allocate notification canvas");
        }
        oldBitmap_=SelectObject(dc_,bitmap_); SetBkMode(dc_,TRANSPARENT);
    }
    NotificationCanvas(const NotificationCanvas&)=delete;
    NotificationCanvas& operator=(const NotificationCanvas&)=delete;
    ~NotificationCanvas() { SelectObject(dc_,oldBitmap_); DeleteObject(bitmap_); DeleteDC(dc_); }
    void setLanguage(desktop::i18n::Language language) { language_=language; }
    void draw(const desktop::NotificationText& text) {
        RECT background{0,0,Width,Height}; HBRUSH brush=CreateSolidBrush(RGB(15,21,30));
        FillRect(dc_,&background,brush); DeleteObject(brush);
        RECT accent{0,0,7,Height}; brush=CreateSolidBrush(RGB(91,227,226)); FillRect(dc_,&accent,brush); DeleteObject(brush);
        auto line=[&](const std::wstring& value,RECT area,int size,COLORREF color,UINT format) {
            HFONT font=CreateFontW(-size,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,desktop::i18n::font(language_));
            if(!font) throw std::runtime_error("Cannot allocate notification font");
            auto old=SelectObject(dc_,font); SetTextColor(dc_,color);
            DrawTextW(dc_,value.c_str(),-1,&area,format|DT_NOPREFIX);
            SelectObject(dc_,old); DeleteObject(font);
        };
        line(text.app.empty()?desktop::i18n::get(desktop::i18n::Text::Notification,language_):text.app,{30,16,Width-30,66},32,RGB(91,227,226),DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
        line(text.body,{30,80,Width-30,Height-20},30,RGB(235,242,248),DT_WORDBREAK|DT_EDITCONTROL|DT_END_ELLIPSIS);
        GdiFlush();
    }
    std::vector<unsigned char> rgba() const {
        std::vector<unsigned char> result(size_t(Width)*Height*4);
        auto* src=static_cast<const unsigned char*>(bits_);
        for(size_t i=0;i<result.size();i+=4) { result[i]=src[i+2]; result[i+1]=src[i+1]; result[i+2]=src[i]; result[i+3]=255; }
        return result;
    }
    void saveBmp(const std::filesystem::path& path) const {
        BITMAPFILEHEADER file{}; file.bfType=0x4d42; file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER); file.bfSize=file.bfOffBits+Width*Height*4;
        BITMAPINFOHEADER info{}; info.biSize=sizeof(info); info.biWidth=Width; info.biHeight=-Height; info.biPlanes=1; info.biBitCount=32;
        std::ofstream out(path,std::ios::binary);
        out.write(reinterpret_cast<const char*>(&file),sizeof(file)); out.write(reinterpret_cast<const char*>(&info),sizeof(info));
        out.write(static_cast<const char*>(bits_),Width*Height*4);
        if(!out) throw std::runtime_error("Cannot write notification preview");
    }
};

class NotificationPanel {
    using Clock=std::chrono::steady_clock;
    vr::VROverlayHandle_t handle_=0;
    ComPtr<ID3D11Device> device_;
    std::unique_ptr<PanelTexture> texture_;
    std::unique_ptr<NotificationCanvas> canvas_;
    desktop::i18n::Language language_=desktop::i18n::language();
    desktop::NotificationText text_;
    bool visible_=false,dirty_=false;
    Clock::time_point expires_{};
public:
    explicit NotificationPanel(ID3D11Device* device):device_(device) {
        checkOverlay(vr::VROverlay()->CreateOverlay("local.ovrdesktop.notification","OVR Desktop notification",&handle_),"Create notification overlay");
        vr::VROverlay()->SetOverlayInputMethod(handle_,vr::VROverlayInputMethod_None);
        // Place the whole card below the forward sightline (center about 18 degrees down).
        // Retain head-relative placement so it stays in the lower middle when the head turns.
        desktop::Transform lowerCenter; lowerCenter.m[1][3]=-.45f; lowerCenter.m[2][3]=-1.35f; auto pose=toVR(lowerCenter);
        checkOverlay(vr::VROverlay()->SetOverlayTransformTrackedDeviceRelative(handle_,vr::k_unTrackedDeviceIndex_Hmd,&pose),"Position notification below center");
        checkOverlay(vr::VROverlay()->SetOverlayWidthInMeters(handle_,.75f),"Size notification");
    }
    ~NotificationPanel() { hide(); if(handle_) { vr::VROverlay()->ClearOverlayTexture(handle_); vr::VROverlay()->DestroyOverlay(handle_); } }
    vr::VROverlayHandle_t handle() const { return handle_; }
    void setLanguage(desktop::i18n::Language language) {
        if(language_==language) return;
        language_=language;
        if(canvas_) { canvas_->setLanguage(language); dirty_=true; }
    }
    void hide() {
        if(visible_) vr::VROverlay()->HideOverlay(handle_);
        visible_=false; dirty_=false; text_={};
    }
    void update(NotificationReader& reader,bool eligible) {
        reader.eligible(eligible);
        if(!eligible || !reader.allowed()) { hide(); return; }
        auto now=Clock::now();
        if(visible_ && (now>=expires_ || !reader.current(text_))) hide();
        if(visible_ && dirty_) {
            canvas_->draw(text_); texture_->upload(canvas_->rgba()); texture_->submit(handle_); dirty_=false;
        }
        if(auto text=reader.take()) {
            // Most sessions never show a toast. Allocate the CPU/GPU image only
            // on first use, then retain it for subsequent notifications.
            if(!canvas_) canvas_=std::make_unique<NotificationCanvas>(language_);
            if(!texture_) texture_=std::make_unique<PanelTexture>(device_.Get(),NotificationCanvas::Width,NotificationCanvas::Height);
            text_=std::move(*text); canvas_->draw(text_); texture_->upload(canvas_->rgba()); texture_->submit(handle_); dirty_=false;
            if(!visible_) checkOverlay(vr::VROverlay()->ShowOverlay(handle_),"Show notification");
            expires_=Clock::now()+std::chrono::seconds(5); visible_=true;
        }
    }
};
