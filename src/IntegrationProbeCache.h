#pragma once
#include <chrono>
#include <optional>

// Navigation can request a refresh repeatedly; only reuse completed, read-only
// checks for a short interval so external Windows/SteamVR changes remain visible.
class IntegrationProbeCache {
public:
    using Clock=std::chrono::steady_clock;
    static constexpr auto Lifetime=std::chrono::seconds(30);
    bool fresh(Clock::time_point now=Clock::now()) const {
        return checked_ && now>=*checked_ && now-*checked_<Lifetime;
    }
    void record(Clock::time_point now=Clock::now()) { checked_=now; }
    void invalidate() { checked_.reset(); }
private:
    std::optional<Clock::time_point> checked_;
};
