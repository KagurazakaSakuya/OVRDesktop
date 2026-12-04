#pragma once
#include <cstdint>

namespace desktop {
struct KeyboardFocusResult { bool ready=false,release=false,changed=false; };

// Window changes retarget input, not panel visibility. Unexpected switches
// release our sticky keys; keyboard shortcuts may intentionally switch windows.
class KeyboardFocus {
    std::uintptr_t target_=0;
    double followUntil_=0;
public:
    void open(std::uintptr_t target) { target_=target; followUntil_=0; }
    void reset() { open(0); }
    void followShortcut(double now) { followUntil_=now+.75; }
    KeyboardFocusResult update(std::uintptr_t current,double now) {
        if(current==target_) return {current!=0,false};
        bool preserve=current && target_ && now<followUntil_;
        target_=current;
        if(!preserve) followUntil_=0;
        return {preserve,!preserve,true};
    }
};
}
