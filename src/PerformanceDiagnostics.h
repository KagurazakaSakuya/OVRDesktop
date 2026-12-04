#pragma once
#include "DesktopCapture.h"
#include <atomic>
#include <chrono>
#include <thread>

inline double processCpuMilliseconds() {
    FILETIME created{},exited{},kernel{},user{};
    if(!GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user))
        throw std::runtime_error("Cannot read process CPU time");
    auto ticks=[](FILETIME value) { return (uint64_t(value.dwHighDateTime)<<32)|value.dwLowDateTime; };
    return double(ticks(kernel)+ticks(user))/10000.;
}

// Uses the same settings and marker mode as the VR desktop. This measures the
// capture process, not SteamVR composition, a game, or wireless encoding.
inline void benchmarkCapture(const Settings& settings,const std::atomic<bool>& running) {
    using Clock=std::chrono::steady_clock;
    DesktopCapture capture(0,settings);
    capture.showCursorMarker(false);
    capture.hideNativeCursor(true);
    const auto interval=desktop::captureFrameInterval(settings.fps,settings.headsetRefreshHz);
    auto next=Clock::now();
    const auto warmupEnd=next+std::chrono::seconds(1);
    while(Clock::now()<warmupEnd && running) {
        capture.update(); next+=interval; std::this_thread::sleep_until(next);
    }
    const auto before=capture.statistics();
    const auto start=Clock::now(); next=start;
    const double cpuStart=processCpuMilliseconds();
    std::vector<double> updateMs;
    updateMs.reserve(size_t(std::ceil(settings.effectiveFps()))*7);
    uint64_t valid=0;
    while(Clock::now()<start+std::chrono::seconds(6) && running) {
        const auto callStart=Clock::now();
        if(capture.update()) ++valid;
        updateMs.push_back(std::chrono::duration<double,std::milli>(Clock::now()-callStart).count());
        next+=interval;
        if(next<Clock::now()) next=Clock::now();
        std::this_thread::sleep_until(next);
    }
    const double cpuMs=processCpuMilliseconds()-cpuStart;
    const double wallMs=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    if(!valid || updateMs.empty()) throw std::runtime_error("Capture benchmark acquired no valid desktop frame");
    const auto after=capture.statistics();
    std::sort(updateMs.begin(),updateMs.end());
    std::cout << "CAPTURE BENCHMARK: " << capture.width() << 'x' << capture.height()
        << ", configured fps=" << settings.fps << ", effective fps=" << settings.effectiveFps() << ", scale=" << settings.scale
        << ", wall ms=" << wallMs << ", process CPU ms=" << cpuMs << '\n'
        << "samples=" << updateMs.size() << ", valid=" << valid
        << ", copies=" << after.sourceCopies-before.sourceCopies
        << ", renders=" << after.rendered-before.rendered
        << ", reused=" << after.reused-before.reused
        << ", timeouts=" << after.timeouts-before.timeouts
        << ", pointer-only=" << after.pointerOnly-before.pointerOnly
        << ", copied MiB=" << double(after.copiedBytes-before.copiedBytes)/(1024.*1024.) << '\n'
        << "update wall ms: median=" << updateMs[updateMs.size()/2]
        << ", p95=" << updateMs[std::min(updateMs.size()-1,size_t(double(updateMs.size())*.95))]
        << ", max=" << updateMs.back() << '\n'
        << "Includes live desktop activity; CPU time excludes warmup. Does not measure VR/game/streaming FPS.\n";
}
