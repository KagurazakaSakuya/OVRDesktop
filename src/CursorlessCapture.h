#pragma once
#include "Common.h"
#include <memory>

// GPU-only Windows Graphics Capture. The returned surface remains checked out
// until the next poll; callers finish their GPU copy/flush before polling again.
// Construction, polling and destruction belong to the same rendering thread.
class CursorlessCapture {
    struct Impl;
    std::unique_ptr<Impl> impl_;
public:
    CursorlessCapture(ID3D11Device* device,HMONITOR monitor);
    ~CursorlessCapture();
    CursorlessCapture(const CursorlessCapture&)=delete;
    CursorlessCapture& operator=(const CursorlessCapture&)=delete;
    static bool supported() noexcept;
    ComPtr<ID3D11Texture2D> poll();
};
