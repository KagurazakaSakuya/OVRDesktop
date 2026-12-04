#pragma once
#include "KeyboardPointers.h"

inline std::vector<INPUT> keyboardKeyDownEvents(const desktop::KeyboardKey& key,const desktop::KeyboardModifiers& mods,bool windowsCaps=false) {
    auto events=keyboardEvents(key,mods,windowsCaps);
    if(key.kind!=desktop::KeyKind::Key) return {};
    // Restore temporary Caps/IME modifier adjustments immediately, but retain
    // the actual key down until its controller trigger is released.
    const auto up=std::find_if(events.begin(),events.end(),[&](const INPUT& event) {
        return event.ki.wVk==key.code && (event.ki.dwFlags&KEYEVENTF_KEYUP);
    });
    if(up!=events.end()) events.erase(up);
    return events;
}
inline std::vector<INPUT> keyboardTapEventsPreservingHeldKeys(const desktop::KeyboardKey& key,const desktop::KeyboardModifiers& mods,
    bool windowsCaps,const std::array<WORD,2>& held) {
    auto events=keyboardEvents(key,mods,windowsCaps);
    // Copy/Paste/Win+Space can tap a key another controller already owns.
    // Keep its up for that controller's eventual release, while still emitting
    // the shortcut down once with its temporary modifier transitions.
    events.erase(std::remove_if(events.begin(),events.end(),[&](const INPUT& event) {
        return (event.ki.dwFlags&KEYEVENTF_KEYUP) && event.ki.wVk && (held[0]==event.ki.wVk || held[1]==event.ki.wVk);
    }),events.end());
    return events;
}

namespace desktop {
inline bool keyboardKeyRepeats(const KeyboardKey& key,const KeyboardModifiers& mods) {
    if(key.kind!=KeyKind::Key || mods.control || mods.alt || mods.win) return false;
    const WORD code=key.code;
    if((code>='A' && code<='Z') || (code>='0' && code<='9') || (code>=VK_NUMPAD0 && code<=VK_DIVIDE)) return true;
    switch(code) {
    case VK_BACK: case VK_DELETE: case VK_TAB: case VK_RETURN: case VK_SPACE:
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
    case VK_OEM_1: case VK_OEM_PLUS: case VK_OEM_COMMA: case VK_OEM_MINUS: case VK_OEM_PERIOD:
    case VK_OEM_2: case VK_OEM_3: case VK_OEM_4: case VK_OEM_5: case VK_OEM_6: case VK_OEM_7: return true;
    default: return false; // Never repeat function, toggle, menu or system actions.
    }
}

// One controller owns one retained key. Two hands holding the same VK share one
// Windows key down, one repeat timer and one final key up. All dispatch is through
// KeyboardSender so physical-key ownership and partial-send repair stay active.
class KeyboardHeldKeys {
    struct Held { KeyboardKey key; double nextRepeat=0; bool repeatable=false; };
    std::array<std::optional<Held>,2> hands_{};
public:
    static constexpr double RepeatDelay=.45,RepeatInterval=.035;
    bool empty() const { return !hands_[0] && !hands_[1]; }
    std::array<WORD,2> codes() const { return {{hands_[0]?hands_[0]->key.code:WORD(0),hands_[1]?hands_[1]->key.code:WORD(0)}}; }
    void forget() { hands_={}; }
    bool press(size_t hand,const KeyboardKey& key,const KeyboardModifiers& mods,bool windowsCaps,double now,KeyboardSender& sender) {
        if(hand>=hands_.size() || key.kind!=KeyKind::Key || !key.code || !std::isfinite(now)) return false;
        if(hands_[hand]) return true;
        const size_t other=1-hand;
        if(hands_[other] && hands_[other]->key.code==key.code) {
            hands_[hand]=hands_[other]; return true;
        }
        if(!sender.send(keyboardKeyDownEvents(key,mods,windowsCaps))) return false;
        hands_[hand]=Held{key,now+RepeatDelay,keyboardKeyRepeats(key,mods)};
        return true;
    }
    bool releaseAll(KeyboardSender& sender) {
        std::vector<INPUT> events;
        for(size_t hand=0;hand<hands_.size();++hand) if(hands_[hand] &&
            (!hand || !hands_[0] || hands_[0]->key.code!=hands_[hand]->key.code))
            events.push_back(virtualKeyEvent(hands_[hand]->key.code,true,hands_[hand]->key.extended));
        forget();
        if(sender.send(std::move(events))) return true;
        sender.release(); return false;
    }
    bool releaseHand(size_t hand,KeyboardSender& sender) {
        if(hand>=hands_.size() || !hands_[hand]) return true;
        const auto key=hands_[hand]->key; hands_[hand].reset();
        if(hands_[1-hand] && hands_[1-hand]->key.code==key.code) return true;
        if(sender.send({virtualKeyEvent(key.code,true,key.extended)})) return true;
        // Defer a physical key overlap, and release every other safe owned key.
        forget(); sender.release(); return false;
    }
    bool releaseInactive(const std::array<KeyboardPointerSample,2>& samples,bool ready,KeyboardSender& sender) {
        for(size_t hand=0;hand<hands_.size();++hand) if(hands_[hand]) {
            const auto& sample=samples[hand];
            const bool valid=ready && sample.trigger.value_or(false) && sample.uv &&
                std::isfinite(sample.uv->x) && std::isfinite(sample.uv->y) &&
                sample.uv->x>=0 && sample.uv->x<1 && sample.uv->y>=0 && sample.uv->y<1;
            if(!valid && !releaseHand(hand,sender)) return false;
        }
        return true;
    }
    bool repeat(const KeyboardModifiers& mods,bool windowsCaps,double now,KeyboardSender& sender) {
        if(!std::isfinite(now)) return true;
        for(size_t hand=0;hand<hands_.size();++hand) if(hands_[hand] &&
            (!hand || !hands_[0] || hands_[0]->key.code!=hands_[hand]->key.code)) {
            auto& held=*hands_[hand];
            if(now<held.nextRepeat) continue;
            // A stalled render frame emits one repeat, never a burst of old taps.
            const WORD code=held.key.code;
            for(auto& same:hands_) if(same && same->key.code==code) same->nextRepeat=now+RepeatInterval;
            if(held.repeatable && keyboardKeyRepeats(held.key,mods) && !sender.send(keyboardKeyDownEvents(held.key,mods,windowsCaps))) return false;
        }
        return true;
    }
};
}
