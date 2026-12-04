#pragma once
#include "Settings.h"
#include "AdministratorInput.h"
#include "IntegrationSetup.h"
#include "Updater.h"
#include <atomic>
#include <memory>
#include <functional>

enum class DesktopStatus { Starting, WaitingSteamVR, WaitingHeadset, Ready, Error };
enum class DesktopIntegrationAction { Probe,StartupEnable,StartupDisable,NotificationsEnable,NotificationsDisable,Restart };
enum class DesktopUpdateAction { Check, Install };

// A separate message thread keeps this window responsive during VR startup.
class DesktopWindow {
public:
    DesktopWindow(Settings initial, std::atomic<bool>& running, bool activate=true);
    ~DesktopWindow();
    DesktopWindow(const DesktopWindow&)=delete;
    DesktopWindow& operator=(const DesktopWindow&)=delete;
    void setStatus(DesktopStatus status, std::wstring detail={});
    void setSettings(const Settings& settings, desktop::Rect source={0,0,1920,1080});
    std::optional<Settings> takeSettings();
    void setAdministratorState(AdministratorInputState state);
    std::optional<bool> takeAdministratorRequest();
    void setIntegrationState(const IntegrationSnapshot& state);
    std::optional<DesktopIntegrationAction> takeIntegrationAction();
    void setUpdateState(const desktop::updater::Snapshot& state);
    std::optional<DesktopUpdateAction> takeUpdateAction();
    void show();
    bool valid() const;
    // Safe to retain in a shutdown watcher after the window owner is gone.
    // Signaling never waits for the UI thread or the shell.
    std::function<void()> shutdownNotifier() const;
private:
    DesktopWindow(Settings initial,std::atomic<bool>& running,bool activate,std::wstring showEventName);
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend int desktopWindowSelfTest(const std::filesystem::path& outputDir);
    friend int desktopRepaintSelfTest(const std::filesystem::path& outputDir);
};

int desktopWindowSelfTest(const std::filesystem::path& outputDir);
int desktopRepaintSelfTest(const std::filesystem::path& outputDir);
