#pragma once
inline void testDetachedPanels() {
    using namespace desktop;
    Transform screen=rotation(14,20,77); screen.m[2][3]=-1.8f;
    float width=1.6f,height=.9f;
    auto full=ToolbarLayout::pose(screen,width,height,false),compact=ToolbarLayout::pose(screen,width,height,true);
    auto rightEdge=[&](const Transform& pose,float w) { Transform offset; offset.m[0][3]=w*.5f; return multiply(pose,offset); };
    auto fullRight=rightEdge(full,width),smallRight=rightEdge(compact,ToolbarLayout::width(width,true));
    for(int i=0;i<3;++i) expectNear(fullRight.m[i][3],smallRight.m[i][3],"collapsed button stays at the same bottom-right position with roll");
    for(int i=0;i<ToolbarLayout::ButtonCount;++i) require(ToolbarLayout::button({float(i*180+90)/ToolbarLayout::Width,.5f},false)==i,"expanded buttons preserve index");
    require(ToolbarLayout::button({.5f,.5f},true)==ToolbarLayout::ToggleIndex,"collapsed surface only hits expand");
    require(ToolbarLayout::button({.001f,.5f},true)==-1,"collapsed margins are not button hits");
    require(ToolbarLayout::button({float(ToolbarLayout::Width-42)/ToolbarLayout::Width,.5f},false)==ToolbarLayout::ToggleIndex,"expanded right corner collapses");
    require(ToolbarLayout::button({float(ToolbarLayout::HudIndex*ToolbarLayout::CellWidth+90)/ToolbarLayout::Width,.5f},false)==ToolbarLayout::HudIndex,"HUD has its own button before collapse");
    require(ToolbarLayout::button({float(ToolbarLayout::ButtonCount*ToolbarLayout::CellWidth)/ToolbarLayout::Width,.5f},false)==-1,"HUD/collapse gap is not clickable");
    Transform desktop; desktop.m[2][3]=-2;
    PanelPlacement keyboard; Transform initial=desktop; initial.m[2][3]=-1;
    keyboard.place(initial,1.2f);
    std::array<InputSurface,3> surfaces{{{desktop,width,height},{full,width,ToolbarLayout::height(width),false},{keyboard.pose,keyboard.width,.4f,true}}};
    require(nearestSurface(Transform{},surfaces).surface==2,"detached keyboard in front prevents desktop click-through");
    surfaces[2].pose.m[2][3]=-3;
    require(nearestSurface(Transform{},surfaces).surface==0,"desktop in front wins depth hit test");
    surfaces[2].pose=keyboard.pose; surfaces[2].visible=false;
    require(nearestSurface(Transform{},surfaces).surface==0,"hidden detached keyboard cannot capture clicks");
    auto originalScreen=desktop;
    Transform offset=keyboard.pose; auto hand=rotation(0,0,60);
    adjustGrab(offset,keyboard.width,{1,1},.05f,.7f,1.f); keyboard.pose=multiply(hand,offset);
    expectNear(keyboard.width,1.235f,"keyboard independently resizes");
    expectNear(keyboard.pose.m[2][3],-1.05f,"keyboard independently moves in depth");
    expectNear(keyboard.pose.m[0][0],.5f,"keyboard independently rolls");
    expectNear(desktop.m[2][3],originalScreen.m[2][3],"keyboard manipulation does not alter desktop pose");
    surfaces[2]={keyboard.pose,keyboard.width,.4f,true};
    std::array<HandAim,2> aims;
    auto left=aims[0].update({0,{.25f,.5f},2},.01f,8,25,1920,width,surfaces);
    auto right=aims[1].update({0,{.75f,.5f},2},.01f,8,25,1920,width,surfaces);
    expectNear(left.uv.x,.25f,"left pointer has its own history"); expectNear(right.uv.x,.75f,"right pointer visible independently of mouse owner");
    left=aims[0].update({0,{.252f,.5f},2},.01f,8,25,1920,width,surfaces);
    expectNear(left.uv.x,.25f,"per-hand small jitter is suppressed");
    right=aims[1].update({2,{.1f,.1f},1},.01f,8,25,1920,width,surfaces);
    expectNear(right.uv.x,.1f,"moving onto detached keyboard resets that hand's filter");
    auto pointer=pointerPose(surfaces[0],{.25f,.75f});
    expectNear(pointer.m[0][3],-.4f,"pointer x matches ray hit"); expectNear(pointer.m[1][3],-.225f,"pointer y matches ray hit");
    require(pointer.m[2][3]>desktop.m[2][3],"pointer renders just in front of the hit surface");

    // Exercise the same guarded grab path used by either controller in main.
    for(float roll:{90.f,-90.f}) {
        PanelPlacement panel; Transform handPose=rotation(20,30,roll);
        Transform grabOffset; grabOffset.m[2][3]=-1.4f;
        panel.place(multiply(handPose,grabOffset),1.2f);
        require(panel.canManipulate(),"new keyboard can be grabbed");
        require(panel.grab(handPose,grabOffset,{1,1},.05f,.8f,1.2f),"unlocked keyboard accepts stick adjustments while grabbing");
        expectNear(panel.width,1.24f,"keyboard right stick increases size");
        expectNear(grabOffset.m[2][3],-1.46f,"keyboard up stick pushes farther along hand aim");
        require(panel.grab(handPose,grabOffset,{-1,-1},.05f,.8f,1.2f),"unlocked keyboard accepts reverse stick adjustments");
        expectNear(panel.width,1.2f,"keyboard left stick decreases size");
        expectNear(grabOffset.m[2][3],-1.4f,"keyboard down stick brings closer");
        panel.locked=true;
        const auto frozen=panel.pose,frozenOffset=grabOffset; const float frozenWidth=panel.width;
        require(!panel.canManipulate(),"locked keyboard cannot begin another grab");
        handPose=rotation(-75,143,roll); handPose.m[0][3]=4;
        require(!panel.grab(handPose,grabOffset,{1,1},.05f,.8f,1.2f),"locking blocks an already-started grab as well");
        require(panel.width==frozenWidth,"locked keyboard cannot resize");
        for(int r=0;r<3;++r) for(int c=0;c<4;++c) {
            require(panel.pose.m[r][c]==frozen.m[r][c],"locked keyboard preserves exact position and rotation");
            require(grabOffset.m[r][c]==frozenOffset.m[r][c],"locked keyboard cannot change grab depth");
        }
        panel.locked=false;
        require(panel.grab(handPose,grabOffset,{1,1},.05f,.8f,1.2f),"unlock restores grip and joystick movement");
        expectNear(panel.width,1.24f,"resizing works again after unlock");
        panel.locked=true; panel.faceUser(Transform{});
        require(panel.locked && panel.positioned,"explicit reopen summons keyboard while retaining manipulation lock");
    }
}
inline void testNotificationInbox() {
    using namespace desktop;
    NotificationInbox inbox;
    inbox.eligible(true,100);
    inbox.snapshot({{1,101,L"App",L"Old at startup"}});
    require(!inbox.take(102),"startup history is never replayed");
    inbox.snapshot({{1,101,L"App",L"Old at startup"},{2,110,L"Chat",L"New body"}});
    auto text=inbox.take(111); require(text && text->app==L"Chat" && text->body==L"New body","new notification preserves app and body");
    inbox.snapshot({{2,110,L"Chat",L"New body"}});
    require(!inbox.take(112),"polling does not repeat a notification");
    inbox.eligible(false,120);
    inbox.snapshot({{3,121,L"Chat",L"Visible desktop"}});
    require(!inbox.take(122),"desktop visible suppresses new notifications");
    inbox.eligible(true,130);
    inbox.snapshot({{3,121,L"Chat",L"Visible desktop"},{4,129,L"Chat",L"Late poll for visible desktop"}});
    require(!inbox.take(132),"opening then hiding cannot replay visible-phase notifications");
    inbox.snapshot({{4,129,L"Chat",L"Old"},{3,140,L"Chat",L"Reused id"}});
    require(inbox.take(141)->body==L"Reused id","reused notification id with new creation time is accepted");
    inbox.snapshot({{5,150,L"Chat",L"Queued"}}); inbox.eligible(false,151); inbox.eligible(true,152);
    require(!inbox.take(153),"showing desktop clears queued VR messages");
    inbox.reset(); inbox.snapshot({{5,150,L"Chat",L"Old history"}});
    require(!inbox.take(160),"permission restoration establishes a new baseline");
    inbox.snapshot({{6,170,L"Chat",L"Stale"}});
    require(!inbox.take(150000171),"stale queued messages expire");
    std::vector<NotificationText> burst;
    for(uint32_t i=10;i<20;++i) burst.push_back({i,1000+i,L"Chat",L"Burst"});
    inbox.snapshot(burst);
    require(inbox.take(1050)->id==19,"a burst immediately delivers the newest message");
    require(!inbox.take(1050),"superseded burst messages never create a five-second backlog");

    inbox.snapshot({{20,1100,L"Chat",L"A"}});
    inbox.snapshot({{20,1100,L"",L""},{21,1101,L"Chat",L"B"}});
    inbox.snapshot({{20,1100,L"",L""},{21,1101,L"",L""},{22,1102,L"Chat",L"C"}});
    text=inbox.take(1103);
    require(text && text->body==L"C","C replaces unread A/B even across separate Windows snapshots");
    require(!inbox.take(1103),"older A/B cannot pop after C");
    inbox.snapshot({{21,1101,L"Chat",L"B"},{22,1102,L"",L""}});
    require(!inbox.take(1104),"already-seen notifications cannot replay from a delayed snapshot");
    // Text may be decoded, but the arrival watermark prevents a late older
    // collection row from taking over the current toast without an Added event.
    inbox.snapshot({{24,1100,L"Chat",L"Late unexplained row"},{22,1102,L"",L""}});
    require(!inbox.take(1104),"older unexplained collection rows cannot replay after C");
    inbox.snapshot({{25,1105,L"Chat",L"After C"},{26,1104,L"Chat",L"Earlier entry"}});
    require(inbox.take(1106)->id==25,"Windows collection ordering cannot select an older item");
}
