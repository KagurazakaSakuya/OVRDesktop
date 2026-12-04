#pragma once
#include "KeyboardInput.h"
#include "KeyboardPointers.h"
#include "PanelTexture.h"
#include "PointerInteraction.h"
#include "Toolbar.h"
#include "KeyboardFocus.h"
#include "KeyboardSession.h"
#include "KeyboardGeometry.h"
#include "KeyboardHeldKeys.h"
#include <atomic>
#include <fstream>
#include <chrono>

class KeyboardCanvas {
    desktop::i18n::Language language_;
    HDC dc_=nullptr;
    HBITMAP bitmap_=nullptr;
    HGDIOBJ oldBitmap_=nullptr,oldFont_=nullptr;
    HFONT font_=nullptr;
    void* bits_=nullptr;
    PanelPixels pixels_{desktop::KeyboardLayout::Width,desktop::KeyboardLayout::Height};
    desktop::KeyboardModifiers lastMods_;
    bool painted_=false,lastBlocked_=false,lastLocked_=false,lastExpanded_=true;
    std::array<int,2> lastHover_{{-1,-1}};
    std::array<WORD,2> lastHeldKeys_{};
    PanelPointer lastPointer_;
    const desktop::KeyboardLayout* lastLayout_=nullptr;
public:
    static constexpr int Width=desktop::KeyboardLayout::Width,Height=desktop::KeyboardLayout::Height;
    explicit KeyboardCanvas(desktop::i18n::Language language=desktop::i18n::language()):language_(language) {
        dc_=CreateCompatibleDC(nullptr);
        BITMAPINFO info{}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=Width; info.bmiHeader.biHeight=-Height;
        info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32; info.bmiHeader.biCompression=BI_RGB;
        bitmap_=CreateDIBSection(dc_,&info,DIB_RGB_COLORS,&bits_,nullptr,0);
        font_=CreateFontW(-23,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,desktop::i18n::font(language_));
        if(!dc_ || !bitmap_ || !font_) {
            if(font_) DeleteObject(font_); if(bitmap_) DeleteObject(bitmap_); if(dc_) DeleteDC(dc_);
            throw std::runtime_error("Cannot allocate keyboard canvas");
        }
        oldBitmap_=SelectObject(dc_,bitmap_); oldFont_=SelectObject(dc_,font_); SetBkMode(dc_,TRANSPARENT);
    }
    KeyboardCanvas(const KeyboardCanvas&)=delete;
    KeyboardCanvas& operator=(const KeyboardCanvas&)=delete;
    ~KeyboardCanvas() {
        SelectObject(dc_,oldFont_); SelectObject(dc_,oldBitmap_);
        DeleteObject(font_); DeleteObject(bitmap_); DeleteDC(dc_);
    }
    void setLanguage(desktop::i18n::Language language) {
        if(language_==language) return;
        HFONT replacement=CreateFontW(-23,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,desktop::i18n::font(language));
        if(!replacement) throw std::runtime_error("Cannot change keyboard font");
        auto previous=SelectObject(dc_,replacement);
        if(!previous || previous==HGDI_ERROR) { DeleteObject(replacement); throw std::runtime_error("Cannot select keyboard font"); }
        DeleteObject(font_); font_=replacement; language_=language; painted_=false; lastLayout_=nullptr;
    }
    void draw(const desktop::KeyboardLayout& layout,const desktop::KeyboardModifiers& mods,const std::array<int,2>& hover,bool blocked=false,const PanelPointer& pointer={},bool locked=false,const std::array<WORD,2>& heldKeys={}) {
        pixels_.begin(bits_);
        bool full=!painted_ || &layout!=lastLayout_ || mods.shift!=lastMods_.shift || mods.caps!=lastMods_.caps ||
            mods.control!=lastMods_.control || mods.alt!=lastMods_.alt || mods.win!=lastMods_.win || blocked!=lastBlocked_ || locked!=lastLocked_ || layout.expanded()!=lastExpanded_ ||
            heldKeys!=lastHeldKeys_ || pointer.visible() || lastPointer_.visible();
        RECT status{16,30,284,58};
        if(full) {
            fillPanelRect(dc_,{0,0,Width,Height},RGB(15,21,30)); pixels_.full();
            const auto held=mods.heldLabel(language_);
            RECT title{16,6,284,blocked || !held.empty()?30L:58L}; SetTextColor(dc_,RGB(235,242,248));
            desktop::i18n::drawLabel(dc_,desktop::i18n::get(desktop::i18n::Text::KeyboardTitle,language_),title,DT_VCENTER|DT_SINGLELINE);
            if(blocked) {
                SetTextColor(dc_,RGB(255,204,102));
                desktop::i18n::drawLabel(dc_,desktop::i18n::get(desktop::i18n::Text::ReleaseModifiers,language_),status,DT_VCENTER|DT_SINGLELINE);
            } else {
                SetTextColor(dc_,RGB(91,227,226));
                desktop::i18n::drawLabel(dc_,held.c_str(),status,DT_VCENTER|DT_SINGLELINE);
            }
            if(layout.expanded()) {
                SetTextColor(dc_,RGB(144,161,183));
                RECT nav{desktop::KeyboardLayout::BaseWidth+8,64,Width-8,120};
                desktop::i18n::drawLabel(dc_,desktop::i18n::get(desktop::i18n::Text::KeyboardNavigation,language_),nav,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            }
        }
        SetTextColor(dc_,RGB(235,242,248));
        const auto& keys=layout.keys();
        for(size_t i=0;i<keys.size();++i) {
            const bool highlighted=int(i)==hover[0] || int(i)==hover[1];
            const bool wasHighlighted=int(i)==lastHover_[0] || int(i)==lastHover_[1];
            if(!full && highlighted==wasHighlighted) continue;
            const auto& key=keys[i]; if(!layout.visible(key)) continue; RECT box=key.box;
            const bool selected=mods.selected(key.kind) || (key.kind==desktop::KeyKind::Lock && locked) ||
                (key.kind==desktop::KeyKind::Key && key.code && (heldKeys[0]==key.code || heldKeys[1]==key.code));
            const bool disabled=locked && desktop::keyboardGeometryControl(key.kind);
            fillPanelRect(dc_,box,disabled?RGB(28,34,44):(highlighted?RGB(40,124,143):(selected?RGB(28,99,108):RGB(36,44,57))));
            SetTextColor(dc_,disabled?RGB(101,115,134):RGB(235,242,248));
            const wchar_t* label=key.kind==desktop::KeyKind::Lock && locked?desktop::i18n::get(desktop::i18n::Text::Locked,language_):
                (key.kind==desktop::KeyKind::Expand?desktop::i18n::get(layout.expanded()?desktop::i18n::Text::KeyboardCollapse:desktop::i18n::Text::KeyboardExpand,language_):
                    (mods.upper(key)?key.upper:key.lower).c_str());
            desktop::i18n::drawLabel(dc_,label,box,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            if(!full) pixels_.changed(box);
        }
        drawPanelPointer(dc_,pointer);
        GdiFlush();
        painted_=true; lastMods_=mods; lastBlocked_=blocked; lastLocked_=locked; lastExpanded_=layout.expanded(); lastHover_=hover; lastHeldKeys_=heldKeys; lastPointer_=pointer; lastLayout_=&layout;
    }
    void draw(const desktop::KeyboardLayout& layout,const desktop::KeyboardModifiers& mods,int hover,bool blocked=false,const PanelPointer& pointer={},bool locked=false) {
        draw(layout,mods,std::array<int,2>{{hover,-1}},blocked,pointer,locked);
    }
    const std::vector<unsigned char>& rgba() const { return pixels_.rgba(bits_); }
    const std::vector<RECT>& dirtyRegions() const { return pixels_.regions(); }
    void invalidate() { painted_=false; }
    void saveBmp(const std::filesystem::path& path) const {
        const int width=lastExpanded_?Width:desktop::KeyboardLayout::BaseWidth;
        BITMAPFILEHEADER file{}; file.bfType=0x4d42; file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER); file.bfSize=file.bfOffBits+width*Height*4;
        BITMAPINFOHEADER info{}; info.biSize=sizeof(info); info.biWidth=width; info.biHeight=-Height;
        info.biPlanes=1; info.biBitCount=32; info.biCompression=BI_RGB;
        std::ofstream out(path,std::ios::binary);
        out.write(reinterpret_cast<const char*>(&file),sizeof(file)); out.write(reinterpret_cast<const char*>(&info),sizeof(info));
        for(int row=0;row<Height;++row) out.write(static_cast<const char*>(bits_)+size_t(row)*Width*4,width*4);
        if(!out) throw std::runtime_error("Cannot write keyboard preview");
    }
};

class VrKeyboard {
    vr::VROverlayHandle_t handle_=vr::k_ulOverlayHandleInvalid;
    desktop::i18n::Language language_=desktop::i18n::language();
    DeferredPanelCanvas<KeyboardCanvas> canvas_;
    PanelTexture texture_;
    OverlayPlacementCache overlayPlacement_;
    desktop::KeyboardLayout layout_;
    desktop::KeyboardModifiers mods_;
    desktop::KeyboardPointers pointers_;
    desktop::KeyboardHeldKeys heldKeys_;
    const std::atomic<bool>& running_;
    KeyboardSender input_;
    desktop::KeyboardFocus focus_;
    desktop::KeyboardSession session_;
    bool visible_=false,dirty_=true,blocked_=false,geometryChanged_=false;
    std::optional<bool> textureExpanded_;
    std::array<int,2> hover_{{-1,-1}};
    static double nowSeconds() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    bool targetReady() {
        HWND current=GetForegroundWindow();
        if(current && !IsWindow(current)) current=nullptr;
        auto result=focus_.update(reinterpret_cast<std::uintptr_t>(current),nowSeconds());
        if(result.release) { releaseModifiers(); resetPointer(); }
        else if(result.changed) resetPointer(); // Intentional shortcuts may keep modifiers, never a held ordinary key.
        return result.ready;
    }
public:
    desktop::PanelPlacement& placement() { return session_.placement; }
    VrKeyboard(ID3D11Device* device,const std::atomic<bool>& running,KeyboardExitState& exit,std::function<bool(unsigned)> physicallyHeld={}):
        texture_(device,KeyboardCanvas::Width,KeyboardCanvas::Height),running_(running),input_(exit,sendDesktopInput,std::move(physicallyHeld)) {
        checkOverlay(vr::VROverlay()->CreateOverlay("local.ovrdesktop.keyboard","OVR Desktop keyboard",&handle_),"Create own keyboard");
        vr::VROverlay()->SetOverlayInputMethod(handle_,vr::VROverlayInputMethod_None);
        placement().width*=float(desktop::KeyboardLayout::Width)/desktop::KeyboardLayout::BaseWidth;
    }
    ~VrKeyboard() { close(); if(handle_) { vr::VROverlay()->ClearOverlayTexture(handle_); vr::VROverlay()->DestroyOverlay(handle_); } }
    void setLanguage(desktop::i18n::Language language) {
        if(language_==language) return;
        desktop::KeyboardLayout translated(language,layout_.expanded());
        canvas_.setLanguage(language);
        layout_=std::move(translated); language_=language; dirty_=true;
        // Key geometry does not change with language. Keep the trigger latch,
        // held modifiers, focus and panel placement exactly as they were.
    }
    vr::VROverlayHandle_t handle() const { return handle_; }
    bool isOpen() const { return session_.isOpen(); }
    bool isActive() const { return session_.active(); }
    bool canGrab() const { return session_.canGrab(); }
    bool inputReleased() const { return input_.empty(); }
    static float height(float width) { return width*KeyboardCanvas::Height/KeyboardCanvas::Width; }
    float surfaceHeight() const { return desktop::keyboardHeight(session_.placement.width,layout_); }
    bool expanded() const { return layout_.expanded(); }
    bool takeGeometryChange() { const bool changed=geometryChanged_; geometryChanged_=false; return changed; }
    void resetPointer() {
        if(!heldKeys_.empty()) {
            dirty_=true;
            if(!heldKeys_.releaseAll(input_)) releaseModifiers();
        }
        pointers_.reset();
        if(hover_[0]!=-1 || hover_[1]!=-1) { hover_={{-1,-1}}; dirty_=true; }
    }
    void close() {
        releaseModifiers(); focus_.reset();
        if(visible_) vr::VROverlay()->HideOverlay(handle_);
        session_.close(); visible_=false; mods_.reset(); resetPointer(); dirty_=true;
    }
    void setDesktopVisible(bool value) {
        if(!session_.setAvailable(value)) return;
        if(!value) {
            releaseModifiers(); focus_.reset(); resetPointer();
            if(visible_) vr::VROverlay()->HideOverlay(handle_);
            visible_=false;
        } else if(isOpen()) {
            // Resume against the current foreground app with a fresh trigger;
            // never replay held modifiers or summon/move the stored panel here.
            HWND target=GetForegroundWindow();
            focus_.open(target && IsWindow(target)?reinterpret_cast<std::uintptr_t>(target):0);
            resetPointer();
        }
    }
    void toggle(const desktop::Transform& head) {
        if(!running_) return;
        input_.retryRelease();
        if(isOpen()) { close(); return; }
        if(!input_.empty()) return;
        HWND target=GetForegroundWindow();
        focus_.open(target && IsWindow(target)?reinterpret_cast<std::uintptr_t>(target):0);
        mods_.reset(); resetPointer(); blocked_=false; dirty_=true; session_.openFacing(head);
    }
    void poll(bool available) {
        input_.retryRelease();
        if(!running_) close();
        else if(!available) setDesktopVisible(false);
        else if(isActive()) targetReady();
    }
    void releaseModifiers() {
        dirty_=dirty_ || blocked_ || mods_.shift || mods_.control || mods_.alt || mods_.win || mods_.caps || !heldKeys_.empty();
        heldKeys_.forget();
        input_.release(); mods_.reset(); blocked_=false;
    }
    void interact(const std::array<desktop::KeyboardPointerSample,2>& hands,bool allowDesktopInput=true) {
        // Poll again before consuming a press in case focus changed this frame.
        // A missing foreground window pauses typing but keeps the keyboard open.
        const bool ready=isActive() && running_ && targetReady() && allowDesktopInput;
        const auto previousHeld=heldKeys_.codes();
        if(!heldKeys_.releaseInactive(hands,ready,input_)) { releaseModifiers(); resetPointer(); return; }
        if(previousHeld!=heldKeys_.codes()) dirty_=true;
        const auto frame=pointers_.update(layout_,hands,isActive() && running_,ready);
        if(frame.hover!=hover_) { hover_=frame.hover; dirty_=true; }
        bool blockedThisFrame=false;
        std::array<bool,2> dispatched{};
        for(int pressed:desktop::keyboardPressOrder(layout_,frame.pressed)) {
            if(pressed<0) continue;
            size_t hand=0;
            if(dispatched[0] || frame.pressed[0]!=pressed) hand=1;
            dispatched[hand]=true;
            const auto& key=layout_.keys()[size_t(pressed)];
            if(key.kind==desktop::KeyKind::Close) { close(); return; }
            if(key.kind==desktop::KeyKind::ReleaseAll) { releaseModifiers(); resetPointer(); return; }
            dirty_=true;
            if(key.kind==desktop::KeyKind::Lock) { placement().locked=!placement().locked; continue; }
            if(desktop::keyboardGeometryControl(key.kind)) {
                const bool changed=key.kind==desktop::KeyKind::Expand?desktop::setKeyboardExpanded(placement(),layout_,!layout_.expanded()):
                    desktop::resizeKeyboard(placement(),key.kind==desktop::KeyKind::Larger);
                if(changed) { geometryChanged_=true; if(canvas_.allocated()) canvas_.get().invalidate(); resetPointer(); }
                return;
            }
            // Recheck between hand presses: a shortcut or foreground change
            // must never let the other hand type into an unexpected window.
            if(!isActive() || !running_ || !allowDesktopInput || !targetReady()) { resetPointer(); return; }
            if(key.kind==desktop::KeyKind::Caps) { mods_.toggle(key.kind); continue; }
            bool releasing=desktop::modifierCode(key.kind)!=0 && mods_.selected(key.kind);
            bool blocked=!releasing && physicalKeyboardModifiersHeld(input_);
            if(blocked) { blocked_=blockedThisFrame=true; continue; }
            auto events=keyboardTapEventsPreservingHeldKeys(key,mods_,(GetKeyState(VK_CAPITAL)&1)!=0,heldKeys_.codes());
            if(events.empty()) continue;
            // A physical press may overlap one of our sticky keys. Defer the
            // operation without dismissing the panel or releasing the real key.
            blocked=input_.blockedByPhysicalInput(events);
            if(blocked) { blocked_=blockedThisFrame=true; continue; }
            blocked_=blockedThisFrame;
            if(mods_.win || mods_.alt || mods_.control || key.kind==desktop::KeyKind::Win ||
               key.kind==desktop::KeyKind::Alt || key.kind==desktop::KeyKind::Language)
                focus_.followShortcut(nowSeconds());
            const bool sent=key.kind==desktop::KeyKind::Key?
                heldKeys_.press(hand,key,mods_,(GetKeyState(VK_CAPITAL)&1)!=0,nowSeconds(),input_):input_.send(std::move(events));
            if(sent) mods_.toggle(key.kind);
            else if(input_.lastSendBlockedByPhysicalInput()) blocked_=blockedThisFrame=true;
            else {
                std::cerr << "Keyboard input blocked. Check target-window permissions.\n"; close(); return;
            }
        }
        if(ready && !heldKeys_.empty() && physicalKeyboardModifiersHeld(input_)) { releaseModifiers(); resetPointer(); return; }
        if(ready && !heldKeys_.repeat(mods_,(GetKeyState(VK_CAPITAL)&1)!=0,nowSeconds(),input_)) {
            const bool physical=input_.lastSendBlockedByPhysicalInput();
            releaseModifiers(); resetPointer();
            if(physical) { blocked_=true; dirty_=true; }
            else { std::cerr << "Keyboard repeat blocked. Check target-window permissions.\n"; close(); }
        }
    }
    void update() {
        if(!isActive()) return;
        if(!textureExpanded_ || *textureExpanded_!=layout_.expanded()) {
            vr::VRTextureBounds_t bounds{0,0,float(layout_.width())/KeyboardCanvas::Width,1};
            checkOverlay(vr::VROverlay()->SetOverlayTextureBounds(handle_,&bounds),"Crop keyboard function area");
            textureExpanded_=layout_.expanded();
        }
        if(dirty_) {
            auto& canvas=canvas_.get();
            canvas.draw(layout_,mods_,hover_,blocked_,{},placement().locked,heldKeys_.codes());
            if(!canvas.dirtyRegions().empty()) { texture_.upload(canvas.rgba(),canvas.dirtyRegions()); texture_.submit(handle_); }
            dirty_=false;
        }
        overlayPlacement_.position(handle_,placement().pose,{},"Position keyboard");
        overlayPlacement_.width(handle_,placement().width,"Size keyboard");
        if(!visible_) { checkOverlay(vr::VROverlay()->ShowOverlay(handle_),"Show keyboard"); visible_=true; }
    }
};
