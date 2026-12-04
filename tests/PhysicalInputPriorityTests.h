#pragma once
#include "../src/PhysicalInputPriority.h"

void testPhysicalInputPriority() {
    using desktop::PhysicalInputPriority;
    std::array<desktop::HandActivity,2> hands{};
    hands[0].tracked=hands[1].tracked=true;
    hands[0].buttons[desktop::Primary]=false;
    require(desktop::neutralForPhysicalHandover(hands,0),"unbound secondary and inactive off-target hand do not block resumption");
    require(!desktop::neutralForPhysicalHandover(hands,1),"selected hand must provide an observed neutral trigger");
    hands[1].buttons[desktop::Primary]=true;
    require(!desktop::neutralForPhysicalHandover(hands,0),"known other-hand trigger cannot be ignored");
    hands[1].buttons[desktop::Primary]=false; hands[1].buttons[desktop::Secondary]=true;
    require(!desktop::neutralForPhysicalHandover(hands,0),"known other-hand right click must be released");
    hands[1].buttons[desktop::Secondary]=false; hands[1].stick=desktop::Vec2{0,1};
    require(!desktop::neutralForPhysicalHandover(hands,0),"known scroll stick must return to neutral");
    hands[1].stick=desktop::Vec2{};
    require(desktop::neutralForPhysicalHandover(hands,0) && desktop::neutralForPhysicalHandover(hands,1),"either neutral hand can resume symmetrically");
    hands[0].tracked=false;
    require(!desktop::neutralForPhysicalHandover(hands,0) && !desktop::neutralForPhysicalHandover(hands,-1),"lost selected tracking is not an observed release");
    PhysicalInputSnapshot input{};
    input.ready=true;
    PhysicalInputPriority priority;
    auto tick=[&](std::uint64_t now,bool neutral=true,bool press=false,bool target=true) {
        return priority.update(true,input,now,neutral,press,target);
    };
    auto activity=[&](std::uint64_t now,bool held=false) {
        ++input.generation;
        input.lastActivityMs=now;
        input.held=held;
    };

    require(tick(10),"mouse mode starts available without physical activity");
    activity(100);
    require(!tick(100) && priority.paused(),"physical mouse movement immediately pauses VR input");
    activity(700);
    require(!tick(1399,false,true),"continued movement extends the physical idle delay");
    require(!tick(1400),"idle expiration only arms a neutral controller");
    require(!tick(10000,true,false,false),"waiting and leaving the desktop cannot reclaim input");
    require(!tick(10001),"pointing at the desktop cannot reclaim input");
    require(!tick(10002,false,true),"first targeted trigger is consumed for resuming");
    require(!tick(10003,false,false),"holding the resume trigger keeps VR input blocked");
    require(tick(10004) && !priority.paused(),"releasing the resume trigger restores VR input");

    activity(11000,true);
    require(!tick(11000),"physical key down takes priority");
    require(!tick(100000,false,true),"a physical key held beyond idle timeout still blocks VR");
    activity(100001,false);
    require(!tick(100700,false,true),"key release starts a fresh idle delay");
    require(!tick(100701,false,true),"a VR trigger held through the physical session cannot resume");
    require(!tick(101701,false,true),"continued stale VR trigger remains blocked indefinitely");
    require(!tick(101702),"neutral after physical release arms deliberate resumption");
    require(!tick(101703,false,true,false),"a trigger away from desktop or keyboard cannot resume");
    require(!tick(101704,false,true,true),"moving a held off-target trigger onto desktop cannot resume");
    require(!tick(101705),"off-target trigger must be released before another attempt");
    require(!tick(101706,false,true,true),"fresh targeted retry is consumed");
    require(tick(101707),"fresh targeted retry resumes on release");

    activity(102000);
    require(!priority.observe(true,input,102000),"early loop observation pauses before keyboard processing");
    require(!tick(102700),"neutral after observed activity arms resume");
    require(!priority.observe(true,input,102701),"additional observation preserves pause and armed state");
    require(!tick(102702,false,true),"armed state survives repeated early observations");
    activity(102703);
    require(!tick(102703),"new physical activity interrupts a consumed resume press");
    require(!tick(103402,false,true),"interrupted resume honors the new physical idle delay");
    require(!tick(103403,false,true),"interrupted resume requires new controller neutral");
    require(!tick(103404),"new neutral rearms interrupted resume");
    require(!tick(103405,false,true),"new resume press after interruption is consumed again");
    require(tick(103406),"interrupted resume eventually succeeds only after fresh press and release");

    activity(104000);
    require(!tick(104000),"physical activity pauses again after a successful resume");
    require(!tick(104700),"idle controller reaches armed state");
    require(!tick(104701,false,false),"non-neutral stick or other button disarms the controller");
    require(!tick(104702,false,true),"trigger while another control has not returned neutral cannot resume");
    require(!tick(104703),"all controls neutral rearms the controller");
    require(!tick(104704,false,true),"rearmed trigger is consumed");
    require(!tick(104705,false,false),"other held controls keep activation consumption in effect");
    require(tick(104706),"all controls released complete activation consumption");

    // A main-loop stall may deliver an already old activity snapshot. It still
    // represents a physical takeover during mouse mode and must not be missed.
    activity(105000);
    require(!tick(200000),"an old but newly observed physical generation still pauses mouse mode");
    require(!tick(200001,false,true),"old observed activity still requires deliberate resume");
    require(tick(200002),"old observed activity can resume after consumed fresh trigger");

    activity(201000,true);
    require(priority.update(false,input,201000,false,true,true) && !priority.paused(),
            "touch mode remains unaffected by physical input and resets a pause");
    input.ready=false;
    require(priority.update(false,input,201001,false,true,true),"touch mode remains available if monitor is unavailable");
    input.ready=true;
    require(!tick(201002),"entering mouse mode while a physical key is held pauses immediately");
    input.held=false;
    activity(201003);
    require(priority.update(false,input,201003,true,false,true),"returning to touch mode clears mouse-only arbitration");
    require(!tick(201004),"recent physical activity in touch mode still pauses entry into mouse mode");
    require(priority.update(false,input,201005,true,false,true),"touch mode clears another pause");
    require(tick(202000),"entering mouse mode after old finished physical activity starts available");

    input.ready=false;
    require(!tick(202001),"monitor failure safely pauses mouse mode");
    require(!tick(300000,false,true),"monitor failure never permits taking back desktop input");
    input.ready=true;
    require(!tick(300001),"monitor recovery requires a neutral controller");
    require(!tick(300002,false,true),"monitor recovery requires consumed activation");
    require(tick(300003),"monitor recovery resumes only after activation release");

    activity(400000);
    require(!tick(399999),"a future activity timestamp is treated as busy without unsigned underflow");
    require(!tick(400699),"future timestamp remains busy until the entire idle delay passes");
    require(!tick(400700),"exact idle boundary arms but does not automatically resume");

    PhysicalInputPriority unavailable;
    PhysicalInputSnapshot noMonitor{};
    require(!unavailable.update(true,noMonitor,0,true,false,true) && unavailable.paused(),
            "a monitor unavailable at startup prevents unobserved mouse interference");
}
