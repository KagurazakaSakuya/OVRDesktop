#pragma once
#include <Windows.h>
#include <filesystem>
#include <string>

// Opt-in diagnostic modes. These never run during normal overlay startup.
int administratorReceiptSelfTest(const std::filesystem::path& root);
int runAdministratorReceiptTarget(DWORD parent,const std::wstring& nonce);
