#pragma once
#include "../src/KeyboardFocus.h"
#include "../src/TouchMouse.h"
#include "../src/KeyboardSession.h"

inline void testKeyboardDesktopVisibility() {
    using namespace desktop;
    KeyboardSession keyboard;
    require(!keyboard.isOpen() && !keyboard.active(),"new session does not open a keyboard automatically");
    keyboard.setAvailable(true);
    require(!keyboard.isOpen() && !keyboard.active(),"showing desktop preserves a previously closed keyboard");
    Transform head=rotation(-12,40,90); head.m[1][3]=1.7f;
    keyboard.openFacing(head);
    require(keyboard.isOpen() && keyboard.active() && keyboard.canGrab(),"explicit keyboard open is visible and interactive");
    auto moved=rotation(25,-70,103); moved.m[0][3]=-.7f; moved.m[1][3]=.9f; moved.m[2][3]=-2.1f;
    keyboard.placement.place(moved,1.85f);
    std::array<InputSurface,3> surfaces{{{Transform{},1,1,false},{Transform{},1,1,false},{moved,1.85f,.57f,true}}};
    Transform rayOffset; rayOffset.m[2][3]=1;
    const auto hand=multiply(moved,rayOffset);
    for(bool locked:{false,true}) {
        keyboard.placement.locked=locked;
        for(int cycle=0;cycle<40;++cycle) {
            require(keyboard.setAvailable(false),"desktop hide transitions to suspended keyboard");
            require(keyboard.isOpen() && !keyboard.active() && !keyboard.canGrab(),"hide preserves intent but disables keyboard interactions");
            require(!keyboard.setAvailable(false),"repeated hidden ticks do not repeat suspension cleanup");
            surfaces[2].visible=keyboard.active();
            require(!capturesController(true,hand,surfaces),"temporarily hidden keyboard does not capture game input");
            require(keyboard.setAvailable(true),"desktop show resumes keyboard");
            require(keyboard.isOpen() && keyboard.active(),"previously open keyboard returns with desktop");
            require(!keyboard.setAvailable(true),"repeated visible ticks do not rearm input or reposition keyboard");
            require(keyboard.placement.width==1.85f && keyboard.placement.locked==locked,"desktop toggling retains keyboard size and lock");
            for(int r=0;r<3;++r) for(int c=0;c<4;++c)
                require(keyboard.placement.pose.m[r][c]==moved.m[r][c],"desktop toggling retains exact keyboard world position and rotation");
            surfaces[2].visible=keyboard.active();
            require(capturesController(true,hand,surfaces),"restored keyboard remains hittable at original location");
            require(keyboard.canGrab()==!locked,"restored keyboard obeys remembered manipulation lock");
        }
    }
    keyboard.close();
    for(int cycle=0;cycle<10;++cycle) {
        keyboard.setAvailable(false); keyboard.setAvailable(true);
        require(!keyboard.isOpen() && !keyboard.active(),"explicitly closed keyboard stays closed across desktop toggles");
    }
    head.m[0][3]=10;
    keyboard.openFacing(head);
    require(keyboard.active(),"explicit reopening still opens keyboard");
    require(keyboard.placement.pose.m[0][3]!=moved.m[0][3],"explicit reopening still summons keyboard to the current user position");
    keyboard.setAvailable(false); keyboard.close(); keyboard.setAvailable(true);
    require(!keyboard.active() && !keyboard.isOpen(),"explicit close during suspension cannot be resurrected by resume");
}

inline void testKeyboardRetargetAndPlacement() {
    using namespace desktop;
    KeyboardFocus focus;
    focus.open(100);
    require(focus.update(100,1).ready,"keyboard can type in initial foreground window");
    auto state=focus.update(200,2);
    require(state.release && !state.ready,"window switch releases sticky keys and disarms the old press");
    state=focus.update(200,2.01);
    require(state.ready && !state.release,"keyboard types in newly selected window without reopening");
    focus.followShortcut(3);
    state=focus.update(300,3.1);
    require(state.ready && !state.release,"Win/Alt shortcuts may change foreground without breaking their held modifiers");
    state=focus.update(400,4);
    require(!state.ready && state.release,"shortcut grace does not allow unrelated switches forever");
    state=focus.update(0,5);
    require(!state.ready && state.release,"missing foreground releases keys and pauses typing");
    require(!focus.update(0,5.1).ready,"missing foreground remains paused");
    focus.update(500,5.2);
    require(focus.update(500,5.21).ready,"typing recovers after a transient foreground gap");
    focus.reset(); focus.open(600);
    require(focus.update(600,6).ready,"reopening binds the new foreground window");

    PanelPlacement keyboard;
    for(float width:{.3f,1.2f,3.f,6.f}) for(float roll:{0.f,90.f,-90.f}) {
        keyboard.width=width;
        Transform head=rotation(-20,73,roll); head.m[0][3]=2; head.m[1][3]=1.7f; head.m[2][3]=-3;
        keyboard.pose=rotation(170,-95,33); keyboard.pose.m[0][3]=20;
        keyboard.faceUser(head);
        require(keyboard.positioned && keyboard.width==width,"opening keyboard preserves chosen size");
        auto local=multiply(inverse(head),keyboard.pose);
        expectNear(local.m[0][3],0,"keyboard opens horizontally centered in current view");
        require(local.m[2][3]<=-1.199f,"even a small keyboard opens at a comfortable distance rather than close to the face");
        const float angle=std::atan2(-local.m[1][3],-local.m[2][3])*180.f/3.14159265358979323846f;
        require(angle>=27 && angle<=29,"keyboard opens centered in the lower view rather than across the central sightline");
        // The taller collapsed layout must also keep its top edge out of the central view.
        Transform topEdge; topEdge.m[1][3]=width*KeyboardLayout::Height/KeyboardLayout::BaseWidth*.5f;
        const auto localTop=multiply(local,topEdge);
        const float topAngle=std::atan2(-localTop.m[1][3],-localTop.m[2][3])*180.f/3.14159265358979323846f;
        require(topAngle>=17 && topAngle<angle,"the whole keyboard stays below the user's central view at every supported size");
        const float distance=std::sqrt(local.m[0][3]*local.m[0][3]+local.m[1][3]*local.m[1][3]+local.m[2][3]*local.m[2][3]);
        for(int r=0;r<3;++r) expectNear(local.m[r][2],-local.m[r][3]/distance,"keyboard front normal points directly toward the user's eyes, including head roll");
        Transform ray; const float norm=distance;
        for(int r=0;r<3;++r) ray.m[r][2]=-local.m[r][3]/norm;
        auto hit=intersect(keyboard.pose,multiply(head,ray),width,width*KeyboardLayout::Height/KeyboardLayout::Width);
        require(hit.has_value(),"front-facing keyboard accepts a ray from the headset position");
        expectNear(hit->x,.5f,"front-facing ray hits horizontal center"); expectNear(hit->y,.5f,"front-facing ray hits vertical center");
        head.m[0][3]+=4; head=multiply(head,rotation(0,100,0)); keyboard.faceUser(head);
        auto reopened=multiply(inverse(head),keyboard.pose);
        for(int r=0;r<3;++r) for(int c=0;c<4;++c)
            expectNear(reopened.m[r][c],local.m[r][c],"reopening follows new head pose rather than old keyboard placement");
    }
}

struct TouchMouseFixture {
    struct Event { char kind; desktop::Vec2 point; };
    std::vector<Event> events;
    desktop::Vec2 cursor{};
    desktop::ClickLatch left;
    bool down=false;
    int failMove=-1,moves=0;
    bool move(desktop::Vec2 point) {
        if(moves++==failMove) return false;
        cursor=point; events.push_back({'M',cursor}); return true;
    }
    void armForFreshPress(bool l,bool) { if(l) left.update(true,false); }
    void buttons(bool eligible,std::optional<bool> l,std::optional<bool>) {
        auto edge=left.update(eligible && l.has_value(),l.value_or(false));
        if(edge==desktop::ClickLatch::Edge::Down) { down=true; events.push_back({'D',cursor}); }
        if(edge==desktop::ClickLatch::Edge::Up && down) { down=false; events.push_back({'U',cursor}); }
    }
    void release() { buttons(false,false,false); }
    bool click() { events.push_back({'C',cursor}); return true; }
    void wheel(int) { events.push_back({'W',cursor}); }
    int count(char kind) const { return int(std::count_if(events.begin(),events.end(),[&](const auto& e){return e.kind==kind;})); }
};

inline void testTouchDragging() {
    using namespace desktop;
    TouchGesture touch; TouchMouseFixture mouse;
    auto step=[&](bool eligible,std::optional<bool> pressed,Vec2 point,float dt=.01f) {
        auto result=touch.update(eligible,pressed,point,dt,12,60,true,500,350);
        require(applyTouchMouse(mouse,result,false),"touch events apply through real dispatch path");
        return result;
    };
    step(true,false,{100,100});
    auto result=step(true,true,{100,100},2);
    require(!result.dragging && !mouse.down,"long frame before press cannot immediately start a drag");
    result=step(true,true,{102,101},.34f);
    require(!result.dragging && !mouse.down,"short hold remains eligible for tap or swipe");
    result=step(true,true,{103,102},.02f);
    require(result.dragStarted && result.dragging && mouse.down,"stationary hold presses real left button for dragging");
    require(mouse.count('D')==1 && mouse.count('W')==0,"drag start sends one down and no wheel");
    auto down=std::find_if(mouse.events.begin(),mouse.events.end(),[](const auto& e){return e.kind=='D';});
    expectNear(down->point.x,100,"drag begins at original target x despite jitter");
    expectNear(down->point.y,100,"drag begins at original target y despite jitter");
    result=step(true,true,{300,400},.4f);
    require(result.dragging && !result.dragStarted && !result.scrolling && result.wheel==0,"drag can move vertically and horizontally without becoming scroll");
    require(mouse.down && mouse.count('D')==1,"drag holds the button instead of repeatedly clicking");
    result=step(true,false,{320,420});
    require(!mouse.down && mouse.count('U')==1 && mouse.count('C')==0,"release drops dragged item with no extra click");
    auto up=std::find_if(mouse.events.begin(),mouse.events.end(),[](const auto& e){return e.kind=='U';});
    expectNear(up->point.x,320,"drop moves to final x before release"); expectNear(up->point.y,420,"drop moves to final y before release");

    step(true,true,{100,100});
    result=step(true,true,{100,70});
    require(result.scrolling && !result.dragging && result.wheel==-36 && !mouse.down,"immediate swipe still scrolls instead of dragging");
    result=step(true,true,{100,70},1);
    require(result.scrolling && !result.dragging,"pausing during scroll never turns into a drag");
    step(true,false,{100,70});
    for(int reason=0;reason<3;++reason) {
        step(true,false,{100,100}); step(true,true,{100,100}); step(true,true,{100,100},.36f);
        require(mouse.down,"cancellation fixture holds a dragged item");
        result=reason==0?step(false,true,{100,100}):reason==1?step(true,std::nullopt,{100,100}):
            (touch.reset(),step(true,true,{100,100}));
        require(!mouse.down && !result.dragging && !result.tap,"focus/tracking/mode loss releases drag without click");
        require(!step(true,true,{150,160},1).dragging,"held trigger after cancellation cannot restart a drag");
    }
    step(true,false,{100,100}); step(true,true,{100,100}); step(true,false,{101,101});
    require(mouse.count('C')==1,"ordinary short tap still produces one click");

    // A cursor injection failure after the drag down must release the held button.
    TouchMouseFixture failing;
    TouchResult start; start.cursor={103,102}; start.wheelTarget={100,100}; start.dragging=start.dragStarted=true;
    failing.failMove=1;
    require(!applyTouchMouse(failing,start,false) && !failing.down,"failed movement after drag start releases button");
    require(failing.count('D')==1 && failing.count('U')==1,"failed drag start balances down/up");
}
