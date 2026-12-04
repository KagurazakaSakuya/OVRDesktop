#pragma once
#include "../src/KeyboardHeldKeys.h"

inline void testKeyboardHeldKeys() {
    using namespace desktop;
    KeyboardLayout layout;
    auto key=[&](WORD code,bool extended=false) {
        for(const auto& candidate:layout.keys()) if(candidate.kind==KeyKind::Key && candidate.code==code && candidate.extended==extended) return candidate;
        throw std::runtime_error("held-key fixture key missing");
    };
    auto special=[&](KeyKind kind) {
        for(const auto& candidate:layout.keys()) if(candidate.kind==kind) return candidate;
        throw std::runtime_error("held-key fixture control missing");
    };
    KeyboardExitState exit;
    std::vector<INPUT> injected;
    std::array<bool,256> down{},physical{};
    UINT sendLimit=UINT_MAX;
    KeyboardSender sender(exit,[&](UINT count,INPUT* events,int) {
        const UINT sent=std::min(count,sendLimit);
        for(UINT i=0;i<sent;++i) {
            injected.push_back(events[i]);
            if(events[i].ki.dwFlags&KEYEVENTF_KEYUP) require(down[events[i].ki.wVk],"held keyboard releases only a key it owns");
            down[events[i].ki.wVk]=(events[i].ki.dwFlags&KEYEVENTF_KEYUP)==0;
        }
        return sent;
    },[&](unsigned code) { return code<physical.size() && physical[code]; });
    KeyboardHeldKeys held;
    KeyboardModifiers mods;
    auto reset=[&] {
        physical={}; sendLimit=UINT_MAX; held.forget(); require(sender.release(),"held-key fixture cleanup succeeds");
        injected.clear(); mods.reset(); require(sender.empty() && exit.releases().empty(),"held-key cleanup leaves no pending inputs");
    };
    auto samples=[](bool left,bool right) {
        return std::array<KeyboardPointerSample,2>{{{Vec2{.3f,.5f},left},{Vec2{.7f,.5f},right}}};
    };

    require(held.press(0,key(VK_BACK),mods,false,0,sender),"Backspace trigger sends real down");
    require(injected.size()==1 && injected[0].ki.wVk==VK_BACK && !(injected[0].ki.dwFlags&KEYEVENTF_KEYUP) &&
        down[VK_BACK] && sender.holds(VK_BACK),"Backspace remains owned and physically down after the initial press");
    held.repeat(mods,false,.449,sender); require(injected.size()==1,"held Backspace respects initial repeat delay");
    held.repeat(mods,false,.45,sender); require(injected.size()==2 && !(injected.back().ki.dwFlags&KEYEVENTF_KEYUP),"Backspace repeats as another down while staying held");
    held.repeat(mods,false,.46,sender); require(injected.size()==2,"Backspace repeat interval throttles fast frames");
    held.repeat(mods,false,1.5,sender); require(injected.size()==3,"a stalled frame emits one repeat without replaying backlog");
    require(held.releaseInactive(samples(false,false),true,sender),"trigger release releases Backspace");
    require(held.empty() && injected.size()==4 && (injected.back().ki.dwFlags&KEYEVENTF_KEYUP) && !down[VK_BACK] && sender.empty(),
        "Backspace has one final up and no sticky held input");
    const auto releasedCount=injected.size(); held.repeat(mods,false,10,sender);
    require(injected.size()==releasedCount,"released keys cannot continue repeating");

    reset();
    require(held.press(0,key('A'),mods,false,0,sender) && held.press(1,key('A'),mods,false,.3,sender),"both controllers can own the same held A");
    require(injected.size()==1,"two hands sharing A emit one initial down");
    held.repeat(mods,false,.45,sender); require(injected.size()==2,"same-key hands share one repeat timer");
    require(held.releaseHand(0,sender) && injected.size()==2 && down['A'],"first hand release cannot release the other hand's A");
    held.repeat(mods,false,.486,sender); require(injected.size()==3,"remaining hand retains the same repeat cadence");
    require(held.releaseHand(1,sender) && injected.size()==4 && !down['A'],"last hand releases shared A exactly once");

    reset();
    held.press(0,key('A'),mods,false,0,sender); held.press(1,key('B'),mods,false,0,sender);
    require(held.releaseHand(0,sender) && !down['A'] && down['B'],"independent hand release preserves another held key");
    require(held.releaseAll(sender) && !down['B'] && sender.empty(),"panel reset releases both independently owned keys");
    reset();
    held.press(0,key(VK_HOME),mods,false,0,sender); held.press(1,key(VK_HOME),mods,false,0,sender);
    require(injected.size()==1 && (injected[0].ki.dwFlags&KEYEVENTF_EXTENDEDKEY),"two hands share an extended Home key's first down");
    held.releaseHand(0,sender); require(injected.size()==1 && down[VK_HOME],"first Home hand release cannot release the other hand's Home");
    held.releaseHand(1,sender);
    require(injected.size()==2 && (injected.back().ki.dwFlags&KEYEVENTF_KEYUP) && (injected.back().ki.dwFlags&KEYEVENTF_EXTENDEDKEY),
        "final Home release preserves its extended key identity");

    for(WORD code:{WORD(VK_SCROLL),WORD(VK_PAUSE),WORD(VK_SNAPSHOT),WORD(VK_APPS),WORD(VK_F1),WORD(VK_F12),WORD(VK_ESCAPE),WORD(VK_INSERT)}) {
        reset(); held.press(0,key(code),mods,false,0,sender); const auto initial=injected.size();
        held.repeat(mods,false,1,sender); held.repeat(mods,false,2,sender);
        require(injected.size()==initial,"held toggles, menus, function and system actions never repeat");
        held.releaseAll(sender);
    }
    for(auto kind:{KeyKind::Control,KeyKind::Alt,KeyKind::Win}) {
        reset(); mods.toggle(kind); sender.send({virtualKeyEvent(modifierCode(kind))});
        held.press(0,key('A'),mods,false,0,sender); const auto initial=injected.size();
        held.repeat(mods,false,1,sender);
        require(injected.size()==initial,"keyboard shortcuts hold their ordinary key without repeated hotkeys");
        held.releaseAll(sender); require(sender.holds(modifierCode(kind)),"releasing a shortcut key preserves its sticky modifier");
    }
    reset(); held.press(0,key('A'),mods,false,0,sender);
    mods.control=true; sender.send({virtualKeyEvent(VK_LCONTROL)}); const auto withControl=injected.size();
    held.repeat(mods,false,1,sender);
    require(injected.size()==withControl,"adding Ctrl after a plain A press never repeats Ctrl+A");
    mods.control=false; sender.send({virtualKeyEvent(VK_LCONTROL,true)});
    held.repeat(mods,false,1.1,sender); require(injected.back().ki.wVk=='A' && !(injected.back().ki.dwFlags&KEYEVENTF_KEYUP),"removing Ctrl permits plain text repetition again");

    for(bool localCaps:{false,true}) for(bool localShift:{false,true}) for(bool windowsCaps:{false,true}) {
        reset(); mods.caps=localCaps; mods.shift=localShift;
        if(localShift) sender.send({virtualKeyEvent(VK_LSHIFT)});
        held.press(0,key('A'),mods,windowsCaps,0,sender);
        require(down['A'] && down[VK_LSHIFT]==localShift,"held letter restores temporary Caps correction while keeping the letter down");
        held.repeat(mods,windowsCaps,1,sender);
        require(down['A'] && down[VK_LSHIFT]==localShift,"repeated letter re-applies case without changing sticky Shift");
        held.releaseAll(sender); require(!down['A'] && down[VK_LSHIFT]==localShift,"held letter release leaves sticky Shift state intact");
    }

    for(auto combination:{std::pair{KeyKind::Copy,WORD('C')},std::pair{KeyKind::Paste,WORD('V')},std::pair{KeyKind::Language,WORD(VK_SPACE)}}) {
        reset(); held.press(0,key(combination.second),mods,false,0,sender);
        const auto events=keyboardTapEventsPreservingHeldKeys(special(combination.first),mods,false,held.codes());
        require(sender.send(events) && down[combination.second],"clipboard and language shortcuts cannot release another controller's held key");
        require(std::none_of(events.begin(),events.end(),[&](const INPUT& event) {
            return event.ki.wVk==combination.second && (event.ki.dwFlags&KEYEVENTF_KEYUP);
        }),"shortcut event batch leaves the held target's up for its final trigger release");
        held.releaseHand(0,sender); require(sender.empty() && !down[combination.second],"shortcut overlap still has one final balanced release");
    }

    for(int reason=0;reason<5;++reason) {
        reset(); held.press(0,key(VK_BACK),mods,false,0,sender); auto state=samples(true,false); bool ready=true;
        if(reason==0) state[0].trigger=false;
        else if(reason==1) state[0].trigger.reset();
        else if(reason==2) state[0].uv.reset();
        else if(reason==3) state[0].uv=Vec2{NAN,INFINITY};
        else ready=false;
        require(held.releaseInactive(state,ready,sender) && held.empty() && sender.empty(),"release, missing input, lost ray or lost focus cancels real held keys");
    }
    reset(); held.press(0,key(VK_BACK),mods,false,0,sender);
    auto state=samples(true,false); state[0].uv=Vec2{.8f,.6f};
    require(held.releaseInactive(state,true,sender) && down[VK_BACK],"moving held trigger onto another keyboard location keeps its original key");
    held.press(0,key('B'),mods,false,.1,sender);
    require(down[VK_BACK] && !down['B'],"a held hand cannot switch to a new key before release");
    state[0].uv.reset(); held.releaseInactive(state,true,sender);
    KeyboardPointers pointers; const auto& aBox=key('A').box;
    const Vec2 aUv{float(aBox.left+aBox.right)/(2*layout.width()),float(aBox.top+aBox.bottom)/(2*KeyboardLayout::Height)};
    auto aim=std::array<KeyboardPointerSample,2>{{{aUv,false},{std::nullopt,false}}};
    pointers.update(layout,aim,true,true); aim[0].trigger=true; pointers.update(layout,aim,true,true);
    aim[0].uv.reset(); pointers.update(layout,aim,true,true); aim[0].uv=aUv;
    require(pointers.update(layout,aim,true,true).pressed[0]==-1,"lost ray recovery with a held trigger cannot re-press or resume the old key");

    reset(); held.press(0,key(VK_BACK),mods,false,0,sender); physical[VK_BACK]=true;
    require(!held.releaseInactive(samples(false,false),true,sender) && held.empty() && sender.holds(VK_BACK),
        "real keyboard overlap defers the injected key's up while forgetting controller repeat ownership");
    const auto whilePhysical=injected.size(); held.repeat(mods,false,2,sender);
    require(injected.size()==whilePhysical,"deferred physical overlap cannot generate stale controller repeats");
    physical[VK_BACK]=false; sender.retryRelease(); require(sender.empty() && !down[VK_BACK],"physical release permits the deferred key up");

    reset(); mods.caps=true; sendLimit=2;
    require(!held.press(0,key('A'),mods,false,0,sender),"partially sent case-corrected held press reports failure");
    sendLimit=UINT_MAX; held.forget(); sender.release();
    require(sender.empty() && exit.releases().empty() && !down['A'] && !down[VK_LSHIFT],"failed held press cleanup releases temporary modifiers and ordinary keys");
    reset(); held.press(0,key(VK_BACK),mods,false,0,sender); held.forget(); sender.release();
    require(sender.empty() && exit.releases().empty(),"close, hide and shutdown release every retained ordinary down");
}
