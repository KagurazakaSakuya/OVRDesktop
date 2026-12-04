#pragma once
#include "InteractionFixTests.h"

namespace touch_drag_test {
inline int probes=0;
inline bool nativeDrag=false;
inline desktop::Vec2 probePoint{};
inline bool probe(desktop::Vec2 point) {
    ++probes; probePoint=point; return nativeDrag;
}
}

inline void testTouchDragIntent() {
    using namespace desktop;
    using namespace touch_drag_test;
    TouchGesture touch;
    TouchMouseFixture mouse;
    probes=0; nativeDrag=true;
    auto step=[&](bool eligible,std::optional<bool> pressed,Vec2 point,float dt=.01f) {
        auto result=touch.update(eligible,pressed,point,dt,12,60,true,500,350,probe);
        require(applyTouchMouse(mouse,result,false),"touch drag intent dispatch succeeds without native input");
        return result;
    };
    auto result=step(true,true,{100,100});
    require(!result.held && probes==0,"held trigger on entry does not query or drag a window");
    step(true,false,{100,100});
    result=step(true,true,{100,100});
    require(probes==1 && probePoint.x==100 && probePoint.y==100,"native window hit test runs once at fresh press location");
    require(result.dragStarted && result.dragging && mouse.down,"title bar press immediately holds left mouse button");
    require(mouse.count('D')==1 && mouse.count('W')==0,"immediate window drag injects one down without scroll");
    result=step(true,true,{102,160});
    require(probes==1 && result.dragging && !result.dragStarted && !result.scrolling && result.wheel==0,"vertical title bar drag never turns into scrolling or repeats the probe");
    result=step(true,true,{400,500},.7f);
    require(probes==1 && mouse.down && result.dragging,"long native window drag retains button ownership");
    result=step(true,false,{430,520});
    require(probes==1 && !result.dragging && !result.tap && !mouse.down && mouse.count('U')==1,"native drag release does not query again or generate an extra click");
    expectNear(mouse.cursor.x,430,"immediate drag reaches release x before button-up");
    expectNear(mouse.cursor.y,520,"immediate drag reaches release y before button-up");

    result=step(true,true,{100,100});
    require(result.dragging && probes==2,"next fresh press performs a new window query");
    result=step(false,true,{110,130});
    require(!mouse.down && !result.dragging && !result.tap && probes==2,"loss of eligibility cancels immediate drag without probing");
    result=step(true,true,{130,180},1);
    require(!result.held && probes==2,"a held trigger cannot resume cancelled window dragging");
    step(true,false,{100,100});
    result=step(true,true,{100,100});
    require(result.dragging && probes==3,"release and repress re-arms window dragging");
    result=step(true,std::nullopt,{110,120});
    require(!mouse.down && !result.tap && probes==3,"missing input action cancels native drag safely");

    // A negative native hit test falls through to the ordinary content gesture.
    touch.reset(); mouse.events.clear(); nativeDrag=false;
    step(true,false,{100,100}); step(true,true,{100,100});
    const int contentProbes=probes;
    result=step(true,true,{128,114},.1f);
    require(!result.scrolling && !result.dragging && !mouse.down,"horizontal drift with vertical jitter waits for content drag");
    result=step(true,true,{130,120},.26f);
    require(result.dragStarted && result.dragging && mouse.down && probes==contentProbes,"pre-hold drift no longer permanently disables long-press drag");
    auto down=std::find_if(mouse.events.begin(),mouse.events.end(),[](const auto& event){return event.kind=='D';});
    require(down!=mouse.events.end(),"content hold emits a real mouse down");
    expectNear(down->point.x,100,"drifted content hold starts at original target x");
    expectNear(down->point.y,100,"drifted content hold starts at original target y");
    result=step(true,true,{130,300},.5f);
    require(result.dragging && !result.scrolling && result.wheel==0,"content drag remains drag when moving vertically after the hold");
    result=step(true,false,{140,330});
    require(!mouse.down && !result.tap,"content drag ends with no tap after drifting hold");

    // Oscillation just outside the tap threshold is hand jitter, not clear swipe intent.
    step(true,true,{100,100});
    result=step(true,true,{103,113},.12f);
    require(!result.scrolling && !result.dragging && result.wheel==0,"first small vertical wobble does not lock a press into scrolling");
    result=step(true,true,{98,81},.12f);
    require(!result.scrolling && result.wheel==0,"small reverse wobble remains eligible for a hold");
    result=step(true,true,{102,118},.12f);
    require(result.dragStarted && result.dragging && mouse.down,"vertical hand jitter still permits long-press dragging");
    step(true,false,{102,118});

    // Clear vertical swipes keep the original wheel scale and never later become drags.
    step(true,true,{100,100});
    result=step(true,true,{102,70},.02f);
    require(result.scrolling && !result.dragging && result.wheel==-36 && !mouse.down,"clear vertical content swipe preserves natural scroll amount");
    result=step(true,true,{102,70},1);
    require(result.scrolling && !result.dragging && result.wheel==0,"pausing a deliberate scroll cannot become a drag");
    result=step(true,false,{102,70});
    require(!result.tap && !mouse.down,"clear swipe releases without tapping");
    step(true,true,{100,100});
    result=step(true,true,{160,130},.1f);
    require(!result.scrolling && result.wheel==0,"horizontal-dominant motion does not scroll merely because its vertical component crossed the threshold");
    result=step(true,true,{160,130},.26f);
    require(result.dragStarted && result.dragging,"horizontal-dominant movement can still become a content drag after hold");
    step(true,false,{160,130});

    mouse.events.clear(); step(true,true,{100,100});
    result=step(true,false,{102,103},.1f);
    require(result.tap && mouse.count('C')==1 && mouse.count('D')==0,"negative window probe preserves ordinary short taps");
    step(true,true,{100,100});
    result=step(true,true,{125,100},.1f);
    require(!result.dragging && !result.scrolling,"short horizontal gesture remains undecided before hold deadline");
    result=step(true,false,{125,100},.1f);
    require(!result.tap && mouse.count('C')==1,"horizontal swipe still cannot accidentally click");
}
