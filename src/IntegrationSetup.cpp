#include "IntegrationSetup.h"
#include "IntegrationProbeCache.h"
#include "SettingsLocation.h"
#include <atomic>
#include <deque>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {
class SetupHandle {
    HANDLE handle_;
public:
    explicit SetupHandle(HANDLE handle=nullptr):handle_(handle) {}
    ~SetupHandle() { if(handle_ && handle_!=INVALID_HANDLE_VALUE) CloseHandle(handle_); }
    SetupHandle(const SetupHandle&)=delete;
    SetupHandle& operator=(const SetupHandle&)=delete;
    HANDLE get() const { return handle_; }
};
bool notificationOperation(IntegrationOperation operation) {
    return operation==IntegrationOperation::NotificationsEnable || operation==IntegrationOperation::NotificationsProbe;
}
bool probeOperation(IntegrationOperation operation) {
    return operation==IntegrationOperation::StartupProbe || operation==IntegrationOperation::NotificationsProbe;
}
IntegrationStatus setupError(DWORD error) {
    return {IntegrationState::Failed,L"Windows error " + std::to_wstring(error)};
}
std::filesystem::path setupExecutable() {
    wchar_t path[32768]{};
    const DWORD size=GetModuleFileNameW(nullptr,path,DWORD(std::size(path)));
    if(!size || size>=std::size(path)) throw std::runtime_error("Cannot locate the integration setup executable");
    return path;
}
}

const wchar_t* integrationCommand(IntegrationOperation operation) {
    switch(operation) {
    case IntegrationOperation::StartupEnable: return L"--startup-enable-gui";
    case IntegrationOperation::StartupDisable: return L"--startup-disable-gui";
    case IntegrationOperation::NotificationsEnable: return L"--setup-notifications";
    case IntegrationOperation::StartupProbe: return L"--startup-status-gui";
    case IntegrationOperation::NotificationsProbe: return L"--notification-status-gui";
    }
    return nullptr;
}
IntegrationStatus integrationResult(IntegrationOperation operation,DWORD exitCode) {
    if(exitCode==0) return {operation==IntegrationOperation::StartupDisable?IntegrationState::Disabled:IntegrationState::Enabled,{}};
    if(exitCode==2) return {IntegrationState::NeedsAuthorization,{}};
    if(exitCode==3 && probeOperation(operation)) return {IntegrationState::Disabled,{}};
    if(exitCode==4) return {IntegrationState::Unavailable,{}};
    if(exitCode==5) return {IntegrationState::NeedsRestart,{}};
    return {IntegrationState::Failed,L"Exit code " + std::to_wstring(exitCode)};
}

struct IntegrationSetup::Impl : std::enable_shared_from_this<IntegrationSetup::Impl> {
    struct Task { IntegrationOperation operation; std::uint64_t revision=0; };
    SetupHandle stop{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    SetupHandle wake{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    const std::filesystem::path executable=setupExecutable();
    const std::filesystem::path directory=executable.parent_path();
    const NotificationProbe notificationProbe;
    mutable std::mutex mutex;
    std::deque<Task> tasks;
    IntegrationSnapshot state;
    std::atomic<bool> changed{true};
    bool workerStarted=false,stopping=false,startupProbePending=false,notificationsProbePending=false;
    bool startupKnown=false,notificationsKnown=false;
    std::uint64_t startupRevision=0,notificationRevision=0;
    IntegrationProbeCache startupProbeCache,notificationsProbeCache;

    explicit Impl(NotificationProbe probe):notificationProbe(std::move(probe)) {
        if(!stop.get() || !wake.get()) throw std::runtime_error("Cannot allocate integration setup signals");
    }
    IntegrationStatus& status(IntegrationOperation operation) {
        return notificationOperation(operation)?state.notifications:state.startup;
    }
    IntegrationProbeCache& cache(IntegrationOperation operation) {
        return notificationOperation(operation)?notificationsProbeCache:startupProbeCache;
    }
    std::uint64_t& revision(IntegrationOperation operation) {
        return notificationOperation(operation)?notificationRevision:startupRevision;
    }
    bool& known(IntegrationOperation operation) {
        return notificationOperation(operation)?notificationsKnown:startupKnown;
    }
    bool schedule(IntegrationOperation operation,bool probe) {
        std::lock_guard<std::mutex> lock(mutex);
        if(stopping || state.busy) return false;
        if(probe) {
            auto& pending=operation==IntegrationOperation::StartupProbe?startupProbePending:notificationsProbePending;
            if(pending || cache(operation).fresh()) return false;
            pending=true;
        } else {
            cache(operation).invalidate();
        }
        tasks.push_back({operation,++revision(operation)});
        // Keep a completed status visible while a read-only refresh runs. Only
        // an explicit change blocks the whole setup page.
        if(!probe || !known(operation)) status(operation)={IntegrationState::Starting,{}};
        if(!probe) state.busy=true;
        changed.store(true,std::memory_order_release);
        if(!workerStarted) {
            try {
                auto self=shared_from_this();
                std::thread([self]() { self->run(); }).detach();
                workerStarted=true;
            } catch(...) {
                for(const auto& task:tasks) status(task.operation)={IntegrationState::Failed,L"Cannot start setup worker"};
                tasks.clear(); state.busy=false; startupProbePending=notificationsProbePending=false; return false;
            }
        }
        SetEvent(wake.get());
        return true;
    }
    std::optional<IntegrationStatus> execute(IntegrationOperation operation) {
        if(WaitForSingleObject(stop.get(),0)==WAIT_OBJECT_0) return {};
        if(operation==IntegrationOperation::NotificationsProbe && notificationProbe)
            if(auto result=notificationProbe()) return result;
        const wchar_t* argument=integrationCommand(operation);
        if(!argument) return setupError(ERROR_INVALID_PARAMETER);
        SetupHandle job(CreateJobObjectW(nullptr,nullptr));
        if(!job.get()) return setupError(GetLastError());
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&limits,sizeof(limits)))
            return setupError(GetLastError());
        std::wstring command=L"\""+executable.wstring()+L"\" "+argument+applicationSettingsArguments();
        STARTUPINFOW startup{}; startup.cb=sizeof(startup);
        startup.dwFlags=STARTF_USESHOWWINDOW; startup.wShowWindow=SW_HIDE;
        PROCESS_INFORMATION process{};
        if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,
            nullptr,directory.c_str(),&startup,&process)) return setupError(GetLastError());
        SetupHandle child(process.hProcess),thread(process.hThread);
        if(!AssignProcessToJobObject(job.get(),child.get())) {
            const DWORD error=GetLastError();
            TerminateProcess(child.get(),ERROR_CANCELLED);
            return setupError(error);
        }
        // The process remains suspended until it belongs to our private job.
        // Closing this job cancels only this command and its own descendants.
        if(WaitForSingleObject(stop.get(),0)==WAIT_OBJECT_0) return {};
        if(ResumeThread(thread.get())==DWORD(-1)) return setupError(GetLastError());
        HANDLE wait[]{stop.get(),child.get()};
        const DWORD result=WaitForMultipleObjects(DWORD(std::size(wait)),wait,FALSE,INFINITE);
        if(result==WAIT_OBJECT_0) return {};
        if(result!=WAIT_OBJECT_0+1) return setupError(GetLastError());
        DWORD exitCode=0;
        if(!GetExitCodeProcess(child.get(),&exitCode)) return setupError(GetLastError());
        return integrationResult(operation,exitCode);
    }
    void run() noexcept {
        try {
            for(;;) {
                std::optional<Task> task;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    if(stopping) return;
                    if(!tasks.empty()) { task=tasks.front(); tasks.pop_front(); }
                }
                if(!task) {
                    HANDLE wait[]{stop.get(),wake.get()};
                    const DWORD result=WaitForMultipleObjects(DWORD(std::size(wait)),wait,FALSE,INFINITE);
                    if(result==WAIT_OBJECT_0) return;
                    if(result!=WAIT_OBJECT_0+1) throw std::runtime_error("Cannot wait for setup work");
                    continue;
                }
                auto result=execute(task->operation);
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    if(stopping || !result) return;
                    if(task->operation==IntegrationOperation::StartupProbe) startupProbePending=false;
                    if(task->operation==IntegrationOperation::NotificationsProbe) notificationsProbePending=false;
                    if(task->revision==revision(task->operation)) {
                        status(task->operation)=std::move(*result);
                        known(task->operation)=true;
                        // An unavailable runtime or failed probe should retry on
                        // re-entry as soon as the user fixes the dependency.
                        if(status(task->operation).state!=IntegrationState::Unavailable && status(task->operation).state!=IntegrationState::Failed)
                            cache(task->operation).record();
                        else cache(task->operation).invalidate();
                    }
                    state.completedOperation=task->operation;
                    ++state.completionSerial;
                    if(!probeOperation(task->operation)) state.busy=false;
                    changed.store(true,std::memory_order_release);
                }
            }
        } catch(...) {
            std::lock_guard<std::mutex> lock(mutex);
            if(stopping) return;
            if(state.startup.state==IntegrationState::Starting) state.startup={IntegrationState::Failed,L"Setup worker failed"};
            if(state.notifications.state==IntegrationState::Starting) state.notifications={IntegrationState::Failed,L"Setup worker failed"};
            tasks.clear(); state.busy=false; workerStarted=false; startupProbePending=notificationsProbePending=false;
            changed.store(true,std::memory_order_release);
        }
    }
};

IntegrationSetup::IntegrationSetup(NotificationProbe notificationProbe):impl_(std::make_shared<Impl>(std::move(notificationProbe))) {}
IntegrationSetup::~IntegrationSetup() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->stopping=true; impl_->tasks.clear();
    SetEvent(impl_->stop.get());
}
bool IntegrationSetup::probeStartup() { return impl_->schedule(IntegrationOperation::StartupProbe,true); }
bool IntegrationSetup::probeNotifications() { return impl_->schedule(IntegrationOperation::NotificationsProbe,true); }
bool IntegrationSetup::request(IntegrationOperation operation) {
    if(probeOperation(operation) || !integrationCommand(operation)) return false;
    return impl_->schedule(operation,false);
}
void IntegrationSetup::setNotificationsState(IntegrationState value,std::wstring detail) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if(impl_->state.notifications.state==value && impl_->state.notifications.detail==detail) return;
    ++impl_->notificationRevision;
    impl_->notificationsProbeCache.invalidate();
    impl_->notificationsKnown=true;
    impl_->state.notifications={value,std::move(detail)};
    impl_->changed.store(true,std::memory_order_release);
}
IntegrationSnapshot IntegrationSetup::snapshot() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->state;
}
std::optional<IntegrationSnapshot> IntegrationSetup::takeChanges() {
    if(!impl_->changed.exchange(false,std::memory_order_acq_rel)) return {};
    return snapshot();
}
