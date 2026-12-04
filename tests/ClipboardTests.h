#pragma once
#include "../src/KeyboardInput.h"

inline void testClipboardShortcuts() {
    using namespace desktop;
    KeyboardLayout layout;
    size_t copies=0,pastes=0;
    for(const auto& key:layout.keys()) {
        if(key.kind!=KeyKind::Copy && key.kind!=KeyKind::Paste) continue;
        copies+=key.kind==KeyKind::Copy; pastes+=key.kind==KeyKind::Paste;
        require(key.box.top>=0 && key.box.bottom<64,"clipboard buttons sit above the typing keys");
        const WORD character=key.kind==KeyKind::Copy?'C':'V';
        for(unsigned state=0;state<64;++state) {
            const KeyboardModifiers mods{bool(state&1),bool(state&2),bool(state&4),bool(state&8),bool(state&16)};
            std::array<bool,256> os{};
            KeyboardExitState exit;
            int clipboardPresses=0;
            KeyboardSender sender(exit,[&](UINT count,INPUT* events,int size) {
                require(size==sizeof(INPUT),"clipboard shortcuts use the regular keyboard input route");
                for(UINT i=0;i<count;++i) {
                    const auto& event=events[i];
                    const bool down=(event.ki.dwFlags&KEYEVENTF_KEYUP)==0;
                    os[event.ki.wVk]=down;
                    if(event.ki.wVk==character && down) {
                        ++clipboardPresses;
                        require(os[VK_LCONTROL] && !os[VK_LSHIFT] && !os[VK_LMENU] && !os[VK_LWIN],
                            "copy and paste use Ctrl alone regardless of latched modifiers or Caps");
                    }
                }
                return count;
            });
            std::vector<INPUT> initial;
            for(auto kind:{KeyKind::Control,KeyKind::Alt,KeyKind::Shift,KeyKind::Win})
                if(mods.selected(kind)) initial.push_back(virtualKeyEvent(modifierCode(kind)));
            require(sender.send(initial),"seed intentional modifier latches through KeyboardSender");
            const auto original=os;
            require(sender.send(keyboardEvents(key,mods,bool(state&32))),"clipboard shortcut is sent through KeyboardSender");
            require(clipboardPresses==1,"one clipboard button press emits exactly one C or V press");
            require(os==original,"clipboard shortcut restores all intentional modifier latches");
            require(sender.holds(VK_LCONTROL)==mods.control && sender.holds(VK_LMENU)==mods.alt &&
                sender.holds(VK_LSHIFT)==mods.shift && sender.holds(VK_LWIN)==mods.win,
                "keyboard sender retains restored modifiers for later input and shutdown cleanup");
            require(sender.release() && exit.releases().empty(),"clipboard shortcut leaves no untracked keys on release");
            require(std::none_of(os.begin(),os.end(),[](bool held) { return held; }),"clipboard cleanup releases every held key");
        }
    }
    require(copies==1 && pastes==1,"keyboard exposes exactly one copy and paste button");
}
