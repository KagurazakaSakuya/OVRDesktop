#pragma once
#include "../src/IntegrationSetup.h"
#include "../src/IntegrationProbeCache.h"
#include <array>
#include <atomic>
#include <thread>

inline void testIntegrationSetupStates() {
    using Operation=IntegrationOperation;
    using State=IntegrationState;
    const std::array<Operation,5> operations{{Operation::StartupEnable,Operation::StartupDisable,
        Operation::NotificationsEnable,Operation::StartupProbe,Operation::NotificationsProbe}};
    for(auto operation:operations) {
        require(integrationCommand(operation)!=nullptr,"integration operations have internal executable commands");
        const auto success=integrationResult(operation,0);
        require(success.state==(operation==Operation::StartupDisable?State::Disabled:State::Enabled),"setup command success has correct enabled state");
        require(integrationResult(operation,2).state==State::NeedsAuthorization,"setup reports authorization without falsely enabling");
        require(integrationResult(operation,4).state==State::Unavailable,"setup reports unavailable dependency without falsely enabling");
        require(integrationResult(operation,5).state==State::NeedsRestart,"setup reports restart requirement without falsely enabling");
        require(integrationResult(operation,1).state==State::Failed && integrationResult(operation,100).state==State::Failed,
            "unexpected setup exit codes report failure");
        const bool probe=operation==Operation::StartupProbe || operation==Operation::NotificationsProbe;
        require(integrationResult(operation,3).state==(probe?State::Disabled:State::Failed),"disabled exit code is read-only probe specific");
    }
    require(std::wstring(integrationCommand(Operation::StartupEnable))==L"--startup-enable-gui" &&
        std::wstring(integrationCommand(Operation::StartupDisable))==L"--startup-disable-gui" &&
        std::wstring(integrationCommand(Operation::StartupProbe))==L"--startup-status-gui","startup commands launch application CLI directly");
    require(std::wstring(integrationCommand(Operation::NotificationsEnable))==L"--setup-notifications" &&
        std::wstring(integrationCommand(Operation::NotificationsProbe))==L"--notification-status-gui","notification authorization is separate from read-only probe");
    require(integrationCommand(Operation(100))==nullptr,"unknown setup command cannot launch a process");
    IntegrationSetup setup;
    auto initial=setup.takeChanges();
    require(initial.has_value() && !initial->busy && initial->completionSerial==0,"construction performs no background operation or permission request");
    require(!setup.takeChanges().has_value(),"idle integration updates skip snapshot copying");
    require(!setup.request(Operation::StartupProbe) && !setup.request(Operation::NotificationsProbe) && !setup.request(Operation(100)),
        "explicit-action API cannot be confused with read-only or invalid commands");
    require(!setup.takeChanges().has_value() && !setup.snapshot().busy,"rejected commands do not start background work");
    setup.setNotificationsState(State::NeedsAuthorization,L"fixture");
    auto state=setup.takeChanges();
    require(state.has_value() && state->notifications.state==State::NeedsAuthorization && state->notifications.detail==L"fixture",
        "external notification reader state is published to GUI");
    setup.setNotificationsState(State::NeedsAuthorization,L"fixture");
    require(!setup.takeChanges().has_value(),"unchanged reader state is coalesced");
    setup.setNotificationsState(State::Disabled);
    state=setup.takeChanges();
    require(state.has_value() && state->notifications.state==State::Disabled && !state->busy,
        "disabling notification display updates locally without removing registration");

    using Clock=IntegrationProbeCache::Clock;
    const auto now=Clock::time_point{};
    IntegrationProbeCache cache;
    require(!cache.fresh(now),"unperformed read-only probes are never cached");
    cache.record(now);
    require(cache.fresh(now) && cache.fresh(now+IntegrationProbeCache::Lifetime-std::chrono::milliseconds(1)),
        "completed probes are reused across rapid settings navigation");
    require(!cache.fresh(now+IntegrationProbeCache::Lifetime),"external setup changes can be refreshed after the bounded cache interval");
    cache.invalidate();
    require(!cache.fresh(now),"explicit setup changes invalidate cached status");

    struct ProbeFixture {
        HANDLE entered=CreateEventW(nullptr,TRUE,FALSE,nullptr),release=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        std::atomic<unsigned> reads{0};
        ~ProbeFixture() { if(entered) CloseHandle(entered); if(release) CloseHandle(release); }
    };
    auto fixture=std::make_shared<ProbeFixture>();
    require(fixture->entered && fixture->release,"notification probe fixture signals exist");
    IntegrationSetup direct([fixture]() -> std::optional<IntegrationStatus> {
        ++fixture->reads;
        SetEvent(fixture->entered);
        WaitForSingleObject(fixture->release,2000);
        return IntegrationStatus{State::Enabled,{}};
    });
    require(direct.probeNotifications(),"first notification read is scheduled on the worker");
    require(WaitForSingleObject(fixture->entered,2000)==WAIT_OBJECT_0,"notification permission callback runs without launching a child");
    require(!direct.snapshot().busy && !direct.probeNotifications(),"read-only probes do not block the setup page or duplicate work");
    direct.setNotificationsState(State::Disabled);
    SetEvent(fixture->release);
    auto waitForCompletion=[&](std::uint64_t serial) {
        const auto deadline=Clock::now()+std::chrono::seconds(2);
        while(direct.snapshot().completionSerial<serial && Clock::now()<deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        require(direct.snapshot().completionSerial>=serial,"notification permission probe completes");
    };
    waitForCompletion(1);
    require(direct.snapshot().notifications.state==State::Disabled,"a late permission probe cannot overwrite a newer local notification change");
    require(direct.probeNotifications(),"a superseded probe does not cache an obsolete permission result");
    waitForCompletion(2);
    require(direct.snapshot().notifications.state==State::Enabled && fixture->reads==2,"direct notification permission status is published");
    require(!direct.probeNotifications() && !direct.snapshot().busy && fixture->reads==2,
        "fresh notification status is reused without another helper, callback, or busy transition");
}
