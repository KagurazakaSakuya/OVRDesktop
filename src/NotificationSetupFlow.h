#pragma once

// Shared exit codes for the short-lived GUI setup/probe commands. A canceled
// Windows prompt remains retryable from the same button.
enum NotificationConfigurationCode {
    NotificationConfigured=0,
    NotificationNeedsAuthorization=2,
    NotificationConfigurationFailed=3,
    NotificationUnavailable=4,
    NotificationNeedsRestart=5
};

template<class Operations>
int runNotificationConfiguration(Operations& operations) {
    if(!operations.supported()) return NotificationUnavailable;
    if(!operations.registered()) {
        const int result=operations.registerPackage();
        if(result!=NotificationConfigured) return result;
    }
    const bool identity=operations.currentIdentity();
    const int access=operations.requestAccess();
    if(access!=NotificationConfigured) return access;
    return identity?NotificationConfigured:NotificationNeedsRestart;
}
