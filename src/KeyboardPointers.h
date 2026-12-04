#pragma once
#include "KeyboardInput.h"

namespace desktop {
struct KeyboardPointerSample {
    std::optional<Vec2> uv;
    std::optional<bool> trigger;
};
struct KeyboardPointerFrame {
    std::array<int,2> hover{{-1,-1}};
    std::array<int,2> pressed{{-1,-1}};
};

// Each controller owns its own press/release history. Cursor ownership on the
// desktop never affects these channels, and a lost ray must observe release
// again before a held trigger may type on its return.
class KeyboardPointers {
    std::array<ClickLatch,2> clicks_{};
public:
    void reset() { for(auto& click:clicks_) click.update(false,false); }
    KeyboardPointerFrame update(const KeyboardLayout& layout,
        const std::array<KeyboardPointerSample,2>& hands,bool active,bool inputReady) {
        KeyboardPointerFrame result;
        for(size_t hand=0;hand<hands.size();++hand) {
            const auto& pointer=hands[hand];
            if(active && pointer.uv)
                result.hover[hand]=layout.hit({pointer.uv->x*layout.width(),pointer.uv->y*KeyboardLayout::Height});
            const int hover=result.hover[hand];
            bool localControl=false;
            if(hover>=0) {
                const auto kind=layout.keys()[size_t(hover)].kind;
                localControl=keyboardLocalControl(kind);
            }
            if(clicks_[hand].update(active && hover>=0 && (inputReady || localControl) && pointer.trigger.has_value(),
                pointer.trigger.value_or(false))==ClickLatch::Edge::Down) result.pressed[hand]=hover;
        }
        return result;
    }
};

// Shared sticky modifiers take effect before either hand's ordinary key in the
// same frame. Close/release wins over typing. Two simultaneous presses of the
// same toggle act once; two ordinary key presses remain two independent taps.
inline std::array<int,2> keyboardPressOrder(const KeyboardLayout& layout,std::array<int,2> pressed) {
    for(auto& index:pressed) if(index<0 || size_t(index)>=layout.keys().size()) index=-1;
    auto priority=[&](int index) {
        if(index<0 || size_t(index)>=layout.keys().size()) return 6;
        const auto kind=layout.keys()[size_t(index)].kind;
        if(kind==KeyKind::Close) return 0;
        if(kind==KeyKind::ReleaseAll) return 1;
        if(kind==KeyKind::Lock) return 2;
        if(keyboardGeometryControl(kind)) return 3;
        if(modifierCode(kind) || kind==KeyKind::Caps) return 4;
        return 5;
    };
    if(priority(pressed[1])<priority(pressed[0])) std::swap(pressed[0],pressed[1]);
    if(priority(pressed[0])>=6) return {{-1,-1}};
    if(priority(pressed[0])<=1) pressed[1]=-1;
    else if(keyboardGeometryControl(layout.keys()[size_t(pressed[0])].kind)) pressed[1]=-1;
    else if(priority(pressed[0])<=4 && priority(pressed[1])==priority(pressed[0]) &&
        layout.keys()[size_t(pressed[0])].kind==layout.keys()[size_t(pressed[1])].kind) pressed[1]=-1;
    return pressed;
}
}
