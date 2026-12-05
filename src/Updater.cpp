#include "Updater.h"
#include <winhttp.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <shellapi.h>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "shell32.lib")

namespace {

struct WinHttpHandle {
    HINTERNET handle = nullptr;
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET h) : handle(h) {}
    ~WinHttpHandle() { if (handle) WinHttpCloseHandle(handle); }
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
    WinHttpHandle(WinHttpHandle&& other) noexcept : handle(other.handle) { other.handle = nullptr; }
    WinHttpHandle& operator=(WinHttpHandle&& other) noexcept {
        if (this != &other) {
            if (handle) WinHttpCloseHandle(handle);
            handle = other.handle;
            other.handle = nullptr;
        }
        return *this;
    }
    HINTERNET get() const { return handle; }
    explicit operator bool() const { return handle != nullptr; }
};

std::filesystem::path updatesBaseDirectory() {
    PWSTR localAppData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &localAppData)) && localAppData) {
        std::filesystem::path base(localAppData);
        CoTaskMemFree(localAppData);
        return base / L"OVRDesktop" / L"updates";
    }
    if (localAppData) CoTaskMemFree(localAppData);
    std::error_code ec;
    return std::filesystem::temp_directory_path(ec) / L"OVRDesktop" / L"updates";
}

std::wstring sanitizePathSegment(std::wstring_view text) {
    std::wstring result;
    result.reserve(text.size());
    for (wchar_t ch : text) {
        if ((ch >= L'0' && ch <= L'9') || (ch >= L'a' && ch <= L'z') ||
            (ch >= L'A' && ch <= L'Z') || ch == L'.' || ch == L'-' || ch == L'_') {
            result.push_back(ch);
        } else {
            result.push_back(L'_');
        }
    }
    if (result.empty()) result = L"latest";
    return result;
}

std::wstring escapePowerShellSingleQuoted(std::wstring_view value) {
    std::wstring out;
    out.reserve(value.size() + 8);
    for (wchar_t ch : value) {
        if (ch == L'\'') out += L"''";
        else out.push_back(ch);
    }
    return out;
}

WinHttpHandle openSession(int connectTimeoutMs = 10000, int receiveTimeoutMs = 15000) {
    const std::wstring userAgent = std::wstring(L"OVRDesktop/") + desktop::version::Current;
    WinHttpHandle session(WinHttpOpen(userAgent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) {
        session.handle = WinHttpOpen(userAgent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (session) {
        DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
        if (!WinHttpSetOption(session.get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
            protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
            WinHttpSetOption(session.get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
        }
        WinHttpSetTimeouts(session.get(), connectTimeoutMs, connectTimeoutMs, receiveTimeoutMs, receiveTimeoutMs);
    }
    return session;
}

std::wstring computeFileSha256(const std::filesystem::path& path) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
    struct Cleanup {
        BCRYPT_ALG_HANDLE& a;
        BCRYPT_HASH_HANDLE& h;
        ~Cleanup() {
            if (h) BCryptDestroyHash(h);
            if (a) BCryptCloseAlgorithmProvider(a, 0);
        }
    } cleanup{alg, hash};

    DWORD objLen = 0, dataLen = 0, hashLen = 0;
    if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &dataLen, 0) != 0 ||
        BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &dataLen, 0) != 0 ||
        hashLen != 32) {
        return {};
    }
    std::vector<UCHAR> obj(objLen);
    if (BCryptCreateHash(alg, &hash, obj.data(), objLen, nullptr, 0, 0) != 0) return {};

    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::vector<char> buffer(65536);
    while (in) {
        in.read(buffer.data(), std::streamsize(buffer.size()));
        const auto count = in.gcount();
        if (count > 0) {
            if (BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), ULONG(count), 0) != 0) return {};
        }
    }
    UCHAR digest[32]{};
    if (BCryptFinishHash(hash, digest, sizeof(digest), 0) != 0) return {};
    static constexpr wchar_t hex[] = L"0123456789abcdef";
    std::wstring out;
    out.reserve(64);
    for (UCHAR b : digest) {
        out.push_back(hex[(b >> 4) & 0xF]);
        out.push_back(hex[b & 0xF]);
    }
    return out;
}

struct ParsedUrl {
    std::wstring host;
    std::wstring path;
    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    bool https = true;
    bool valid = false;
};

ParsedUrl crackUrl(std::wstring_view url) {
    URL_COMPONENTSW components{};
    components.dwStructSize = sizeof(components);
    components.dwHostNameLength = DWORD(-1);
    components.dwUrlPathLength = DWORD(-1);
    components.dwExtraInfoLength = DWORD(-1);
    if (!WinHttpCrackUrl(url.data(), DWORD(url.size()), 0, &components)) return {};
    if (components.nScheme != INTERNET_SCHEME_HTTPS) return {};
    ParsedUrl parsed;
    parsed.host.assign(components.lpszHostName, components.dwHostNameLength);
    parsed.path.assign(components.lpszUrlPath, components.dwUrlPathLength);
    if (components.lpszExtraInfo && components.dwExtraInfoLength > 0) {
        parsed.path.append(components.lpszExtraInfo, components.dwExtraInfoLength);
    }
    if (parsed.path.empty()) parsed.path = L"/";
    parsed.port = components.nPort;
    parsed.https = true;
    parsed.valid = !parsed.host.empty();
    return parsed;
}

DWORD queryStatusCode(HINTERNET request) {
    DWORD status = 0;
    DWORD size = sizeof(status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    return status;
}

std::uint64_t queryContentLength(HINTERNET request) {
    wchar_t buffer[64]{};
    DWORD size = sizeof(buffer);
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH,
            WINHTTP_HEADER_NAME_BY_INDEX, buffer, &size, WINHTTP_NO_HEADER_INDEX)) {
        return 0;
    }
    wchar_t* end = nullptr;
    const auto value = wcstoull(buffer, &end, 10);
    return end && end != buffer ? std::uint64_t(value) : 0;
}

struct HttpTextResult {
    DWORD status = 0;
    DWORD win32Error = 0;
    std::string body;
    bool ok = false;
};

HttpTextResult fetchHttpsText(HINTERNET session, std::wstring_view url, const wchar_t* extraHeaders,
    const std::atomic<bool>& cancel) {
    HttpTextResult result;
    const auto parsed = crackUrl(url);
    if (!parsed.valid) return result;
    WinHttpHandle connect(WinHttpConnect(session, parsed.host.c_str(), parsed.port, 0));
    if (!connect) { result.win32Error = GetLastError(); return result; }
    WinHttpHandle request(WinHttpOpenRequest(connect.get(), L"GET", parsed.path.c_str(),
        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!request) { result.win32Error = GetLastError(); return result; }

    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
    if (!WinHttpSendRequest(request.get(), extraHeaders ? extraHeaders : WINHTTP_NO_ADDITIONAL_HEADERS,
            extraHeaders ? DWORD(-1) : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr)) {
        result.win32Error = GetLastError();
        return result;
    }
    result.status = queryStatusCode(request.get());
    if (result.status < 200 || result.status >= 300) return result;

    result.body.reserve(16384);
    for (;;) {
        if (cancel.load(std::memory_order_acquire)) return result;
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &available)) {
            result.win32Error = GetLastError();
            return result;
        }
        if (available == 0) break;
        if (result.body.size() + available > 2 * 1024 * 1024) return result;
        const size_t offset = result.body.size();
        result.body.resize(offset + available);
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), result.body.data() + offset, available, &read)) {
            result.win32Error = GetLastError();
            return result;
        }
        result.body.resize(offset + read);
    }
    result.ok = !result.body.empty();
    return result;
}

bool runHiddenProcess(std::wstring commandLine, DWORD timeoutMs, const std::atomic<bool>& cancel, DWORD& exitCode) {
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (cancel.load(std::memory_order_acquire)) {
            TerminateProcess(process.hProcess, 1);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
            return false;
        }
        const DWORD wait = WaitForSingleObject(process.hProcess, 100);
        if (wait == WAIT_OBJECT_0) {
            GetExitCodeProcess(process.hProcess, &exitCode);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
            return true;
        }
    }
    TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return false;
}

bool extractZipArchive(const std::filesystem::path& zipPath, const std::filesystem::path& destDir, const std::atomic<bool>& cancel) {
    std::error_code ec;
    std::filesystem::remove_all(destDir, ec);
    std::filesystem::create_directories(destDir, ec);
    if (ec) return false;

    DWORD exitCode = 1;
    std::wstring tarCmd = L"tar.exe -xf \"" + zipPath.wstring() + L"\" -C \"" + destDir.wstring() + L"\"";
    if (runHiddenProcess(tarCmd, 60000, cancel, exitCode) && exitCode == 0) return true;

    std::filesystem::remove_all(destDir, ec);
    std::filesystem::create_directories(destDir, ec);
    std::wstring psCmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"Expand-Archive -LiteralPath '" +
        escapePowerShellSingleQuoted(zipPath.wstring()) + L"' -DestinationPath '" +
        escapePowerShellSingleQuoted(destDir.wstring()) + L"' -Force\"";
    return runHiddenProcess(psCmd, 90000, cancel, exitCode) && exitCode == 0;
}

std::optional<std::filesystem::path> locatePayloadRoot(const std::filesystem::path& extractedDir) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(extractedDir / L"OVRDesktop.exe", ec)) return extractedDir;
    std::optional<std::filesystem::path> found;
    for (const auto& entry : std::filesystem::directory_iterator(extractedDir, ec)) {
        if (entry.is_directory(ec) && std::filesystem::is_regular_file(entry.path() / L"OVRDesktop.exe", ec)) {
            found = entry.path();
            break;
        }
    }
    return found;
}

bool directoryWritable(const std::filesystem::path& dir) {
    const auto probe = dir / (L".ovrdesktop-update-probe-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    HANDLE file = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    CloseHandle(file);
    return true;
}

bool launchUpdaterScript(const std::filesystem::path& payloadRoot, const std::filesystem::path& installRoot,
    const std::filesystem::path& stagingDir, bool singleExeOnly) {
    const auto baseDir = updatesBaseDirectory();
    const auto scriptPath = baseDir / L"apply-update.ps1";
    const auto logPath = baseDir / L"update.log";
    std::error_code ec;
    std::filesystem::create_directories(baseDir, ec);

    const std::wstring pidText = std::to_wstring(GetCurrentProcessId());
    const std::wstring payloadEsc = escapePowerShellSingleQuoted(payloadRoot.wstring());
    const std::wstring targetEsc = escapePowerShellSingleQuoted(installRoot.wstring());
    const std::wstring stagingEsc = escapePowerShellSingleQuoted(stagingDir.wstring());
    const std::wstring logEsc = escapePowerShellSingleQuoted(logPath.wstring());

    std::string scriptUtf8;
    auto appendWide = [&](std::wstring_view w) {
        if (w.empty()) return;
        int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
        if (len <= 0) return;
        std::string chunk(size_t(len), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), chunk.data(), len, nullptr, nullptr);
        scriptUtf8 += chunk;
    };

    appendWide(L"$ErrorActionPreference = 'Stop'\r\n");
    appendWide(L"$parentPid = " + pidText + L"\r\n");
    appendWide(L"$payload = '" + payloadEsc + L"'\r\n");
    appendWide(L"$target = '" + targetEsc + L"'\r\n");
    appendWide(L"$staging = '" + stagingEsc + L"'\r\n");
    appendWide(L"$logFile = '" + logEsc + L"'\r\n");
    appendWide(L"function Write-Log($msg) { try { \"[$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')] $msg\" | Out-File -LiteralPath $logFile -Append -Encoding utf8 } catch {} }\r\n");
    appendWide(L"try {\r\n");
    appendWide(L"  Write-Log \"Updater started (parentPid=$parentPid, target=$target)\"\r\n");
    appendWide(L"  $targetExe = Join-Path $target 'OVRDesktop.exe'\r\n");
    appendWide(L"  $deadline = (Get-Date).AddSeconds(25)\r\n");
    appendWide(L"  while ((Get-Date) -lt $deadline) {\r\n");
    appendWide(L"    $parentAlive = Get-Process -Id $parentPid -ErrorAction SilentlyContinue\r\n");
    appendWide(L"    $others = @(Get-Process -Name OVRDesktop -ErrorAction SilentlyContinue | Where-Object { try { $_.Path -ieq $targetExe } catch { $false } })\r\n");
    appendWide(L"    if (-not $parentAlive -and $others.Count -eq 0) { break }\r\n");
    appendWide(L"    Start-Sleep -Milliseconds 150\r\n");
    appendWide(L"  }\r\n");
    appendWide(L"  Start-Sleep -Milliseconds 350\r\n");
    appendWide(L"  function Copy-WithRetry($src, $dst) {\r\n");
    appendWide(L"    $dir = Split-Path -Parent $dst\r\n");
    appendWide(L"    if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }\r\n");
    appendWide(L"    for ($i = 0; $i -lt 40; $i++) {\r\n");
    appendWide(L"      try { Copy-Item -LiteralPath $src -Destination $dst -Force; return }\r\n");
    appendWide(L"      catch { Start-Sleep -Milliseconds 250 }\r\n");
    appendWide(L"    }\r\n");
    appendWide(L"    Copy-Item -LiteralPath $src -Destination $dst -Force\r\n");
    appendWide(L"  }\r\n");
    if (singleExeOnly) {
        appendWide(L"  Copy-WithRetry $payload $targetExe\r\n");
    } else {
        appendWide(L"  $files = Get-ChildItem -LiteralPath $payload -File -Recurse\r\n");
        appendWide(L"  foreach ($file in $files) {\r\n");
        appendWide(L"    $rel = $file.FullName.Substring($payload.Length).TrimStart('\\','/')\r\n");
        appendWide(L"    $dst = Join-Path $target $rel\r\n");
        appendWide(L"    if ($rel -ieq 'settings.ini' -and (Test-Path -LiteralPath $dst)) { continue }\r\n");
        appendWide(L"    Copy-WithRetry $file.FullName $dst\r\n");
        appendWide(L"  }\r\n");
    }
    appendWide(L"  Write-Log \"Files replaced successfully.\"\r\n");
    appendWide(L"  if (Test-Path -LiteralPath $targetExe) {\r\n");
    appendWide(L"    Start-Process -FilePath $targetExe -ArgumentList '--desktop' -WorkingDirectory $target\r\n");
    appendWide(L"    Write-Log \"Relaunched $targetExe\"\r\n");
    appendWide(L"  }\r\n");
    appendWide(L"  Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue\r\n");
    appendWide(L"} catch {\r\n");
    appendWide(L"  Write-Log \"ERROR: $($_.Exception.Message)\"\r\n");
    appendWide(L"  exit 1\r\n");
    appendWide(L"}\r\n");

    {
        std::ofstream out(scriptPath, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        const unsigned char bom[3]{0xEF, 0xBB, 0xBF};
        out.write(reinterpret_cast<const char*>(bom), 3);
        out.write(scriptUtf8.data(), std::streamsize(scriptUtf8.size()));
        if (!out) return false;
    }

    const std::wstring args = L"-NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File \"" +
        scriptPath.wstring() + L"\"";
    if (directoryWritable(installRoot)) {
        // Never combine CREATE_NO_WINDOW with DETACHED_PROCESS: Windows defines them as
        // mutually exclusive and powershell.exe exits without executing the script.
        std::wstring cmd = L"powershell.exe " + args;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION process{};
        BOOL created = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_BREAKAWAY_FROM_JOB,
            nullptr, baseDir.c_str(), &startup, &process);
        if (!created) {
            cmd = L"powershell.exe " + args;
            created = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP,
                nullptr, baseDir.c_str(), &startup, &process);
        }
        if (!created) return false;
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return true;
    }

    SHELLEXECUTEINFOW exec{};
    exec.cbSize = sizeof(exec);
    exec.lpVerb = L"runas";
    exec.lpFile = L"powershell.exe";
    exec.lpParameters = args.c_str();
    exec.lpDirectory = baseDir.c_str();
    exec.nShow = SW_HIDE;
    return ShellExecuteExW(&exec) != FALSE;
}

} // namespace

struct AppUpdater::Impl {
    enum class Task { None, Check, CheckSilent, Install };

    std::filesystem::path installRoot;
    mutable std::mutex mutex;
    std::condition_variable cv;
    desktop::updater::Snapshot state;
    std::optional<desktop::updater::ReleaseInfo> latestRelease;
    Task queued = Task::None;
    bool dirty = false;
    bool exitRequested = false;
    bool stop = false;
    std::atomic<bool> cancel{false};
    std::thread worker;

    explicit Impl(std::filesystem::path root) : installRoot(std::move(root)) {
        worker = std::thread([this]() { loop(); });
    }

    ~Impl() {
        cancel.store(true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(mutex);
            stop = true;
            queued = Task::None;
        }
        cv.notify_all();
        if (worker.joinable()) worker.join();
    }

    void publish(const desktop::updater::Snapshot& next) {
        std::lock_guard<std::mutex> lock(mutex);
        state = next;
        dirty = true;
    }

    void runCheck(bool silent) {
        desktop::updater::Snapshot cur;
        {
            std::lock_guard<std::mutex> lock(mutex);
            cur = state;
        }
        if (!silent) {
            cur.state = desktop::updater::State::Checking;
            cur.busy = true;
            cur.errorMessage.clear();
            cur.bytesDownloaded = 0;
            cur.bytesTotal = 0;
            cur.progressPercent = 0;
            publish(cur);
        }

        auto fail = [&](std::wstring message) {
            if (silent) {
                std::lock_guard<std::mutex> lock(mutex);
                state.busy = false;
                return;
            }
            cur.state = desktop::updater::State::Error;
            cur.busy = false;
            cur.errorMessage = std::move(message);
            publish(cur);
        };

        auto session = openSession(8000, 12000);
        if (!session) { fail(L"WinHTTP initialization failed."); return; }

        // Query rate-limit-free release sources first (direct GitHub manifest, mirror manifest,
        // jsDelivr CDN, GitHub web /releases/latest JSON), keeping api.github.com as last fallback.
        struct CheckSource {
            const wchar_t* url;
            const wchar_t* headers;
        };
        const std::array<CheckSource, 5> sources{{
            { desktop::version::GitHubLatestManifestUrl, L"Accept: application/json\r\n" },
            { desktop::version::MirrorLatestManifestUrl, L"Accept: application/json\r\n" },
            { desktop::version::JsDelivrLatestManifestUrl, L"Accept: application/json\r\n" },
            { desktop::version::GitHubWebLatestUrl, L"Accept: application/json\r\n" },
            { desktop::version::GitHubApiLatestUrl, L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n" }
        }};

        std::optional<desktop::updater::ReleaseInfo> parsed;
        std::wstring lastError;
        bool sawNotFound = false;
        for (const auto& source : sources) {
            if (cancel.load(std::memory_order_acquire)) return;
            const auto response = fetchHttpsText(session.get(), source.url, source.headers, cancel);
            if (cancel.load(std::memory_order_acquire)) return;
            if (response.ok) {
                parsed = desktop::updater::parseGitHubReleaseJson(response.body);
                if (parsed) break;
                lastError = L"Could not parse release metadata.";
            } else if (response.status == 404) {
                sawNotFound = true;
            } else if (response.status == 403 || response.status == 429) {
                lastError = L"GitHub API rate limit exceeded (HTTP " + std::to_wstring(response.status) + L").";
            } else if (response.status > 0) {
                lastError = L"Update server returned HTTP " + std::to_wstring(response.status) + L".";
            } else if (response.win32Error != 0) {
                lastError = L"Network request failed (" + std::to_wstring(response.win32Error) + L").";
            }
        }

        if (!parsed) {
            if (sawNotFound && lastError.empty()) {
                cur.state = desktop::updater::State::UpToDate;
                cur.busy = false;
                cur.latestVersion = desktop::version::Current;
                cur.releaseTitle.clear();
                cur.releaseNotes.clear();
                cur.releaseUrl = desktop::version::GitHubReleasesUrl;
                cur.assetName.clear();
                cur.errorMessage.clear();
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    latestRelease.reset();
                }
                publish(cur);
                return;
            }
            fail(lastError.empty() ? L"Could not reach GitHub or update mirrors." : lastError);
            return;
        }

        const bool hasUpdate = desktop::updater::isNewerVersion(desktop::version::Current, parsed->tagName);
        cur.busy = false;
        cur.latestVersion = parsed->tagName;
        cur.releaseTitle = parsed->name.empty() ? parsed->tagName : parsed->name;
        cur.releaseNotes = parsed->body;
        cur.releaseUrl = parsed->htmlUrl;
        cur.assetName = parsed->assetName;
        cur.bytesTotal = parsed->assetSize;
        cur.bytesDownloaded = 0;
        cur.progressPercent = 0;
        cur.errorMessage.clear();
        cur.state = hasUpdate ? desktop::updater::State::Available : desktop::updater::State::UpToDate;
        {
            std::lock_guard<std::mutex> lock(mutex);
            latestRelease = std::move(parsed);
        }
        publish(cur);
    }

    void runInstall() {
        std::optional<desktop::updater::ReleaseInfo> release;
        desktop::updater::Snapshot cur;
        {
            std::lock_guard<std::mutex> lock(mutex);
            release = latestRelease;
            cur = state;
        }
        auto fail = [&](std::wstring message) {
            cur.state = desktop::updater::State::Error;
            cur.busy = false;
            cur.errorMessage = std::move(message);
            publish(cur);
        };

        std::vector<std::wstring> downloadCandidates;
        if (release) {
            if (!release->assetUrl.empty() && desktop::updater::isTrustedDownloadUrl(release->assetUrl)) {
                downloadCandidates.push_back(release->assetUrl);
            }
            for (const auto& mirror : release->mirrorUrls) {
                if (desktop::updater::isTrustedDownloadUrl(mirror) &&
                    std::find(downloadCandidates.begin(), downloadCandidates.end(), mirror) == downloadCandidates.end()) {
                    downloadCandidates.push_back(mirror);
                }
            }
        }
        if (downloadCandidates.empty()) {
            fail(L"No downloadable Windows package was found in the latest release.");
            return;
        }

        cur.state = desktop::updater::State::Downloading;
        cur.busy = true;
        cur.bytesDownloaded = 0;
        cur.bytesTotal = release->assetSize;
        cur.progressPercent = 0;
        cur.errorMessage.clear();
        publish(cur);

        auto session = openSession(12000, 30000);
        if (!session) { fail(L"WinHTTP initialization failed."); return; }

        const auto stagingDir = updatesBaseDirectory() / (L"stage-" + sanitizePathSegment(release->tagName));
        std::error_code ec;
        std::filesystem::remove_all(stagingDir, ec);
        std::filesystem::create_directories(stagingDir, ec);
        if (ec) { fail(L"Cannot create update staging directory."); return; }

        const auto assetFile = stagingDir / sanitizePathSegment(release->assetName);
        bool downloaded = false;
        std::wstring lastError;

        for (const auto& candidateUrl : downloadCandidates) {
            if (cancel.load(std::memory_order_acquire)) return;
            const auto parsedUrl = crackUrl(candidateUrl);
            if (!parsedUrl.valid) continue;

            cur.bytesDownloaded = 0;
            cur.bytesTotal = release->assetSize;
            cur.progressPercent = 0;
            publish(cur);

            WinHttpHandle connect(WinHttpConnect(session.get(), parsedUrl.host.c_str(), parsedUrl.port, 0));
            if (!connect) { lastError = L"Cannot connect to download host."; continue; }
            WinHttpHandle request(WinHttpOpenRequest(connect.get(), L"GET", parsedUrl.path.c_str(),
                nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
            if (!request) { lastError = L"Cannot create download request."; continue; }

            DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
            WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
            const wchar_t* headers = L"Accept: application/octet-stream\r\n";
            if (!WinHttpSendRequest(request.get(), headers, DWORD(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
                !WinHttpReceiveResponse(request.get(), nullptr)) {
                lastError = L"Download request failed (" + std::to_wstring(GetLastError()) + L").";
                continue;
            }
            const DWORD status = queryStatusCode(request.get());
            if (status < 200 || status >= 300) {
                lastError = L"Download failed with HTTP " + std::to_wstring(status) + L".";
                continue;
            }
            const auto headerLen = queryContentLength(request.get());
            if (headerLen > 0) cur.bytesTotal = headerLen;

            bool streamOk = true;
            {
                std::ofstream out(assetFile, std::ios::binary | std::ios::trunc);
                if (!out) { fail(L"Cannot create downloaded update file."); return; }
                std::vector<char> buffer(65536);
                int lastPercent = -1;
                auto lastPublish = std::chrono::steady_clock::now();
                for (;;) {
                    if (cancel.load(std::memory_order_acquire)) return;
                    DWORD available = 0;
                    if (!WinHttpQueryDataAvailable(request.get(), &available)) {
                        lastError = L"Connection interrupted while downloading update.";
                        streamOk = false;
                        break;
                    }
                    if (available == 0) break;
                    while (available > 0) {
                        if (cancel.load(std::memory_order_acquire)) return;
                        const DWORD chunk = std::min<DWORD>(available, DWORD(buffer.size()));
                        DWORD read = 0;
                        if (!WinHttpReadData(request.get(), buffer.data(), chunk, &read)) {
                            lastError = L"Failed reading downloaded update data.";
                            streamOk = false;
                            break;
                        }
                        if (read == 0) break;
                        out.write(buffer.data(), std::streamsize(read));
                        if (!out) { fail(L"Failed writing update file to disk."); return; }
                        cur.bytesDownloaded += read;
                        available -= read;
                        const int percent = cur.bytesTotal > 0
                            ? int(std::min<std::uint64_t>(100, (cur.bytesDownloaded * 100) / cur.bytesTotal))
                            : 0;
                        const auto now = std::chrono::steady_clock::now();
                        if (percent != lastPercent || now - lastPublish >= std::chrono::milliseconds(150)) {
                            cur.progressPercent = percent;
                            lastPercent = percent;
                            lastPublish = now;
                            publish(cur);
                        }
                    }
                    if (!streamOk) break;
                }
                if (!out || cur.bytesDownloaded == 0) streamOk = false;
            }

            if (!streamOk) continue;

            if (!release->assetSha256.empty()) {
                const auto actualHash = computeFileSha256(assetFile);
                if (actualHash != release->assetSha256) {
                    lastError = L"Downloaded file SHA-256 verification failed.";
                    std::filesystem::remove(assetFile, ec);
                    continue;
                }
            }

            downloaded = true;
            break;
        }

        if (!downloaded) {
            fail(lastError.empty() ? L"Failed downloading update from GitHub and mirrors." : lastError);
            return;
        }

        cur.state = desktop::updater::State::Applying;
        cur.progressPercent = 100;
        publish(cur);

        const auto lowerName = desktop::updater::toLowerAscii(release->assetName);
        const bool isZip = lowerName.size() >= 4 && lowerName.compare(lowerName.size() - 4, 4, L".zip") == 0;
        std::filesystem::path payloadRoot;
        bool singleExeOnly = false;
        if (isZip) {
            const auto extractedDir = stagingDir / L"extracted";
            if (!extractZipArchive(assetFile, extractedDir, cancel)) {
                fail(L"Failed to extract downloaded update archive.");
                return;
            }
            auto located = locatePayloadRoot(extractedDir);
            if (!located) {
                fail(L"Update archive does not contain OVRDesktop.exe.");
                return;
            }
            payloadRoot = *located;
        } else {
            payloadRoot = assetFile;
            singleExeOnly = true;
        }

        if (!launchUpdaterScript(payloadRoot, installRoot, stagingDir, singleExeOnly)) {
            fail(L"Failed to launch update installer (authorization canceled or blocked).");
            return;
        }

        {
            std::lock_guard<std::mutex> lock(mutex);
            exitRequested = true;
        }
    }

    void loop() {
        for (;;) {
            Task next = Task::None;
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [&]() { return stop || queued != Task::None; });
                if (stop) return;
                next = queued;
                queued = Task::None;
            }
            try {
                if (next == Task::Check) runCheck(false);
                else if (next == Task::CheckSilent) runCheck(true);
                else if (next == Task::Install) runInstall();
            } catch (const std::exception& error) {
                std::cerr << "Updater failed: " << error.what() << '\n';
                desktop::updater::Snapshot failed;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    failed = state;
                }
                failed.state = desktop::updater::State::Error;
                failed.busy = false;
                failed.errorMessage = desktop::updater::utf8ToWide(error.what());
                publish(failed);
            } catch (...) {
                desktop::updater::Snapshot failed;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    failed = state;
                }
                failed.state = desktop::updater::State::Error;
                failed.busy = false;
                failed.errorMessage = L"Unexpected updater error.";
                publish(failed);
            }
        }
    }
};

AppUpdater::AppUpdater(std::filesystem::path installRoot)
    : impl_(std::make_unique<Impl>(std::move(installRoot))) {}

AppUpdater::~AppUpdater() = default;

void AppUpdater::checkAsync(bool silent) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->state.busy || impl_->queued != Impl::Task::None) return;
    impl_->queued = silent ? Impl::Task::CheckSilent : Impl::Task::Check;
    if (!silent) {
        impl_->state.state = desktop::updater::State::Checking;
        impl_->state.busy = true;
        impl_->state.errorMessage.clear();
        impl_->dirty = true;
    }
    impl_->cv.notify_one();
}

void AppUpdater::installAsync() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->state.busy || impl_->queued != Impl::Task::None) return;
    impl_->queued = Impl::Task::Install;
    impl_->state.state = desktop::updater::State::Downloading;
    impl_->state.busy = true;
    impl_->state.errorMessage.clear();
    impl_->state.progressPercent = 0;
    impl_->dirty = true;
    impl_->cv.notify_one();
}

std::optional<desktop::updater::Snapshot> AppUpdater::takeChanges() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->dirty) return {};
    impl_->dirty = false;
    return impl_->state;
}

desktop::updater::Snapshot AppUpdater::snapshot() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->state;
}

bool AppUpdater::consumeExitRequested() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->exitRequested) return false;
    impl_->exitRequested = false;
    return true;
}
