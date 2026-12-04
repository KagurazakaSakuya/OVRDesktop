#pragma once
#include "../src/ScreenGrab.h"
#include "../src/StickScroll.h"
#include <array>
#include <limits>

inline void testStickScroll() {
    using namespace desktop;
    const auto wheelForOneSecond=[](float physicalAxis,int framesPerSecond,float speed=5.f) {
        ScreenStick routing;
        StickScroll wheel;
        int total=0;
        for(int frame=0;frame<framesPerSecond;++frame)
            total+=wheel.update(routing.update(false,Vec2{0,physicalAxis},.2f).scroll,speed,1.f/float(framesPerSecond));
        return total;
    };

    // Judge the feel in wheel notches over actual time, including the existing deadzone.
    for(float drift:{-.2f,-.19f,0.f,.19f,.2f})
        require(wheelForOneSecond(drift,72)==0,"joystick resting inside its deadzone never scrolls");
    const int fine=wheelForOneSecond(.28f,72),medium=wheelForOneSecond(.6f,72),fast=wheelForOneSecond(1.f,72);
    require(fine>=59 && fine<=62,"a small deliberate push retains fine scrolling near the original half-notch per second");
    require(medium>=449 && medium<=451,"a middle push scrolls noticeably faster than the former two-and-a-half notches per second");
    require(fast>=1799 && fast<=1800,"a full push reaches fifteen notches per second with the default setting");
    require(fine<medium && medium<fast,"pushing the joystick farther increases scrolling speed immediately");
    require(wheelForOneSecond(1.f,72,1.f)>=359 && wheelForOneSecond(1.f,72,1.f)<=360,
        "the saved base scroll speed still controls the accelerated maximum");

    for(int rate:{60,72,90,120,144}) {
        for(float axis:{.28f,.6f,1.f}) {
            const int reference=wheelForOneSecond(axis,72),forward=wheelForOneSecond(axis,rate),backward=wheelForOneSecond(-axis,rate);
            require(std::abs(forward-reference)<=1,"headset refresh rate does not change distance scrolled in one second");
            require(forward==-backward,"up and down have identical accelerated scroll strength");
        }
    }
    for(float sign:{-1.f,1.f}) {
        float previous=0;
        for(int step=1;step<=200;++step) {
            const float strength=std::abs(acceleratedScrollAxis(sign*float(step)/200.f));
            require(strength>previous,"scroll acceleration grows continuously without speed plateaus");
            previous=strength;
        }
    }
    require(acceleratedScrollAxis(0)==0,"centered normalized input has no acceleration");
    require(acceleratedScrollAxis(1)==3 && acceleratedScrollAxis(-1)==-3,"maximum acceleration is symmetric and bounded to three times the base speed");
    require(acceleratedScrollAxis(4)==acceleratedScrollAxis(1) && acceleratedScrollAxis(-4)==acceleratedScrollAxis(-1),
        "out-of-range controller samples cannot exceed full-push speed");

    // High-rate fractional deltas must accumulate rather than vanish every frame.
    StickScroll irregular;
    int irregularTotal=0;
    for(int block=0;block<20;++block)
        for(float interval:{.005f,.02f,.008f,.012f,.005f})
            irregularTotal+=irregular.update(stickAxis(.6f,.2f),5.f,interval);
    require(std::abs(irregularTotal-medium)<=1,"uneven render intervals preserve scrolling distance over the same elapsed second");
    StickScroll responsive;
    require(responsive.update(stickAxis(.28f,.2f),5.f,.01f)==0,"fine input may initially retain a fractional wheel unit");
    const int accelerated=responsive.update(1.f,5.f,.01f);
    require(accelerated>=17 && accelerated<=19,"a farther push accelerates on the next frame rather than waiting for a repeat timer");
    require(std::abs(responsive.update(stickAxis(.28f,.2f),5.f,.01f))<=1,"easing the joystick back immediately restores fine control");

    for(float sign:{-1.f,1.f}) {
        StickScroll wheel;
        require(wheel.update(sign,.1f,.02f)==0,"a short low-speed movement retains less than one wheel unit");
        require(wheel.update(-sign,.1f,.03f)==-int(sign),"reversing direction takes effect without first consuming the old direction's fraction");
        wheel.reset();
        require(wheel.update(sign,.1f,.02f)==0,"reset starts a fresh fractional movement");
        require(wheel.update(0,.1f,.02f)==0,"returning to neutral emits no delayed wheel input");
        require(wheel.update(sign,.1f,.02f)==0,"neutral input clears fractions rather than joining separate joystick gestures");
        wheel.reset();
        require(wheel.update(sign,.1f,.02f)==0,"a new movement starts without old residue");
        wheel.reset();
        require(wheel.update(sign,.1f,.02f)==0,"losing desktop eligibility clears fractional input before scrolling resumes");
    }

    const float nan=std::numeric_limits<float>::quiet_NaN(),infinity=std::numeric_limits<float>::infinity();
    const std::array<std::array<float,3>,13> invalid{{
        {nan,.1f,.02f},{infinity,.1f,.02f},{-infinity,.1f,.02f},
        {1,nan,.02f},{1,infinity,.02f},{1,-infinity,.02f},{1,0,.02f},{1,-1,.02f},
        {1,.1f,nan},{1,.1f,infinity},{1,.1f,-infinity},{1,.1f,0},{1,.1f,-1}
    }};
    for(const auto& sample:invalid) {
        StickScroll wheel;
        require(wheel.update(1,.1f,.02f)==0,"invalid-sample fixture begins with an unissued fraction");
        require(wheel.update(sample[0],sample[1],sample[2])==0,"invalid joystick, speed or frame time never generates wheel input");
        require(wheel.update(1,.1f,.02f)==0,"invalid samples discard old fractions before normal tracking resumes");
    }

    for(float sign:{-1.f,1.f}) {
        StickScroll stalled;
        require(stalled.update(sign,5.f,10.f)==int(sign)*90,"a stalled frame scrolls at most fifty milliseconds rather than replaying the whole pause");
        const int resumed=stalled.update(sign,5.f,1.f/60.f);
        require(std::abs(resumed)>=29 && std::abs(resumed)<=31,"rendering resumes at normal speed without a deferred scroll burst");
        StickScroll speedLimit;
        require(speedLimit.update(sign,std::numeric_limits<float>::max(),std::numeric_limits<float>::max())==int(sign)*540,
            "even finite extreme values remain bounded to the supported speed and frame interval");
    }

    // Acceleration is downstream of routing, so holding or releasing the grip cannot leak wheel events.
    ScreenStick routing;
    StickScroll wheel;
    const auto routed=[&](bool grabbing,std::optional<Vec2> axes) {
        const auto command=routing.update(grabbing,axes,.2f);
        return wheel.update(command.scroll,5.f,.01f);
    };
    require(routed(false,Vec2{0,.28f})==0,"routed fine scrolling can retain a sub-unit fraction");
    for(int frame=0;frame<60;++frame)
        require(routed(true,Vec2{1,-1})==0,"screen resizing and distance adjustment never generate accelerated wheel input");
    for(int frame=0;frame<60;++frame)
        require(routed(false,Vec2{0,-1})==0,"a joystick still held after releasing the grip cannot scroll");
    require(routed(false,Vec2{0,0})==0,"centering after a grab rearms scrolling without an event");
    require(routed(false,Vec2{0,.28f})==0,"the first post-grab fine movement has no leftover pre-grab fraction");
    require(routed(false,std::nullopt)==0,"tracking loss stops the accelerated scroll stream");
    require(routed(false,Vec2{0,1})==0,"regaining tracking with a held stick does not replay scrolling");
    require(routed(false,Vec2{0,0})==0,"neutral input rearms scrolling after tracking loss without a wheel event");
    const int restored=routed(false,Vec2{0,1});
    require(restored>=17 && restored<=18,"fresh centered movement restores accelerated scrolling after tracking loss");
    routing.reset(); wheel.reset();
    require(routed(false,Vec2{0,1})==0,"hidden desktop or keyboard routing retains the fresh-movement guard");
}
