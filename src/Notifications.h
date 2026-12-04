#pragma once
#include "NotificationState.h"
#include "NotificationSetupFlow.h"
#include <filesystem>
#include <memory>
#include <mutex>
#include <windows.h>

struct NotificationReaderStats {
    uint64_t snapshots=0,textDecodes=0,visibleSkips=0;
};
class NotificationReader {
    struct Impl;
    std::unique_ptr<Impl> impl_;
    mutable std::mutex ownerMutex_;
    bool enabled_=false;
public:
    explicit NotificationReader(bool enabled);
    ~NotificationReader();
    void setEnabled(bool enabled);
    void eligible(bool value);
    std::optional<desktop::NotificationText> take();
    bool allowed() const;
    bool ready() const;
    // Whether a displayed revision still exists in Windows' current inventory.
    bool current(const desktop::NotificationText& text) const;
    NotificationReaderStats stats() const;
};
int notificationSetup(bool requestAccess,bool writeReport=true);
void notificationFirstRunSetup();
int notificationSelfTest();
std::optional<int> activateNotificationIdentity(const std::wstring& arguments,bool wait);
// Called only by an explicit GUI setup action, on a short-lived worker/helper.
// Registration invokes UAC only when this directory is not already registered.
int configureNotifications(const std::filesystem::path& root,HWND owner=nullptr) noexcept;
// The elevated internal --register-notifications command. This never self-elevates.
int registerNotifications(const std::filesystem::path& root) noexcept;
// A permission probe only: never registers a package or requests consent.
int notificationStatusGui() noexcept;
bool notificationIdentityActive() noexcept;
// Validate the optional private helper owner and stop this setup process when
// that exact parent instance exits. Call before any registration/consent work.
bool notificationSetupOwnerGuard(int argc,wchar_t** argv) noexcept;
