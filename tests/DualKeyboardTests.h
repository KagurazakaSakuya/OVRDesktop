#pragma once
#include "../src/KeyboardPointers.h"
#include "../src/KeyboardGeometry.h"
#include "KeyboardHeldKeysTests.h"

inline void testDualKeyboardInput() {
    using namespace desktop;
    KeyboardLayout layout;
    auto find=[&](KeyKind kind,WORD code=0,bool last=false) {
        int result=-1;
        for(size_t i=0;i<layout.keys().size();++i) if(layout.keys()[i].kind==kind && (!code || layout.keys()[i].code==code)) {
            result=int(i); if(!last) break;
        }
        require(result>=0,"dual keyboard fixture key exists"); return result;
    };
    const int a=find(KeyKind::Key,'A'),b=find(KeyKind::Key,'B'),c=find(KeyKind::Key,'C');
    auto sample=[&](int index,std::optional<bool> trigger) {
        const auto& box=layout.keys()[size_t(index)].box;
        return KeyboardPointerSample{Vec2{float(box.left+box.right)/(2*layout.width()),
            float(box.top+box.bottom)/(2*KeyboardLayout::Height)},trigger};
    };
    auto both=[&](int left,std::optional<bool> lp,int right,std::optional<bool> rp) {
        return std::array<KeyboardPointerSample,2>{{sample(left,lp),sample(right,rp)}};
    };
    auto noPress=[&](const KeyboardPointerFrame& frame,const char* message) {
        require(frame.pressed[0]==-1 && frame.pressed[1]==-1,message);
    };
    KeyboardPointers pointers;
    noPress(pointers.update(layout,both(a,true,b,true),true,true),"opening keyboard with both triggers held does not type");
    auto frame=pointers.update(layout,both(a,false,b,false),true,true);
    require(frame.hover[0]==a && frame.hover[1]==b,"both controllers retain their own hovered keys");
    frame=pointers.update(layout,both(a,true,b,true),true,true);
    require(frame.pressed[0]==a && frame.pressed[1]==b,"same-frame left and right presses both type");
    noPress(pointers.update(layout,both(c,true,b,true),true,true),"moving one held trigger onto another key never repeats");
    noPress(pointers.update(layout,both(c,true,b,false),true,true),"releasing right trigger does not retrigger left");
    frame=pointers.update(layout,both(c,true,b,true),true,true);
    require(frame.pressed[0]==-1 && frame.pressed[1]==b,"right can type again while left stays held");
    pointers.update(layout,both(c,false,b,true),true,true);
    frame=pointers.update(layout,both(c,true,b,true),true,true);
    require(frame.pressed[0]==c && frame.pressed[1]==-1,"left can type again while right stays held");

    auto missing=both(a,true,b,false); missing[0].uv.reset();
    noPress(pointers.update(layout,missing,true,true),"lost left ray cancels only its press history");
    frame=pointers.update(layout,both(a,true,b,true),true,true);
    require(frame.pressed[0]==-1 && frame.pressed[1]==b,"left ray return while held is blocked but right still types");
    pointers.update(layout,both(a,false,b,true),true,true);
    frame=pointers.update(layout,both(a,true,b,true),true,true);
    require(frame.pressed[0]==a && frame.pressed[1]==-1,"left ray re-arms after an observed release");
    noPress(pointers.update(layout,both(a,std::nullopt,b,true),true,true),"unknown trigger cancels its channel without typing");
    noPress(pointers.update(layout,both(a,true,b,true),true,true),"unknown-trigger recovery requires release");
    pointers.update(layout,both(a,false,b,false),true,true);
    missing=both(a,true,b,false); missing[0].uv=Vec2{0,0};
    noPress(pointers.update(layout,missing,true,true),"pressing the keyboard margin cannot type");
    noPress(pointers.update(layout,both(a,true,b,false),true,true),"margin-to-key motion while held cannot type");

    pointers.update(layout,both(a,false,b,false),true,true);
    noPress(pointers.update(layout,both(a,true,b,true),true,false),"physical input priority blocks both keyboard channels");
    noPress(pointers.update(layout,both(a,true,b,true),true,true),"unpausing cannot replay either held press");
    pointers.update(layout,both(a,false,b,false),true,true);
    pointers.reset();
    noPress(pointers.update(layout,both(a,true,b,true),true,true),"global focus or panel reset disarms both channels");
    pointers.update(layout,both(a,false,b,false),true,true);
    noPress(pointers.update(layout,both(a,true,b,true),false,true),"hidden keyboard cannot type from either hand");
    noPress(pointers.update(layout,both(a,true,b,true),true,true),"showing keyboard cannot replay hidden presses");

    // Dispatch actual keyboard event batches through a fake sender. No test
    // sends input to the user's desktop or requires SteamVR.
    KeyboardExitState exit;
    std::vector<INPUT> injected;
    KeyboardSender sender(exit,[&](UINT count,INPUT* events,int) {
        injected.insert(injected.end(),events,events+count); return count;
    });
    KeyboardModifiers mods;
    auto dispatch=[&](std::array<int,2> pressed) {
        for(int index:keyboardPressOrder(layout,pressed)) if(index>=0) {
            const auto& key=layout.keys()[size_t(index)];
            if(key.kind==KeyKind::Caps) mods.toggle(key.kind);
            else { require(sender.send(keyboardEvents(key,mods,false)),"dual keyboard event batch succeeds"); mods.toggle(key.kind); }
        }
    };
    pointers.update(layout,both(a,false,b,false),true,true);
    frame=pointers.update(layout,both(a,true,b,true),true,true);
    dispatch(frame.pressed);
    require(injected.size()==4 && injected[0].ki.wVk=='A' && !(injected[0].ki.dwFlags&KEYEVENTF_KEYUP) &&
        injected[1].ki.wVk=='A' && (injected[1].ki.dwFlags&KEYEVENTF_KEYUP) && injected[2].ki.wVk=='B' &&
        injected[3].ki.wVk=='B' && (injected[3].ki.dwFlags&KEYEVENTF_KEYUP),"two hands emit two complete Windows key taps");
    require(sender.empty() && exit.releases().empty(),"dual ordinary taps leave no held Windows keys");
    injected.clear(); dispatch({{a,a}});
    require(injected.size()==4 && injected[0].ki.wVk=='A' && injected[2].ki.wVk=='A',"same ordinary key from both hands remains two taps");

    for(auto kind:{KeyKind::Shift,KeyKind::Control,KeyKind::Alt,KeyKind::Win,KeyKind::Caps}) {
        const int modifier=find(kind);
        for(bool modifierOnLeft:{true,false}) {
            sender.release(); mods.reset(); injected.clear();
            const auto order=keyboardPressOrder(layout,modifierOnLeft?std::array<int,2>{{modifier,a}}:std::array<int,2>{{a,modifier}});
            require(order[0]==modifier && order[1]==a,"same-frame modifier is processed first for either hand");
            dispatch(order);
            require(mods.selected(kind),"shared modifier remains selected after opposite hand types");
            auto typed=std::find_if(injected.begin(),injected.end(),[](const INPUT& event) { return event.ki.wVk=='A' && !(event.ki.dwFlags&KEYEVENTF_KEYUP); });
            require(typed!=injected.end(),"opposite hand letter is still injected with a shared modifier");
            const WORD code=kind==KeyKind::Caps?VK_LSHIFT:modifierCode(kind);
            auto modifierDown=std::find_if(injected.begin(),typed,[&](const INPUT& event) { return event.ki.wVk==code && !(event.ki.dwFlags&KEYEVENTF_KEYUP); });
            require(modifierDown!=typed,"shared modifier down precedes opposite hand letter");
            require(sender.release() && sender.empty() && exit.releases().empty(),"shared modifier cleanup balances dual input");
        }
        const auto order=keyboardPressOrder(layout,{{modifier,modifier}});
        require(order[0]==modifier && order[1]==-1,"simultaneous same sticky modifier toggles once");
    }
    const int shift=find(KeyKind::Shift),otherShift=find(KeyKind::Shift,0,true),caps=find(KeyKind::Caps),lock=find(KeyKind::Lock);
    require(shift!=otherShift && keyboardPressOrder(layout,{{shift,otherShift}})[1]==-1,"two distinct Shift buttons share one toggle");
    require(keyboardPressOrder(layout,{{caps,caps}})[1]==-1 && keyboardPressOrder(layout,{{lock,lock}})[1]==-1,
        "simultaneous Caps and Lock duplicates each toggle once");
    const int close=find(KeyKind::Close),release=find(KeyKind::ReleaseAll);
    for(bool localOnLeft:{true,false}) for(int local:{close,release}) {
        const auto order=keyboardPressOrder(layout,localOnLeft?std::array<int,2>{{local,a}}:std::array<int,2>{{a,local}});
        require(order[0]==local && order[1]==-1,"Close or Release All suppresses the other hand's same-frame typing");
    }
    require(keyboardPressOrder(layout,{{release,close}})[0]==close,"Close takes precedence over Release All");
    pointers.reset(); pointers.update(layout,both(close,false,a,false),true,false);
    frame=pointers.update(layout,both(close,true,a,true),true,false);
    require(frame.pressed[0]==close && frame.pressed[1]==-1,"local Close stays available while desktop input is paused");
    pointers.reset(); pointers.update(layout,both(a,false,release,false),true,false);
    frame=pointers.update(layout,both(a,true,release,true),true,false);
    require(frame.pressed[0]==-1 && frame.pressed[1]==release,"local release stays available from the other hand while paused");
    pointers.reset();
    noPress(pointers.update(layout,both(a,true,b,true),true,true),"local cancel reset cannot replay the other held trigger");

    // Invalid rays are independently rejected, without poisoning the healthy
    // hand. Alternating cancellation keeps this symmetrical over many frames.
    for(int round=0;round<64;++round) {
        pointers.reset(); pointers.update(layout,both(a,false,b,false),true,true);
        auto samples=both(a,true,b,true); samples[size_t(round%2)].uv=Vec2{NAN,INFINITY};
        frame=pointers.update(layout,samples,true,true);
        require(frame.pressed[size_t(round%2)]==-1 && frame.pressed[size_t(1-round%2)]>=0,
            "non-finite UV blocks only its own controller");
    }
    require(keyboardPressOrder(layout,{{100000,-3}})==std::array<int,2>{{-1,-1}},"invalid press indexes are rejected safely");

    for(WORD code:{WORD(VK_ESCAPE),WORD(VK_TAB),WORD(VK_INSERT),WORD(VK_DELETE),WORD(VK_HOME),WORD(VK_END),WORD(VK_PRIOR),WORD(VK_NEXT),
                  WORD(VK_LEFT),WORD(VK_RIGHT),WORD(VK_UP),WORD(VK_DOWN),WORD(VK_SNAPSHOT),WORD(VK_SCROLL),WORD(VK_PAUSE),WORD(VK_APPS)}) {
        const auto& key=layout.keys()[size_t(find(KeyKind::Key,code))];
        const auto events=keyboardEvents(key,KeyboardModifiers{});
        require(events.size()==2 && events[0].ki.wVk==code && !(events[0].ki.dwFlags&KEYEVENTF_KEYUP) &&
            events[1].ki.wVk==code && (events[1].ki.dwFlags&KEYEVENTF_KEYUP),"full PC navigation and system key sends one balanced tap");
    }
    for(WORD code=VK_F1;code<=VK_F12;++code)
        require(layout.keys()[size_t(find(KeyKind::Key,code))].box.top<KeyboardLayout::KeysTop,"all twelve function keys have an always-visible row");
    for(WORD code:{WORD(VK_HOME),WORD(VK_END),WORD(VK_INSERT),WORD(VK_PRIOR),WORD(VK_NEXT),WORD(VK_APPS)}) {
        const auto events=keyboardEvents(layout.keys()[size_t(find(KeyKind::Key,code))],KeyboardModifiers{});
        require(events.size()==2 && (events[0].ki.dwFlags&KEYEVENTF_EXTENDEDKEY) && (events[1].ki.dwFlags&KEYEVENTF_EXTENDEDKEY),
            "navigation and right-side system keys retain their extended-key identity");
    }
    const auto enterEvents=keyboardEvents(layout.keys()[size_t(find(KeyKind::Key,VK_RETURN))],KeyboardModifiers{});
    require(enterEvents.size()==2 && !(enterEvents[0].ki.dwFlags&KEYEVENTF_EXTENDEDKEY) &&
        !(enterEvents[1].ki.dwFlags&KEYEVENTF_EXTENDEDKEY),"main Enter sends a balanced ordinary Enter tap");
    const auto homeEvents=keyboardEvents(layout.keys()[size_t(find(KeyKind::Key,VK_HOME))],KeyboardModifiers{});
    exit.store({homeEvents[0]});
    require(exit.releases().size()==1 && (exit.releases()[0].ki.dwFlags&KEYEVENTF_EXTENDEDKEY) &&
        (exit.releases()[0].ki.dwFlags&KEYEVENTF_KEYUP),"shutdown watchdog can correctly release a partially sent extended Home key");
    exit.store({});

    const int expand=find(KeyKind::Expand),smaller=find(KeyKind::Smaller),larger=find(KeyKind::Larger);
    for(int local:{expand,smaller,larger}) {
        require(keyboardEvents(layout.keys()[size_t(local)],KeyboardModifiers{}).empty(),"size and function-area controls never send desktop input");
        for(bool controlLeft:{true,false}) {
            const auto order=keyboardPressOrder(layout,controlLeft?std::array<int,2>{{local,a}}:std::array<int,2>{{a,local}});
            require(order[0]==local && order[1]==-1,"geometry change suppresses the other hand's simultaneous old-layout key");
        }
        require(keyboardPressOrder(layout,{{local,local}})[1]==-1,"two hands clicking one geometry control act only once");
        pointers.reset(); pointers.update(layout,both(local,false,a,false),true,false);
        frame=pointers.update(layout,both(local,true,a,true),true,false);
        require(frame.pressed[0]==local && frame.pressed[1]==-1,"local size and function controls remain available without a desktop typing target");
    }
    layout.setExpanded(false);
    const auto& home=layout.keys()[size_t(find(KeyKind::Key,VK_HOME))].box;
    require(layout.width()==KeyboardLayout::BaseWidth && layout.hit({float(home.left+home.right)/2,float(home.top+home.bottom)/2})==-1,
        "collapsed function area cannot intercept a ray or type hidden navigation keys");
    pointers.reset(); pointers.update(layout,both(a,false,b,false),true,true);
    frame=pointers.update(layout,both(a,true,b,true),true,true);
    require(frame.pressed[0]==a && frame.pressed[1]==b,"both hands use the cropped keyboard's current UV width");
    require(layout.visible(layout.keys()[size_t(find(KeyKind::Key,VK_F12))]) && layout.visible(layout.keys()[size_t(expand)]),
        "function row and expansion button stay usable after collapse");
    layout.setExpanded(true); pointers.reset();
    noPress(pointers.update(layout,both(a,true,b,true),true,true),"resizing or expanding cannot replay either held trigger after geometry reset");

    for(float roll:{0.f,73.f,-91.f}) {
        KeyboardLayout geometryLayout;
        PanelPlacement panel; Transform pose=rotation(25,-16,roll); pose.m[0][3]=.4f; pose.m[2][3]=-1.2f;
        panel.place(pose,1.2f*KeyboardLayout::Width/KeyboardLayout::BaseWidth);
        const auto originalPose=panel.pose; const float originalWidth=panel.width;
        const float originalHeight=keyboardHeight(panel.width,geometryLayout);
        auto pointAtLeft=[](const PanelPlacement& p) { Transform local; local.m[0][3]=-p.width*.5f; return multiply(p.pose,local); };
        const auto originalLeft=pointAtLeft(panel);
        require(setKeyboardExpanded(panel,geometryLayout,false),"unlocked keyboard can collapse its right function area");
        expectNear(panel.width,1.2f,"collapse retains main keyboard's physical width");
        expectNear(keyboardHeight(panel.width,geometryLayout),originalHeight,"collapse retains keyboard physical height and main key sizes");
        const auto collapsedLeft=pointAtLeft(panel);
        for(int r=0;r<3;++r) expectNear(collapsedLeft.m[r][3],originalLeft.m[r][3],"collapse retains left edge under arbitrary keyboard rotation");
        require(setKeyboardExpanded(panel,geometryLayout,true),"right function area expands again");
        expectNear(panel.width,originalWidth,"expansion restores total width without compressing the main keys");
        for(int r=0;r<3;++r) expectNear(panel.pose.m[r][3],originalPose.m[r][3],"expand-collapse round trip preserves the full panel center");
        require(resizeKeyboard(panel,true),"plus button enlarges keyboard"); expectNear(panel.width,originalWidth*1.1f,"one plus tap changes size by ten percent");
        require(resizeKeyboard(panel,false),"minus button shrinks keyboard"); expectNear(panel.width,originalWidth,"paired size taps are reversible");
        panel.locked=true;
        const float lockedWidth=panel.width;
        require(!resizeKeyboard(panel,true) && !resizeKeyboard(panel,false) && !setKeyboardExpanded(panel,geometryLayout,false),
            "locked keyboard rejects both resize buttons and function-area geometry changes");
        require(geometryLayout.expanded() && panel.width==lockedWidth,"locked keyboard keeps its exact size and expanded choice");
        panel.locked=false; panel.width=.3f;
        require(!resizeKeyboard(panel,false),"keyboard cannot shrink below a usable width");
        panel.width=6.f;
        require(!resizeKeyboard(panel,true),"keyboard cannot enlarge beyond the normal maximum");
        require(resizeKeyboard(panel,false),"oversized keyboard can always move back toward a usable size");
    }
    testKeyboardHeldKeys();
}
