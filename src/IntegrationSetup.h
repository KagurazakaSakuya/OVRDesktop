#pragma once
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

enum class IntegrationOperation { StartupEnable, StartupDisable, NotificationsEnable, StartupProbe, NotificationsProbe };
enum class IntegrationState { Disabled, Starting, Enabled, NeedsAuthorization, NeedsRestart, Unavailable, Failed };
struct IntegrationStatus {
    IntegrationState state=IntegrationState::Disabled;
    std::wstring detail;
};
struct IntegrationSnapshot {
    IntegrationStatus startup{IntegrationState::Unavailable,{}};
    IntegrationStatus notifications;
    bool busy=false;
    std::optional<IntegrationOperation> completedOperation;
    std::uint64_t completionSerial=0;
};

const wchar_t* integrationCommand(IntegrationOperation operation);
IntegrationStatus integrationResult(IntegrationOperation operation,DWORD exitCode);

// Construction is inert. Probes are read-only; request() is called only for an
// explicit user action. The worker sleeps on events and owns every child it
// launches. Destruction signals cancellation without waiting for a child/API.
class IntegrationSetup {
public:
    // An active package identity can read notification permission directly on
    // the worker. Returning nullopt keeps the isolated helper fallback.
    using NotificationProbe=std::function<std::optional<IntegrationStatus>()>;
    explicit IntegrationSetup(NotificationProbe notificationProbe={});
    ~IntegrationSetup();
    IntegrationSetup(const IntegrationSetup&)=delete;
    IntegrationSetup& operator=(const IntegrationSetup&)=delete;
    bool probeStartup();
    bool probeNotifications();
    bool request(IntegrationOperation operation);
    void setNotificationsState(IntegrationState state,std::wstring detail={});
    IntegrationSnapshot snapshot() const;
    // With no changes this only performs one atomic read/exchange.
    std::optional<IntegrationSnapshot> takeChanges();
private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};
