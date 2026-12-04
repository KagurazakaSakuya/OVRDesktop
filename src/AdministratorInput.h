#pragma once
#include <Windows.h>
#include <filesystem>
#include <memory>

UINT sendDesktopInput(UINT count,INPUT* inputs,int size);
enum class AdministratorInputState { Disabled, Starting, Enabled, NeedsAuthorization };
class AdministratorInput {
    struct Impl;
    std::unique_ptr<Impl> impl_;
public:
    explicit AdministratorInput(const std::filesystem::path& root,const std::filesystem::path& configuration={});
    ~AdministratorInput();
    void poll();
    void initialize();
    bool available() const;
    AdministratorInputState state() const;
    // Called only for an explicit settings action; normal poll never prompts UAC.
    void requestEnabled(bool enabled);
};
int runInputHelper(DWORD parent,const std::wstring& nonce,bool fixture=false);
int inputHelperSelfTest();
int setAdministratorInput(const std::filesystem::path& root,bool enabled,const std::filesystem::path& configuration={});

int administratorWindowSelfTest(const std::filesystem::path& root);
