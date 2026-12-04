#pragma once
#include "Common.h"
#include "AdministratorInput.h"
#include "Localization.h"
#include <array>
#include <vector>
#include <atomic>
#include <functional>

namespace desktop {
enum class KeyKind { Key, Shift, Caps, Control, Alt, Win, Language, ImeMode, Copy, Paste, ReleaseAll, Close, Lock, Expand, Smaller, Larger };
inline bool keyboardGeometryControl(KeyKind kind) { return kind==KeyKind::Expand || kind==KeyKind::Smaller || kind==KeyKind::Larger; }
inline bool keyboardLocalControl(KeyKind kind) {
    return kind==KeyKind::Lock || kind==KeyKind::Close || kind==KeyKind::ReleaseAll || keyboardGeometryControl(kind);
}
inline WORD modifierCode(KeyKind kind) {
    switch(kind) {
    case KeyKind::Shift: return VK_LSHIFT;
    case KeyKind::Control: return VK_LCONTROL;
    case KeyKind::Alt: return VK_LMENU;
    case KeyKind::Win: return VK_LWIN;
    default: return 0;
    }
}
struct KeyboardKey {
    RECT box;
    std::wstring lower,upper;
    WORD code=0;
    KeyKind kind=KeyKind::Key;
    bool extended=false;
};
class KeyboardLayout {
    std::vector<KeyboardKey> keys_;
    bool expanded_=true;
public:
    static constexpr int BaseWidth=1260,Width=BaseWidth+3*84,Height=448,KeysTop=120;
    explicit KeyboardLayout(i18n::Language language=i18n::language(),bool expanded=true):expanded_(expanded) {
        using namespace i18n;
        float x=0; int row=0;
        auto add=[&](const wchar_t* text,WORD code,float units=1,const wchar_t* upper=nullptr,KeyKind kind=KeyKind::Key) {
            RECT box{LONG(std::lround(x*84))+4,KeysTop+row*64+4,LONG(std::lround((x+units)*84))-4,KeysTop+(row+1)*64-4};
            keys_.push_back({box,text,upper?upper:text,code,kind}); x+=units;
        };
        // The function row is always present; navigation keys live on the
        // collapsible right side without compressing the main keys.
        auto function=[&](const wchar_t* text,WORD code,float units=1) {
            RECT box{LONG(std::lround(x*84))+4,68,LONG(std::lround((x+units)*84))-4,116};
            keys_.push_back({box,text,text,code}); x+=units;
        };
        function(L"Esc",VK_ESCAPE);
        for(int i=0;i<12;++i) { const auto text=L"F"+std::to_wstring(i+1); function(text.c_str(),WORD(VK_F1+i),5.f/6.f); }
        function(L"PrtSc",VK_SNAPSHOT,1.5f); function(L"ScrLk",VK_SCROLL,1.25f); function(L"Pause",VK_PAUSE,1.25f);
        x=0; add(L"`",VK_OEM_3,1,L"~");
        const wchar_t* digits=L"1234567890",*symbols=L"!@#$%^&*()";
        for(int i=0;i<10;++i) { std::wstring a(1,digits[i]),b(1,symbols[i]); add(a.c_str(),WORD(digits[i]),1,b.c_str()); }
        add(L"-",VK_OEM_MINUS,1,L"_"); add(L"=",VK_OEM_PLUS,1,L"+"); add(get(Text::Backspace,language),VK_BACK,2);
        auto letters=[&](const wchar_t* text) {
            for(const wchar_t* c=text;*c;++c) { std::wstring lower(1,wchar_t(*c+L'a'-L'A')),upper(1,*c); add(lower.c_str(),WORD(*c),1,upper.c_str()); }
        };
        ++row; x=0; add(L"Tab",VK_TAB,1.5f); letters(L"QWERTYUIOP");
        add(L"[",VK_OEM_4,1,L"{"); add(L"]",VK_OEM_6,1,L"}"); add(L"\\",VK_OEM_5,1.5f,L"|");
        ++row; x=0; add(L"Caps",0,1.75f,nullptr,KeyKind::Caps); letters(L"ASDFGHJKL");
        add(L";",VK_OEM_1,1,L":"); add(L"'",VK_OEM_7,1,L"\""); add(get(Text::Enter,language),VK_RETURN,2.25f);
        ++row; x=0; add(L"Shift",0,2.25f,nullptr,KeyKind::Shift); letters(L"ZXCVBNM");
        add(L",",VK_OEM_COMMA,1,L"<"); add(L".",VK_OEM_PERIOD,1,L">"); add(L"/",VK_OEM_2,1,L"?");
        add(L"Shift",0,2.75f,nullptr,KeyKind::Shift);
        ++row; x=0; add(L"Ctrl",0,1.25f,nullptr,KeyKind::Control); add(L"Win",0,1,nullptr,KeyKind::Win);
        add(L"Alt",0,1.25f,nullptr,KeyKind::Alt);
        add(get(Text::InputLanguage,language),0,1.75f,nullptr,KeyKind::Language);
        add(get(Text::Ime,language),0,1.25f,nullptr,KeyKind::ImeMode); add(get(Text::Space,language),VK_SPACE,4.5f);
        add(L"Alt",0,1,nullptr,KeyKind::Alt); add(L"Ctrl",0,1.25f,nullptr,KeyKind::Control); add(L"Menu",VK_APPS,1.75f);
        auto right=[&](int col,int r,const wchar_t* text,WORD code) {
            RECT box{BaseWidth+col*84+4,KeysTop+r*64+4,BaseWidth+(col+1)*84-4,KeysTop+(r+1)*64-4};
            keys_.push_back({box,text,text,code});
        };
        right(0,0,L"Ins",VK_INSERT); right(1,0,L"Home",VK_HOME); right(2,0,L"PgUp",VK_PRIOR);
        right(0,1,L"Del",VK_DELETE); right(1,1,L"End",VK_END); right(2,1,L"PgDn",VK_NEXT);
        right(1,3,L"↑",VK_UP); right(0,4,L"←",VK_LEFT); right(1,4,L"↓",VK_DOWN); right(2,4,L"→",VK_RIGHT);
        auto control=[&](RECT box,Text text,KeyKind kind) { keys_.push_back({box,get(text,language),get(text,language),0,kind}); };
        control({300,10,400,54},Text::Copy,KeyKind::Copy); control({410,10,510,54},Text::Paste,KeyKind::Paste);
        control({520,10,590,54},Text::KeyboardSmaller,KeyKind::Smaller); control({600,10,670,54},Text::KeyboardLarger,KeyKind::Larger);
        control({680,10,848,54},Text::KeyboardExpand,KeyKind::Expand);
        control({BaseWidth-396,10,BaseWidth-280,54},Text::Lock,KeyKind::Lock);
        control({BaseWidth-268,10,BaseWidth-128,54},Text::ReleaseAll,KeyKind::ReleaseAll);
        control({BaseWidth-116,10,BaseWidth-8,54},Text::Close,KeyKind::Close);
    }
    int width() const { return expanded_?Width:BaseWidth; }
    bool expanded() const { return expanded_; }
    void setExpanded(bool value) { expanded_=value; }
    bool visible(const KeyboardKey& key) const { return key.box.left<width(); }
    const std::vector<KeyboardKey>& keys() const { return keys_; }
    int hit(Vec2 pixel) const {
        if(!std::isfinite(pixel.x) || !std::isfinite(pixel.y) || pixel.x<0 || pixel.x>=width() || pixel.y<0 || pixel.y>=Height) return -1;
        for(size_t i=0;i<keys_.size();++i) {
            const auto& b=keys_[i].box;
            if(pixel.x>=b.left && pixel.x<b.right && pixel.y>=b.top && pixel.y<b.bottom) return int(i);
        }
        return -1;
    }
};
struct KeyboardModifiers {
    bool shift=false,caps=false,control=false,alt=false,win=false;
    void reset() { *this={}; }
    bool selected(KeyKind kind) const {
        return (kind==KeyKind::Shift && shift)||(kind==KeyKind::Caps && caps)||
            (kind==KeyKind::Control && control)||(kind==KeyKind::Alt && alt)||(kind==KeyKind::Win && win);
    }
    bool toggle(KeyKind kind) {
        switch(kind) {
        case KeyKind::Shift: shift=!shift; return true;
        case KeyKind::Caps: caps=!caps; return true;
        case KeyKind::Control: control=!control; return true;
        case KeyKind::Alt: alt=!alt; return true;
        case KeyKind::Win: win=!win; return true;
        default: return false;
        }
    }
    bool upper(const KeyboardKey& key) const { return key.code>='A' && key.code<='Z' ? shift!=caps : shift; }
    std::wstring heldLabel(i18n::Language language=i18n::language()) const {
        std::wstring label;
        for(auto entry:{std::pair{shift,L"Shift"},std::pair{control,L"Ctrl"},std::pair{alt,L"Alt"},std::pair{win,L"Win"}})
            if(entry.first) { if(!label.empty()) label+=L" + "; label+=entry.second; }
        return label.empty()?L"":std::wstring(i18n::get(i18n::Text::Held,language))+label;
    }
};
}

inline INPUT virtualKeyEvent(WORD code,bool up=false,bool extended=false) {
    INPUT event{}; event.type=INPUT_KEYBOARD; event.ki.wVk=code;
    if(up) event.ki.dwFlags|=KEYEVENTF_KEYUP;
    if(extended || code==VK_LEFT || code==VK_RIGHT || code==VK_UP || code==VK_DOWN || code==VK_DELETE ||
       code==VK_HOME || code==VK_END || code==VK_PRIOR || code==VK_NEXT || code==VK_INSERT || code==VK_DIVIDE ||
       code==VK_NUMLOCK || code==VK_APPS || code==VK_SNAPSHOT || code==VK_LWIN || code==VK_RWIN || code==VK_RCONTROL || code==VK_RMENU)
        event.ki.dwFlags|=KEYEVENTF_EXTENDEDKEY;
    return event;
}
// Virtual keys go through the foreground app's Windows IME. The custom panel uses
// this overload, never Unicode VK_PACKET text or SteamVR's modal keyboard.
inline std::vector<INPUT> keyboardEvents(const desktop::KeyboardKey& key,const desktop::KeyboardModifiers& mods,bool windowsCaps=false) {
    using desktop::KeyKind;
    if(WORD code=desktop::modifierCode(key.kind)) return {virtualKeyEvent(code,mods.selected(key.kind))};
    if(key.kind!=KeyKind::Key && key.kind!=KeyKind::Language && key.kind!=KeyKind::ImeMode && key.kind!=KeyKind::Copy && key.kind!=KeyKind::Paste) return {};
    const std::array<WORD,4> codes{VK_LCONTROL,VK_LMENU,VK_LSHIFT,VK_LWIN};
    std::array<bool,4> original{mods.control,mods.alt,mods.shift,mods.win},desired=original;
    WORD code=key.code;
    if(key.kind==KeyKind::Language) { desired={false,false,false,true}; code=VK_SPACE; }
    else if(key.kind==KeyKind::ImeMode) { desired={}; code=VK_LSHIFT; }
    else if(key.kind==KeyKind::Copy || key.kind==KeyKind::Paste) {
        desired={true,false,false,false}; code=key.kind==KeyKind::Copy?'C':'V';
    }
    else if(code>='A' && code<='Z' && !mods.control && !mods.alt && !mods.win)
        desired[2]=(mods.shift!=mods.caps)!=windowsCaps;
    std::vector<INPUT> events;
    auto transition=[&](const auto& from,const auto& to,bool pressFirst=false) {
        auto release=[&] { for(size_t i=codes.size();i-->0;) if(from[i] && !to[i]) events.push_back(virtualKeyEvent(codes[i],true)); };
        auto press=[&] { for(size_t i=0;i<codes.size();++i) if(!from[i] && to[i]) events.push_back(virtualKeyEvent(codes[i])); };
        if(pressFirst) { press(); release(); } else { release(); press(); }
    };
    // Establish Ctrl before releasing a latched Win/Alt for clipboard shortcuts.
    transition(original,desired,key.kind==KeyKind::Copy || key.kind==KeyKind::Paste);
    events.push_back(virtualKeyEvent(code,false,key.extended)); events.push_back(virtualKeyEvent(code,true,key.extended));
    transition(desired,original); // Temporary case/IME adjustments never unlock latched modifiers.
    return events;
}
inline std::vector<INPUT> keyboardReleases(const std::vector<INPUT>& events,UINT sent,const std::vector<INPUT>& initial={}) {
    std::vector<INPUT> held=initial;
    for(size_t i=0;i<std::min(size_t(sent),events.size());++i) {
        const auto& event=events[i];
        auto found=std::find_if(held.begin(),held.end(),[&](const INPUT& down) { return down.ki.wVk==event.ki.wVk; });
        if(event.ki.dwFlags&KEYEVENTF_KEYUP) { if(found!=held.end()) held.erase(found); }
        else if(found==held.end()) held.push_back(event);
    }
    std::reverse(held.begin(),held.end());
    for(auto& event:held) event.ki.dwFlags|=KEYEVENTF_KEYUP;
    return held;
}

// Outlives the OpenVR objects. The shutdown watchdog can release injected keys
// even if the render thread is stuck inside a driver/API call.
class KeyboardExitState {
    // Two bits per VK keep its pending/extended identity in one atomic word.
    // The shutdown watcher must never observe a numpad Enter as a main Enter.
    std::array<std::atomic<std::uint64_t>,8> pending_{};
public:
    KeyboardExitState() { for(auto& bits:pending_) bits.store(0); }
    void store(const std::vector<INPUT>& releases) {
        std::array<std::uint64_t,8> bits{};
        for(const auto& event:releases) if(event.ki.wVk<256) {
            const unsigned shift=(event.ki.wVk%32)*2;
            bits[event.ki.wVk/32]|=std::uint64_t(event.ki.dwFlags&KEYEVENTF_EXTENDEDKEY?2:1)<<shift;
        }
        for(size_t i=0;i<bits.size();++i) pending_[i].store(bits[i]);
    }
    std::vector<INPUT> releases() const {
        std::vector<INPUT> result;
        for(size_t i=0;i<pending_.size();++i) {
            auto bits=pending_[i].load();
            for(WORD key=0;key<32;++key) {
                const auto state=(bits>>(key*2))&3;
                if(state) result.push_back(virtualKeyEvent(WORD(i*32+key),true,(state&2)!=0));
            }
        }
        return result;
    }
    void release() const {
        auto events=releases();
        if(!events.empty()) sendDesktopInput(UINT(events.size()),events.data(),sizeof(INPUT));
    }
};

class KeyboardSender {
    KeyboardExitState& exit_;
    std::vector<INPUT> held_;
    std::function<UINT(UINT,INPUT*,int)> send_;
    std::function<bool(unsigned)> physicallyHeld_;
    bool retry_=false,lastSendBlockedByPhysicalInput_=false;
public:
    explicit KeyboardSender(KeyboardExitState& exit,std::function<UINT(UINT,INPUT*,int)> send=sendDesktopInput,
        std::function<bool(unsigned)> physicallyHeld={}):exit_(exit),send_(std::move(send)),physicallyHeld_(std::move(physicallyHeld)) {}
    ~KeyboardSender() { release(); }
    bool holds(WORD code) const { return std::any_of(held_.begin(),held_.end(),[&](const INPUT& event) { return event.ki.wVk==code; }); }
    bool empty() const { return held_.empty(); }
    bool physicalKeyHeld(unsigned code) const { return physicallyHeld_ && physicallyHeld_(code); }
    bool lastSendBlockedByPhysicalInput() const { return lastSendBlockedByPhysicalInput_; }
    bool blockedByPhysicalInput(const std::vector<INPUT>& events) const {
        // Windows has one shared key state. Releasing a latched modifier or
        // typing a down/up pair must not release the user's matching real key.
        return std::any_of(events.begin(),events.end(),[&](const INPUT& event) {
            return event.type==INPUT_KEYBOARD && physicalKeyHeld(event.ki.wVk);
        });
    }
    bool send(std::vector<INPUT> events) {
        lastSendBlockedByPhysicalInput_=false;
        if(events.empty()) return true;
        // Check the complete batch before sending any modifier transitions:
        // dropping only one up could turn Ctrl+C into a different shortcut.
        if(blockedByPhysicalInput(events)) { lastSendBlockedByPhysicalInput_=true; return false; }
        if(retry_ && std::any_of(events.begin(),events.end(),[](const INPUT& event) { return !(event.ki.dwFlags&KEYEVENTF_KEYUP); })) return false;
        auto possible=held_;
        for(const auto& event:events) if(!(event.ki.dwFlags&KEYEVENTF_KEYUP)) possible.push_back(event);
        exit_.store(possible); // Arm before sending, including temporary keys inside a batch.
        UINT sent=std::min(send_(UINT(events.size()),events.data(),sizeof(INPUT)),UINT(events.size()));
        held_=keyboardReleases(events,sent,held_); exit_.store(held_);
        return sent==events.size();
    }
    bool release() {
        auto releases=held_;
        // Sending these ups while the real key is held interrupts its shortcut.
        // Keep deferred keys tracked until their physical release arrives.
        if(physicallyHeld_) releases.erase(std::remove_if(releases.begin(),releases.end(),
            [&](const INPUT& event) { return physicallyHeld_(event.ki.wVk); }),releases.end());
        send(std::move(releases)); retry_=!held_.empty(); return !retry_;
    }
    void retryRelease() { if(retry_) release(); }
};

inline bool physicalKeyboardModifiersHeld(const KeyboardSender& injected) {
    for(int code:{VK_LSHIFT,VK_RSHIFT,VK_LCONTROL,VK_RCONTROL,VK_LMENU,VK_RMENU,VK_LWIN,VK_RWIN})
        if(injected.physicalKeyHeld(unsigned(code)) || ((GetAsyncKeyState(code)&0x8000) && !injected.holds(WORD(code)))) return true;
    return false;
}
