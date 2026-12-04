#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <shlobj.h>
#include <array>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")

namespace settingsLocation {
inline bool existingFile(const std::filesystem::path& file) {
    std::error_code error;
    const auto status=std::filesystem::status(file,error);
    if(error==std::errc::no_such_file_or_directory) return false;
    if(error) throw std::runtime_error("Cannot inspect settings file: "+error.message());
    if(!std::filesystem::exists(status)) return false;
    if(!std::filesystem::is_regular_file(status)) throw std::runtime_error("Settings path is not a regular file");
    return true;
}
inline std::runtime_error windowsError(const char* operation,DWORD code) {
    return std::runtime_error(std::string(operation)+" (Windows error "+std::to_string(code)+")");
}
inline void createMigrationFile(const std::filesystem::path& legacy,const std::filesystem::path& temporary) {
    struct Handle {HANDLE value; ~Handle(){if(value!=INVALID_HANDLE_VALUE) CloseHandle(value);}};
    Handle destination{CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
    if(destination.value==INVALID_HANDLE_VALUE) throw windowsError("Cannot create settings file",GetLastError());
    if(existingFile(legacy)) {
        Handle source{CreateFileW(legacy.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)};
        if(source.value==INVALID_HANDLE_VALUE) throw windowsError("Cannot read existing settings",GetLastError());
        std::array<unsigned char,65536> buffer{};
        for(;;) {
            DWORD read=0;
            if(!ReadFile(source.value,buffer.data(),DWORD(buffer.size()),&read,nullptr))
                throw windowsError("Cannot read existing settings",GetLastError());
            if(!read) break;
            DWORD offset=0;
            while(offset<read) {
                DWORD written=0;
                if(!WriteFile(destination.value,buffer.data()+offset,read-offset,&written,nullptr))
                    throw windowsError("Cannot migrate existing settings",GetLastError());
                if(!written) throw windowsError("Cannot migrate existing settings",ERROR_WRITE_FAULT);
                offset+=written;
            }
        }
    }
    if(!FlushFileBuffers(destination.value)) throw windowsError("Cannot flush settings file",GetLastError());
}
inline std::filesystem::path userFile() {
    PWSTR folder=nullptr;
    const HRESULT result=SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_NO_PACKAGE_REDIRECTION,nullptr,&folder);
    struct Folder { PWSTR value; ~Folder(){CoTaskMemFree(value);} } cleanup{folder};
    if(FAILED(result) || !folder) throw std::runtime_error("Cannot locate user settings directory");
    return std::filesystem::path(folder)/L"OVRDesktop"/L"settings.ini";
}
struct ProcessLocation {
    std::mutex mutex;
    std::optional<std::filesystem::path> overrideFile;
    std::filesystem::path activeFile;
    bool initialized=false;
};
inline ProcessLocation& processLocation() { static ProcessLocation state; return state; }
}

// Only the explicitly supplied legacy directory is considered. Once settings
// exist at the durable destination, another installation can never replace them.
inline void ensureSettingsFile(const std::filesystem::path& root,const std::filesystem::path& target) {
    if(!target.is_absolute()) throw std::invalid_argument("Settings file must have an absolute path");
    if(settingsLocation::existingFile(target)) return;
    std::filesystem::create_directories(target.parent_path());
    if(settingsLocation::existingFile(target)) return;

    static std::atomic<unsigned long long> sequence{0};
    auto temporary=target;
    temporary+=L".migrate-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(sequence.fetch_add(1));
    struct Cleanup {
        std::filesystem::path file;
        ~Cleanup(){
            const DWORD attributes=GetFileAttributesW(file.c_str());
            if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_READONLY))
                SetFileAttributesW(file.c_str(),attributes&~FILE_ATTRIBUTE_READONLY);
            std::error_code error; std::filesystem::remove(file,error);
        }
    } cleanup{temporary};
    const auto legacy=root/L"settings.ini";
    // Copy only bytes, including custom keys/comments. A read-only bundled INI
    // must not pass its file attributes or source-directory ACL to user data.
    settingsLocation::createMigrationFile(legacy,temporary);
    // Publish a complete file atomically. An independently starting process may
    // have published first; that established file remains authoritative.
    if(!MoveFileExW(temporary.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH)) {
        const DWORD error=GetLastError();
        if((error==ERROR_ALREADY_EXISTS || error==ERROR_FILE_EXISTS) && settingsLocation::existingFile(target)) return;
        throw settingsLocation::windowsError("Cannot publish settings file",error);
    }
}

// Explicit process-local file selection is used by isolated diagnostics and is
// passed to their child processes. It never changes the user's durable file.
inline void setApplicationSettingsFileOverride(const std::filesystem::path& file) {
    if(!file.is_absolute()) throw std::invalid_argument("Settings override must have an absolute path");
    auto& state=settingsLocation::processLocation();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.overrideFile=file.lexically_normal(); state.initialized=false;
}
inline void clearApplicationSettingsFileOverride() {
    auto& state=settingsLocation::processLocation();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.overrideFile.reset(); state.initialized=false;
}
inline std::optional<std::filesystem::path> applicationSettingsFileOverride() {
    auto& state=settingsLocation::processLocation();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.overrideFile;
}
inline std::wstring applicationSettingsArguments() {
    const auto file=applicationSettingsFileOverride();
    return file?L" --settings-file \""+file->wstring()+L"\"":std::wstring{};
}
inline std::filesystem::path userSettingsFile() { return settingsLocation::userFile(); }
inline std::filesystem::path applicationSettingsFile(const std::filesystem::path& root) {
    auto& state=settingsLocation::processLocation();
    std::lock_guard<std::mutex> lock(state.mutex);
    if(!state.initialized) {
        state.activeFile=state.overrideFile?*state.overrideFile:settingsLocation::userFile();
        ensureSettingsFile(root,state.activeFile);
        state.initialized=true;
    }
    return state.activeFile;
}
