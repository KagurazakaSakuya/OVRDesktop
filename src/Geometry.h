#pragma once
#include <algorithm>
#include <cmath>
#include <optional>

namespace desktop {
struct Vec3 { float x{}, y{}, z{}; };
struct Vec2 { float x{}, y{}; };
struct Rect { int left{}, top{}, width{}, height{}; };
struct Transform {
    float m[3][4]{{1,0,0,0},{0,1,0,0},{0,0,1,0}};
};
inline Transform multiply(const Transform& a, const Transform& b) {
    Transform c{};
    for (int i=0; i<3; ++i) {
        for (int j=0; j<4; ++j) {
            c.m[i][j] = j == 3 ? a.m[i][3] : 0;
            for (int k=0; k<3; ++k) c.m[i][j] += a.m[i][k]*b.m[k][j];
        }
    }
    return c;
}
inline Transform inverse(const Transform& a) {
    Transform b{};
    for (int i=0; i<3; ++i) {
        for (int j=0; j<3; ++j) b.m[i][j] = a.m[j][i];
        b.m[i][3] = -(b.m[i][0]*a.m[0][3]+b.m[i][1]*a.m[1][3]+b.m[i][2]*a.m[2][3]);
    }
    return b;
}
inline Transform rotation(float pitch, float yaw, float roll) {
    constexpr float rad = 0.0174532925199433f;
    const float x=pitch*rad, y=yaw*rad, z=roll*rad;
    Transform rx{}, ry{}, rz{};
    rx.m[1][1]=rx.m[2][2]=std::cos(x); rx.m[1][2]=-std::sin(x); rx.m[2][1]=std::sin(x);
    ry.m[0][0]=ry.m[2][2]=std::cos(y); ry.m[0][2]=std::sin(y); ry.m[2][0]=-std::sin(y);
    rz.m[0][0]=rz.m[1][1]=std::cos(z); rz.m[0][1]=-std::sin(z); rz.m[1][0]=std::sin(z);
    return multiply(multiply(ry,rx),rz);
}
inline Transform inFront(const Transform& head, float distance, float pitch=0, float yaw=0, float roll=0) {
    auto local=rotation(pitch,yaw,roll);
    local.m[2][3]=-distance;
    return multiply(head,local); // Retain all three head axes, including roll.
}
inline std::optional<Vec2> intersect(const Transform& screen, const Transform& hand, float width, float height) {
    if (!(width>0 && height>0)) return {};
    auto local=multiply(inverse(screen),hand);
    Vec3 o{local.m[0][3],local.m[1][3],local.m[2][3]};
    Vec3 d{-local.m[0][2],-local.m[1][2],-local.m[2][2]};
    if (d.z >= -0.0001f) return {}; // Reject parallel rays and the back of the screen.
    float t=-o.z/d.z;
    if (t<0 || !std::isfinite(t)) return {};
    Vec2 uv{(o.x+t*d.x)/width+0.5f,0.5f-(o.y+t*d.y)/height};
    if (!std::isfinite(uv.x) || !std::isfinite(uv.y) || uv.x<0 || uv.x>1 || uv.y<0 || uv.y>1) return {};
    return uv;
}
inline Vec2 desktopPixel(Vec2 uv, Rect monitor) {
    return {float(monitor.left)+std::clamp(uv.x,0.f,1.f)*float(std::max(0,monitor.width-1)),
            float(monitor.top)+std::clamp(uv.y,0.f,1.f)*float(std::max(0,monitor.height-1))};
}
inline Vec2 absoluteMouse(Vec2 pixel, Rect virtualScreen) {
    return {std::clamp((pixel.x-float(virtualScreen.left))/float(std::max(1,virtualScreen.width-1)),0.f,1.f)*65535.f,
            std::clamp((pixel.y-float(virtualScreen.top))/float(std::max(1,virtualScreen.height-1)),0.f,1.f)*65535.f};
}
// Disarm after focus/tracking loss. A held trigger can never create a fresh click on re-entry.
class ClickLatch {
    bool armed_{}, down_{};
public:
    enum class Edge { None, Down, Up };
    Edge update(bool eligible, bool pressed) {
        if (!eligible) { armed_=false; bool old=down_; down_=false; return old ? Edge::Up : Edge::None; }
        if (!pressed) { armed_=true; bool old=down_; down_=false; return old ? Edge::Up : Edge::None; }
        if (armed_ && !down_) { down_=true; return Edge::Down; }
        return Edge::None;
    }
};
}

