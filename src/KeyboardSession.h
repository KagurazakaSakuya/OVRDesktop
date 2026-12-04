#pragma once
#include "PanelPlacement.h"

namespace desktop {
// The user's open/closed choice is independent of temporary desktop visibility.
// Only an explicit open summons the panel; resuming preserves its placement.
class KeyboardSession {
    bool open_=false,available_=false;
public:
    PanelPlacement placement;
    bool isOpen() const { return open_; }
    bool active() const { return open_ && available_; }
    bool canGrab() const { return active() && placement.canManipulate(); }
    bool setAvailable(bool value) {
        if(available_==value) return false;
        available_=value; return true;
    }
    void openFacing(const Transform& head) { placement.faceUser(head); open_=true; }
    void close() { open_=false; }
};
}
