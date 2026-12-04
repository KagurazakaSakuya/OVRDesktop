#pragma once
#include "../src/PhysicalInputPriority.h"

inline void testDualHandKeyboardRouting() {
    using namespace desktop;
    for(int owner=0;owner<2;++owner) {
        const auto other=size_t(1-owner);
        std::array<HandActivity,2> hands{};
        for(auto& hand:hands) { hand.tracked=hand.aimed=true; hand.buttons[Primary]=false; }
        HandSelection selector;
        selector.update(hands);
        hands[size_t(owner)].buttons[Primary]=true;
        auto choice=selector.update(hands);
        require(choice.hand==owner && choice.primaryPressed[size_t(owner)],"fresh desktop press selects and records either hand");
        require(resumePressOnTarget(choice,true,{}),"selected desktop press can reclaim physical input ownership");
        hands[other].buttons[Primary]=true;
        choice=selector.update(hands);
        require(choice.hand==owner && !choice.pressed[Primary],"second hand does not steal a held desktop mouse press");
        require(choice.primaryPressed[other] && !choice.primaryPressed[size_t(owner)],"second keyboard hand retains its fresh press while mouse is locked");
        std::array<bool,2> targets{}; targets[other]=true;
        require(resumePressOnTarget(choice,false,targets),"independent keyboard target can reclaim physical input ownership");
        require(!resumePressOnTarget(choice,false,{}) && !resumePressOnTarget(choice,true,{}),
            "off-target second-hand press cannot reclaim input through the selected hand");
        choice=selector.update(hands);
        require(!choice.primaryPressed[0] && !choice.primaryPressed[1] && !resumePressOnTarget(choice,false,targets),
            "held triggers never manufacture fresh keyboard resume requests");
        hands[other].tracked=false;
        selector.update(hands);
        hands[other].tracked=true;
        choice=selector.update(hands);
        require(!choice.primaryPressed[other],"tracked hand returning with held trigger cannot reclaim input");
        hands[other].buttons[Primary]=false; selector.update(hands);
        hands[other].buttons[Primary]=true; choice=selector.update(hands);
        require(choice.primaryPressed[other],"releasing the recovered hand rearms only its new press");
    }
}
