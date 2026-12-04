#pragma once
#include "Localization.h"
#include <memory>

// Allocate the backing bitmap, RGBA pixels and GDI objects on first drawing,
// then retain them for immediate subsequent opens and hover updates.
template<class Canvas> class DeferredPanelCanvas {
    desktop::i18n::Language language_=desktop::i18n::language();
    std::unique_ptr<Canvas> canvas_;
public:
    bool allocated() const { return bool(canvas_); }
    Canvas& get() {
        if(!canvas_) canvas_=std::make_unique<Canvas>(language_);
        return *canvas_;
    }
    void setLanguage(desktop::i18n::Language language) {
        if(canvas_) canvas_->setLanguage(language);
        language_=language;
    }
};
