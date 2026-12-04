#pragma once
#include "../src/InputRouting.h"
#include "../src/KeyboardInput.h"

inline std::vector<INPUT> heldModifierReleases(const desktop::KeyboardModifiers& mods) {
    std::vector<INPUT> result;
    for(auto kind:{desktop::KeyKind::Shift,desktop::KeyKind::Control,desktop::KeyKind::Alt,desktop::KeyKind::Win})
        if(mods.selected(kind)) result.push_back(virtualKeyEvent(desktop::modifierCode(kind),true));
    return result;
}
inline void testCustomKeyboard() {
    using namespace desktop;
    KeyboardLayout layout;
    KeyboardModifiers mods;
    size_t letters=0,numbers=0,wins=0,releases=0,locks=0;
    for(size_t i=0;i<layout.keys().size();++i) {
        const auto& key=layout.keys()[i]; const auto& box=key.box;
        require(box.left>=0 && box.top>=0 && box.right<=KeyboardLayout::Width && box.bottom<=KeyboardLayout::Height,"keyboard keys stay within canvas");
        require(box.right>box.left && box.bottom>box.top,"key has usable area");
        require(layout.hit({float(box.left+box.right)*.5f,float(box.top+box.bottom)*.5f})==int(i),"drawn key center maps to its input");
        require(layout.hit({float(box.right),float(box.top+box.bottom)*.5f})==-1,"key gutter cannot type");
        if(key.code>='A' && key.code<='Z') ++letters;
        if(key.code>='0' && key.code<='9') ++numbers;
        if(key.kind==KeyKind::Win) ++wins;
        if(key.kind==KeyKind::ReleaseAll) ++releases;
        if(key.kind==KeyKind::Lock) {
            ++locks;
            require(box.left>KeyboardLayout::BaseWidth/2 && box.bottom<64,"keyboard lock is in the top-right main header");
        }
        for(size_t j=i+1;j<layout.keys().size();++j) {
            RECT overlap{}; require(!IntersectRect(&overlap,&box,&layout.keys()[j].box),"keyboard hitboxes do not overlap");
        }
        for(unsigned state=0;state<64;++state) {
            mods={bool(state&1),bool(state&2),bool(state&4),bool(state&8),bool(state&16)};
            auto initial=heldModifierReleases(mods);
            auto events=keyboardEvents(key,mods,bool(state&32));
            require((key.kind!=KeyKind::Caps && !keyboardLocalControl(key.kind)) || events.empty(),"local Caps and panel controls inject no keys");
            std::array<int,256> original{};
            for(auto event:initial) original[event.ki.wVk]=1;
            auto held=original;
            for(const auto& event:events) {
                require(event.type==INPUT_KEYBOARD && event.ki.wVk>0 && !(event.ki.dwFlags&KEYEVENTF_UNICODE),"custom keys use Windows keyboard input");
                held[event.ki.wVk]+=(event.ki.dwFlags&KEYEVENTF_KEYUP)?-1:1;
                require(held[event.ki.wVk]>=0 && held[event.ki.wVk]<=1,"never double-press or release an unowned modifier");
            }
            auto expected=original;
            if(WORD code=modifierCode(key.kind)) expected[code]=1-expected[code];
            require(held==expected,"only explicit modifier taps change latched keyboard state");
            for(UINT sent=0;sent<=events.size();++sent) {
                auto repair=keyboardReleases(events,sent,initial);
                held=original;
                for(UINT e=0;e<sent;++e) held[events[e].ki.wVk]+=(events[e].ki.dwFlags&KEYEVENTF_KEYUP)?-1:1;
                for(const auto& event:repair) {
                    require((event.ki.dwFlags&KEYEVENTF_KEYUP)!=0,"partial injection repair sends releases only");
                    --held[event.ki.wVk];
                }
                require(std::all_of(held.begin(),held.end(),[](int value) { return value==0; }),"partial batches release both old locks and newly injected keys");
            }
        }
    }
    require(letters==26 && numbers==10 && wins==1 && releases==1 && locks==1,"full keyboard includes Win, release-all and exactly one panel lock");
    require(layout.hit({2,100})==-1 && layout.hit({100,KeyboardLayout::Height-2.f})==-1 && layout.hit({100,30})==-1,"margins and captions never type");
    KeyboardKey a{{},L"a",L"A",'A'};
    for(bool caps:{false,true}) for(bool shift:{false,true}) for(bool systemCaps:{false,true}) {
        mods={shift,caps,false,false,false}; auto events=keyboardEvents(a,mods,systemCaps);
        bool injectedShift=shift;
        for(const auto& event:events) {
            if(event.ki.wVk==VK_LSHIFT) injectedShift=(event.ki.dwFlags&KEYEVENTF_KEYUP)==0;
            if(event.ki.wVk=='A' && !(event.ki.dwFlags&KEYEVENTF_KEYUP))
                require((injectedShift!=systemCaps)==(shift!=caps),"letter case respects local Caps while preserving real Shift latch");
        }
        require(injectedShift==shift,"temporary Caps correction restores latched Shift");
    }
    KeyboardExitState exit;
    std::array<int,256> os{};
    UINT limit=UINT_MAX;
    int calls=0;
    auto fakeSend=[&](UINT count,INPUT* events,int)->UINT {
        ++calls;
        auto armed=exit.releases();
        for(UINT i=0;i<count;++i) if(!(events[i].ki.dwFlags&KEYEVENTF_KEYUP))
            require(std::any_of(armed.begin(),armed.end(),[&](const INPUT& event) { return event.ki.wVk==events[i].ki.wVk; }),"watchdog is armed before each key-down is sent");
        UINT sent=std::min(limit,count);
        for(UINT i=0;i<sent;++i) os[events[i].ki.wVk]=(events[i].ki.dwFlags&KEYEVENTF_KEYUP)?0:1;
        return sent;
    };
    KeyboardSender sender(exit,fakeSend);
    mods={};
    auto tap=[&](KeyKind kind,WORD code=0) {
        KeyboardKey key{{},L"",L"",code,kind};
        bool ok=sender.send(keyboardEvents(key,mods));
        if(ok) mods.toggle(kind);
        return ok;
    };
    for(auto kind:{KeyKind::Control,KeyKind::Alt,KeyKind::Shift,KeyKind::Win}) {
        WORD code=modifierCode(kind);
        require(tap(kind) && os[code]==1 && mods.selected(kind),"first tap holds modifier in Windows and lights up UI");
        int before=calls; sender.retryRelease();
        require(calls==before && os[code]==1,"idle polling must not release an intentionally latched key");
        require(tap(KeyKind::Key,'A') && tap(KeyKind::Key,'C') && os[code]==1,"ordinary keys preserve modifier for repeated shortcuts");
        require(tap(kind) && os[code]==0 && !mods.selected(kind),"second tap releases modifier in Windows and clears UI");
    }
    tap(KeyKind::Control); tap(KeyKind::Shift); tap(KeyKind::Win);
    require(sender.holds(VK_LCONTROL) && sender.holds(VK_LSHIFT) && sender.holds(VK_LWIN),"multiple modifiers can latch together for keyboard and mouse");
    auto emergency=exit.releases();
    require(emergency.size()==3,"watchdog receives all persistently held modifiers");
    for(const auto& event:emergency) require((event.ki.dwFlags&KEYEVENTF_KEYUP)!=0,"watchdog sends only key-up events");
    tap(KeyKind::Language);
    require(os[VK_LCONTROL] && os[VK_LSHIFT] && os[VK_LWIN],"IME shortcut restores pre-existing modifiers");
    require(sender.release() && sender.empty() && exit.releases().empty(),"close/hide/release-all clears keyboard and watchdog state");
    mods.reset();
    require(std::all_of(os.begin(),os.end(),[](int value) { return value==0; }),"release-all leaves no Windows keys held");
    require(mods.heldLabel().empty(),"released state has no misleading held indicator");
    tap(KeyKind::Control); limit=1;
    require(!tap(KeyKind::Key,'C') && sender.holds('C') && sender.holds(VK_LCONTROL),"partial ordinary-key send records character and latched Ctrl");
    limit=0; require(!sender.release(),"blocked key-up is retained for retry");
    require(exit.releases().size()==2,"watchdog retains pending repairs after a blocked release");
    int beforeBlocked=calls;
    require(!tap(KeyKind::Key,'Z') && calls==beforeBlocked && !os['Z'],"new typing is blocked until failed releases are repaired");
    limit=UINT_MAX; sender.retryRelease();
    require(sender.empty() && exit.releases().empty() && !os['C'] && !os[VK_LCONTROL],"later cleanup releases every remaining key");
    mods.reset(); limit=0;
    require(!tap(KeyKind::Win) && !mods.win && !sender.holds(VK_LWIN),"failed modifier-down cannot light or own Win");
    limit=UINT_MAX;
    {
        KeyboardSender scoped(exit,fakeSend);
        require(scoped.send({virtualKeyEvent(VK_LMENU)}),"scoped sender owns Alt");
    }
    require(!os[VK_LMENU] && exit.releases().empty(),"destruction releases persistent modifiers");
    ClickLatch latch;
    require(latch.update(true,true)==ClickLatch::Edge::None,"opening keyboard with held trigger cannot type");
    latch.update(true,false);
    require(latch.update(true,true)==ClickLatch::Edge::Down,"fresh trigger clicks a key");
    require(latch.update(true,true)==ClickLatch::Edge::None,"holding trigger cannot repeatedly toggle a modifier");
    latch.update(false,true);
    require(latch.update(true,true)==ClickLatch::Edge::None,"re-entering keyboard while held cannot type");
}

inline void testInputRouting() {
    using namespace desktop;
    Transform screen; screen.m[2][3]=-1;
    Transform bar=screen; bar.m[1][3]=-.7f;
    Transform keyboard=screen; keyboard.m[1][3]=-1.2f;
    std::array<InputSurface,3> surfaces{{{screen,1.6f,.9f},{bar,1.6f,.14f},{keyboard,1.6f,.5f,false}}};
    Transform hand;
    require(capturesController(true,hand,surfaces),"visible desktop captures an aimed controller");
    require(!capturesController(false,hand,surfaces),"hidden/dashboard/unavailable input never captures a hand");
    require(!capturesController(true,std::nullopt,surfaces),"tracking loss releases capture");
    hand.m[0][3]=2;
    require(!capturesController(true,hand,surfaces),"leaving desktop restores game input while desktop stays visible");
    hand.m[0][3]=0; hand.m[1][3]=-.7f;
    require(capturesController(true,hand,surfaces),"toolbar is part of interaction surface");
    hand.m[1][3]=-1.2f;
    require(!capturesController(true,hand,surfaces),"closed keyboard has no invisible input surface");
    surfaces[2].visible=true;
    require(capturesController(true,hand,surfaces),"open custom keyboard receives interaction");
    hand.m[1][3]=-2;
    require(!capturesController(true,hand,surfaces),"open keyboard does not globally block game input");
    auto rotationPose=rotation(25,30,75); rotationPose.m[0][3]=2;
    auto rotated=surfaces;
    for(auto& surface:rotated) surface.pose=multiply(rotationPose,surface.pose);
    require(capturesController(true,rotationPose,rotated),"side-lying desktop capture uses rotated geometry");
    for(bool left:{false,true}) for(bool right:{false,true}) {
        auto sets=desktopActionSets(11,12,{101,102},{left,right});
        for(size_t i=0;i<2;++i) for(size_t s=0;s<2;++s) {
            const auto& set=sets[i*2+s];
            require(set.ulActionSet==(s?12u:11u),"grip and desktop action sets remain sampled");
            require(set.ulRestrictedToDevice==101+i,"capture restricted to the corresponding hand");
            require(set.ulSecondaryActionSet==0,"priority cannot spill into the other hand through secondary action set");
            require(set.nPriority==((i?right:left)?vr::k_nActionSetOverlayGlobalPriorityMin:0),"only aimed hand overrides the game's actions");
        }
    }
}
