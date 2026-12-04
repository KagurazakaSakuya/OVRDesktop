#pragma once
#include <Windows.h>
#include <memory>

// Detects an editable control after a completed desktop click. All accessibility
// calls run on one worker created at the first valid click, which sleeps while
// idle; these methods never wait for another app.
class TextInputFocus {
    struct Impl;
    std::shared_ptr<Impl> impl_;
    friend int textInputFocusSelfTest();
public:
    TextInputFocus();
    ~TextInputFocus();
    TextInputFocus(const TextInputFocus&)=delete;
    TextInputFocus& operator=(const TextInputFocus&)=delete;
    void requestClick(POINT desktopPoint);
    void cancel();
    bool consumeOpenRequest();
};

int textInputFocusSelfTest();
