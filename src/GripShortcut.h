#pragma once
#include "Geometry.h"
#include <array>

namespace desktop {
struct GripResult {
    bool toggle=false;
    bool shortcutActive=false;
    std::array<std::optional<bool>,2> grab{};
};

// One physical grip action serves both the global chord and single-hand screen grab.
// Defer grab briefly so the first hand of a chord cannot move the screen.
class GripShortcut {
    enum class Phase { Idle, Candidate, PairHeld, Between, Single, Blocked };
    Phase phase_=Phase::Idle;
    std::array<ClickLatch,2> edges_{};
    std::array<std::optional<double>,2> downAt_{};
    std::optional<double> firstPair_,lastTime_;
    static constexpr double TimeEpsilon=1e-9;
public:
    static constexpr double SyncSeconds=.12;
    static constexpr double DoubleSeconds=.35;
    void reset() { *this=GripShortcut{}; }
    GripResult update(std::array<std::optional<bool>,2> state,double now) {
        GripResult result;
        if(!std::isfinite(now)) { reset(); return result; }
        if(lastTime_ && (now<*lastTime_ || now-*lastTime_>.5)) reset();
        lastTime_=now;
        std::array<bool,2> held{};
        for(size_t i=0;i<2;++i) {
            held[i]=state[i].value_or(false);
            if(state[i].has_value()) result.grab[i]=false;
            auto edge=edges_[i].update(state[i].has_value(),held[i]);
            if(!held[i]) downAt_[i].reset();
            if(edge==ClickLatch::Edge::Down) downAt_[i]=now;
        }
        bool bothKnown=state[0].has_value() && state[1].has_value();
        bool released=!held[0] && !held[1];
        if(!bothKnown && (firstPair_ || phase_==Phase::PairHeld)) {
            firstPair_.reset(); phase_=Phase::Blocked;
        }
        bool expired=firstPair_ && now-*firstPair_>DoubleSeconds+TimeEpsilon;
        if(expired) {
            firstPair_.reset();
            // An incomplete second chord must not turn into a surprise screen drag.
            if(phase_==Phase::Candidate) phase_=Phase::Blocked;
            else if(phase_==Phase::Between) phase_=Phase::Idle;
        }
        if(phase_==Phase::PairHeld || phase_==Phase::Blocked) {
            result.shortcutActive=true;
            if(released) phase_=firstPair_?Phase::Between:Phase::Idle;
            return result;
        }
        if(phase_==Phase::Single) {
            for(size_t i=0;i<2;++i) if(state[i].has_value()) result.grab[i]=downAt_[i].has_value();
            if(released) phase_=Phase::Idle;
            return result;
        }
        if((phase_==Phase::Idle || phase_==Phase::Between) && (downAt_[0] || downAt_[1])) phase_=Phase::Candidate;
        if(phase_==Phase::Candidate) {
            bool pair=bothKnown && downAt_[0] && downAt_[1] && std::abs(*downAt_[0]-*downAt_[1])<=SyncSeconds+TimeEpsilon;
            if(pair) {
                result.toggle=firstPair_.has_value();
                if(result.toggle) firstPair_.reset(); else firstPair_=now;
                phase_=Phase::PairHeld;
                result.shortcutActive=true;
                return result;
            }
            if(released) { firstPair_.reset(); phase_=Phase::Idle; }
            else {
                double earliest=std::min(downAt_[0].value_or(now),downAt_[1].value_or(now));
                if(now-earliest>SyncSeconds+TimeEpsilon) {
                    if(firstPair_) { firstPair_.reset(); phase_=Phase::Blocked; result.shortcutActive=true; }
                    else {
                        phase_=Phase::Single;
                        for(size_t i=0;i<2;++i) if(state[i].has_value()) result.grab[i]=downAt_[i].has_value();
                    }
                }
            }
        }
        result.shortcutActive=result.shortcutActive || firstPair_.has_value();
        return result;
    }
};
}
