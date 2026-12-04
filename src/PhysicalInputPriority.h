#pragma once
#include "PhysicalInput.h"
#include "HandSelection.h"
#include <cstdint>

namespace desktop {

inline bool resumePressOnTarget(const HandChoice& choice,bool desktopTarget,const std::array<bool,2>& keyboardTargets) {
    if(desktopTarget && choice.pressed[Primary]) return true;
    for(size_t i=0;i<keyboardTargets.size();++i) if(keyboardTargets[i] && choice.primaryPressed[i]) return true;
    return false;
}

inline bool neutralForPhysicalHandover(const std::array<HandActivity,2>& hands,int selected) {
    if(selected<0 || selected>=int(hands.size())) return false;
    const auto& active=hands[size_t(selected)];
    if(!active.tracked || !active.buttons[Primary].has_value() || *active.buttons[Primary]) return false;
    for(const auto& hand:hands) if(hand.tracked) {
        // Unbound actions and an off-target hand may be inactive. They cannot
        // inject input, and must not make taking control back impossible.
        for(auto button:{Primary,Secondary,Grab}) if(hand.buttons[button].value_or(false)) return false;
        if(hand.stick && (!std::isfinite(hand.stick->x) || !std::isfinite(hand.stick->y) ||
            std::abs(hand.stick->x)>.2f || std::abs(hand.stick->y)>.2f)) return false;
    }
    return true;
}

// Physical input keeps ownership until the player deliberately takes it back.
// Merely waiting, pointing at the desktop, or holding an old trigger cannot do so.
class PhysicalInputPriority {
    enum class State { Running, WaitingNeutral, Armed, ConsumingPress };
    State state_=State::Running;
    std::uint64_t generation_=0;
    bool mouseMode_=false,busy_=false;

public:
    static constexpr std::uint64_t IdleDelayMs=700;

    // Observation is separate so hidden overlays and early loop paths still
    // notice physical input without changing the controller neutral state.
    bool observe(bool mouseMode,const ::PhysicalInputSnapshot& input,std::uint64_t nowMs) {
        const bool entering=mouseMode && !mouseMode_;
        const bool changed=mouseMode && mouseMode_ && generation_!=input.generation;
        mouseMode_=mouseMode;
        generation_=input.generation;
        if(!mouseMode) {
            state_=State::Running;
            busy_=false;
            return true;
        }

        const bool recent=input.generation!=0 &&
            (nowMs<input.lastActivityMs || nowMs-input.lastActivityMs<IdleDelayMs);
        busy_=!input.ready || input.held || recent;
        if(busy_ || (!entering && changed)) state_=State::WaitingNeutral;
        return state_==State::Running;
    }

    bool update(bool mouseMode,const ::PhysicalInputSnapshot& input,std::uint64_t nowMs,
                bool controlsNeutral,bool resumePressed,bool resumeTarget) {
        observe(mouseMode,input,nowMs);
        if(!mouseMode) return true;
        if(busy_) return false;

        switch(state_) {
        case State::Running:
            return true;
        case State::WaitingNeutral:
            if(controlsNeutral) state_=State::Armed;
            break;
        case State::Armed:
            if(resumePressed && resumeTarget) state_=State::ConsumingPress;
            else if(!controlsNeutral) state_=State::WaitingNeutral;
            break;
        case State::ConsumingPress:
            if(controlsNeutral) {
                state_=State::Running;
                return true;
            }
            break;
        }
        return false;
    }

    bool paused() const { return state_!=State::Running; }
};

}
