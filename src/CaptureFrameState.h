#pragma once
#include <cstdint>

namespace desktop {
struct CaptureMarker {
    int x=0,y=0;
    bool visible=false;
    bool operator==(const CaptureMarker& other) const {
        return visible==other.visible && (!visible || (x==other.x && y==other.y));
    }
};

// A valid shared texture remains usable across DXGI timeouts and hardware-pointer
// updates. Only desktop image changes or our optional shader marker change pixels.
class CaptureFrameState {
    bool valid_=false;
    CaptureMarker marker_{};
    std::uint64_t revision_=0;
public:
    bool valid() const { return valid_; }
    std::uint64_t revision() const { return revision_; }
    void invalidate() { valid_=false; }
    bool needsCopy(bool acquired,bool desktopChanged) const {
        return acquired && (!valid_ || desktopChanged);
    }
    bool needsRender(bool copied,const CaptureMarker& marker) const {
        return copied || (valid_ && !(marker==marker_));
    }
    void rendered(const CaptureMarker& marker) { valid_=true; marker_=marker; ++revision_; }
};
}
