#pragma once
#include "Geometry.h"
#include <array>

namespace desktop {
enum HandButton : size_t { Primary,Secondary,Grab,Mode,Keyboard,Recenter,HandButtonCount };
struct HandActivity {
    bool tracked=false,aimed=false;
    std::array<std::optional<bool>,HandButtonCount> buttons{};
    std::optional<Vec2> stick;
};
struct HandChoice {
    int hand=-1;
    bool changed=false;
    std::array<bool,HandButtonCount> pressed{};
    bool stickPressed=false;
    // Keep keyboard takeover edges even while the single OS cursor is locked
    // to the other hand. These do not change mouse/grab ownership.
    std::array<bool,2> primaryPressed{};
};

// One OS cursor, two identical inputs. Preserve ownership through press/release,
// then allow a fresh action on the other hand to take over without a lost click.
class HandSelection {
    int active_=-1;
    bool busy_=false;
    std::array<std::array<ClickLatch,HandButtonCount>,2> requests_{};
    std::array<ClickLatch,2> stickRequests_{};
public:
    int activeHand() const { return active_; }
    void reset() { *this=HandSelection{}; }
    HandChoice update(const std::array<HandActivity,2>& hands) {
        std::array<std::array<bool,HandButtonCount>,2> edges{};
        std::array<bool,2> intent{};
        std::array<bool,2> stickEdges{};
        for(size_t i=0;i<2;++i) {
            bool eligible=hands[i].tracked && (hands[i].aimed || active_==int(i));
            for(size_t b=0;b<HandButtonCount;++b) {
                auto value=hands[i].buttons[b];
                edges[i][b]=requests_[i][b].update(eligible && value.has_value(),value.value_or(false))==ClickLatch::Edge::Down;
                intent[i]=intent[i] || edges[i][b];
            }
            auto stick=hands[i].stick;
            bool valid=eligible && stick && std::isfinite(stick->x) && std::isfinite(stick->y);
            bool moved=valid && (std::abs(stick->x)>.2f || std::abs(stick->y)>.2f);
            stickEdges[i]=stickRequests_[i].update(valid,moved)==ClickLatch::Edge::Down;
            intent[i]=stickEdges[i] || intent[i];
        }
        int previous=active_;
        bool locked=active_>=0 && hands[size_t(active_)].tracked && busy_;
        if(!locked) {
            // Current owner wins simultaneous intent. Otherwise a fresh action claims the pointer.
            if(!(active_>=0 && hands[size_t(active_)].tracked && intent[size_t(active_)])) {
                int claimant=-1;
                for(int i=0;i<2;++i) if(hands[size_t(i)].tracked && hands[size_t(i)].aimed && intent[size_t(i)]) { claimant=i; break; }
                if(claimant>=0) active_=claimant;
                else if(active_<0 || !hands[size_t(active_)].tracked || !hands[size_t(active_)].aimed) {
                    active_=-1;
                    for(int i=0;i<2;++i) if(hands[size_t(i)].tracked && hands[size_t(i)].aimed) { active_=i; break; }
                }
            }
        }
        busy_=false;
        HandChoice result{active_,active_!=previous,{}};
        for(size_t i=0;i<2;++i) result.primaryPressed[i]=edges[i][Primary];
        if(active_>=0) {
            auto i=size_t(active_);
            result.pressed=edges[i];
            result.stickPressed=stickEdges[i];
            busy_=hands[i].buttons[Primary].value_or(false) || hands[i].buttons[Secondary].value_or(false) || hands[i].buttons[Grab].value_or(false);
        }
        return result;
    }
};

}
