#pragma once
#include "../src/CaptureFrameState.h"

inline void testCaptureFrameState() {
    using namespace desktop;
    CaptureFrameState state;
    CaptureMarker hidden{},visible{20,30,true};
    require(!state.valid() && state.revision()==0,"new capture cannot publish uninitialized pixels");
    require(!state.needsCopy(false,false) && !state.needsRender(false,visible),"timeout before initial desktop frame stays unavailable");
    require(state.needsCopy(true,false),"initial pointer-only acquisition still seeds the entire desktop");
    require(state.needsRender(true,hidden),"first source always renders");
    state.rendered(hidden);
    require(state.valid() && state.revision()==1,"published frame advances revision");
    for(int i=0;i<1000;++i) {
        require(!state.needsCopy(true,false),"later hardware pointer updates do not copy unchanged desktop pixels");
        require(!state.needsRender(false,{i,-i,false}),"invisible shader pointer positions do not redraw");
    }
    require(state.revision()==1,"reusing shared desktop retains its published revision");
    require(state.needsCopy(true,true) && state.needsRender(true,hidden),"each new desktop image is copied and rendered without frame dropping");
    require(state.needsRender(false,visible),"turning cursor marker on redraws cached desktop");
    state.rendered(visible);
    require(!state.needsRender(false,visible),"stationary visible cursor can reuse target texture");
    require(state.needsRender(false,{21,30,true}),"horizontal physical mouse movement redraws marker");
    require(state.needsRender(false,{20,31,true}),"vertical physical mouse movement redraws marker");
    require(state.needsRender(false,hidden),"turning cursor marker off erases its old pixels");
    state.rendered(hidden); auto prior=state.revision();
    state.invalidate();
    require(!state.valid() && state.revision()==prior,"secure desktop or monitor loss invalidates visibility without reusing a revision");
    require(!state.needsRender(false,visible),"marker alone cannot restore a lost desktop");
    require(state.needsCopy(true,false),"duplication restart reseeds source even on a pointer-only first frame");
    state.rendered(hidden);
    require(state.revision()==prior+1,"first recovered desktop is submitted again even with unchanged marker");
}
