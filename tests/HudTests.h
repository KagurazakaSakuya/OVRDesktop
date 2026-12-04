#pragma once
#include "../src/HudAttachment.h"

inline void testHudAttachment() {
    using namespace desktop;
    auto samePose=[](const Transform& a,const Transform& b,const char* message) {
        for(int row=0;row<3;++row) for(int column=0;column<4;++column) expectNear(a.m[row][column],b.m[row][column],message);
    };
    HudAttachment hud;
    require(!hud.relativePose(),"disabled HUD has no compositor anchor");
    Transform head=rotation(12,24,80); head.m[0][3]=1.2f; head.m[1][3]=1.7f; head.m[2][3]=-.3f;
    Transform screen=rotation(-20,35,105); screen.m[0][3]=.2f; screen.m[1][3]=1.1f; screen.m[2][3]=-1.8f;
    auto original=screen;
    hud.update(head,screen);
    samePose(screen,original,"disabled HUD leaves screen world-fixed");
    hud.setEnabled(true); hud.update(head,screen);
    require(hud.relativePose().has_value(),"HUD exposes its initialized compositor anchor");
    const auto initialRelative=*hud.relativePose();
    samePose(screen,original,"enabling HUD at a rolled side placement must not jump or recenter");
    head.m[0][3]+=.7f; head.m[1][3]-=.2f; head.m[2][3]+=1.3f;
    hud.update(head,screen);
    for(int r=0;r<3;++r) for(int c=0;c<4;++c)
        require(hud.relativePose()->m[r][c]==initialRelative.m[r][c],"head motion retains exact cached relative placement");
    auto translated=original; translated.m[0][3]+=.7f; translated.m[1][3]-=.2f; translated.m[2][3]+=1.3f;
    samePose(screen,translated,"HUD preserves orientation and moves by exactly the head translation");
    hud.update(std::nullopt,screen);
    samePose(screen,translated,"tracking loss cannot reset the HUD placement");
    head.m[0][3]+=.4f; translated.m[0][3]+=.4f; hud.update(head,screen);
    samePose(screen,translated,"tracking recovery resumes the saved head-relative placement");
    hud.setEnabled(false); head.m[1][3]+=2; hud.update(head,screen);
    require(!hud.relativePose(),"disabling HUD clears relative compositor placement");
    samePose(screen,translated,"disabling HUD freezes the last world position without recentering");

    head=Transform{}; screen=rotation(0,0,30); screen.m[0][3]=.5f; screen.m[1][3]=.2f; screen.m[2][3]=-1.4f;
    Transform rayOffset; rayOffset.m[2][3]=.6f;
    auto rayInHead=multiply(screen,rayOffset);
    hud.setEnabled(true); hud.anchor(head,screen);
    head=rotation(0,90,0); hud.update(head,screen);
    expectNear(screen.m[0][3],-1.4f,"head yaw carries the off-center screen around the head");
    expectNear(screen.m[1][3],.2f,"yaw retains screen height");
    expectNear(screen.m[2][3],-.5f,"yaw retains original lateral offset in head space");
    expectNear(screen.m[0][0],0,"screen rotation follows head yaw");
    expectNear(screen.m[1][0],.5f,"screen's existing roll is retained");
    expectNear(screen.m[2][0],-std::sqrt(3.f)/2,"combined screen/head rotation retains full 6DoF");
    auto hit=intersect(screen,multiply(head,rayInHead),1.6f,.9f);
    require(hit.has_value(),"HUD ray hit remains valid after head rotation");
    expectNear(hit->x,.5f,"HUD pointer still hits the horizontal center");
    expectNear(hit->y,.5f,"HUD pointer still hits the vertical center");
    head=rotation(0,0,90); hud.update(head,screen);
    expectNear(screen.m[0][3],-.2f,"side-lying roll moves the screen offset with the headset");
    expectNear(screen.m[1][3],.5f,"side-lying screen does not level to the horizon");
    expectNear(screen.m[0][0],-.5f,"head roll adds to the existing screen tilt");

    // A grab/recenter updates the attachment without turning the mode off.
    screen=rotation(15,-35,-12); screen.m[0][3]=-.4f; screen.m[1][3]=.7f; screen.m[2][3]=-2.1f;
    auto adjusted=screen;
    hud.anchor(head,screen); hud.update(head,screen);
    require(hud.enabled(),"repositioning keeps HUD enabled");
    samePose(screen,adjusted,"release after grabbing must not snap to the old attachment");
    head.m[2][3]+=1; adjusted.m[2][3]+=1; hud.update(head,screen);
    samePose(screen,adjusted,"head movement after grabbing uses the new attachment");
    screen=inFront(head,1.6f,5,10,15); auto recentered=screen;
    hud.anchor(head,screen); hud.update(head,screen);
    samePose(screen,recentered,"explicit recenter replaces HUD offset");
    head.m[0][3]+=10; hud.resetTrackingSpace();
    screen=inFront(head,1.2f); auto rebased=screen; hud.update(head,screen);
    samePose(screen,rebased,"tracking universe reset cannot reuse the old origin");
    for(int i=0;i<100;++i) { hud.setEnabled(false); hud.setEnabled(true); hud.update(head,screen); }
    samePose(screen,rebased,"repeated HUD toggles retain placement without accumulating drift");

    HudAttachment startEnabled(true);
    screen=original; startEnabled.update(head,screen);
    samePose(screen,original,"head_locked startup option anchors the first valid screen pose");
}
