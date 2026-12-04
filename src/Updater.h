#pragma once
#include "AppVersion.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace desktop::updater {

struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;
    std::wstring prerelease;
    bool valid = false;
};

struct ReleaseAsset {
    std::wstring name;
    std::wstring downloadUrl;
    std::uint64_t size = 0;
};

struct ReleaseInfo {
    std::wstring tagName;
    std::wstring name;
    std::wstring body;
    std::wstring htmlUrl;
    std::wstring assetName;
    std::wstring assetUrl;
    std::wstring assetSha256;
    std::uint64_t assetSize = 0;
    std::vector<std::wstring> mirrorUrls;
};

enum class State {
    Idle,
    Checking,
    UpToDate,
    Available,
    Downloading,
    Applying,
    Error
};

struct Snapshot {
    State state = State::Idle;
    std::wstring currentVersion = desktop::version::Current;
    std::wstring latestVersion;
    std::wstring releaseTitle;
    std::wstring releaseNotes;
    std::wstring releaseUrl = desktop::version::GitHubReleasesUrl;
    std::wstring assetName;
    std::wstring errorMessage;
    std::uint64_t bytesDownloaded = 0;
    std::uint64_t bytesTotal = 0;
    int progressPercent = 0;
    bool busy = false;
};

inline std::wstring utf8ToWide(std::string_view text) {
    if (text.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(size_t(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out.data(), needed);
    return out;
}

inline std::wstring toLowerAscii(std::wstring_view text) {
    std::wstring out(text);
    for (auto& ch : out) {
        if (ch >= L'A' && ch <= L'Z') ch = wchar_t(ch - L'A' + L'a');
    }
    return out;
}

inline SemVer parseVersion(std::wstring_view text) {
    while (!text.empty() && (text.front() == L' ' || text.front() == L'\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == L' ' || text.back() == L'\t' || text.back() == L'\r' || text.back() == L'\n')) text.remove_suffix(1);
    if (!text.empty() && (text.front() == L'v' || text.front() == L'V')) text.remove_prefix(1);
    if (text.empty() || text.front() < L'0' || text.front() > L'9') return {};

    const auto plusPos = text.find(L'+');
    if (plusPos != std::wstring_view::npos) text = text.substr(0, plusPos);

    std::wstring_view core = text;
    std::wstring prerelease;
    const auto dashPos = text.find(L'-');
    if (dashPos != std::wstring_view::npos) {
        core = text.substr(0, dashPos);
        prerelease = std::wstring(text.substr(dashPos + 1));
    }

    std::array<int, 3> parts{0, 0, 0};
    size_t partIndex = 0;
    size_t pos = 0;
    while (pos < core.size() && partIndex < 3) {
        size_t dot = core.find(L'.', pos);
        auto segment = dot == std::wstring_view::npos ? core.substr(pos) : core.substr(pos, dot - pos);
        if (segment.empty()) return {};
        int value = 0;
        for (wchar_t ch : segment) {
            if (ch < L'0' || ch > L'9') return {};
            if (value > 1000000) return {};
            value = value * 10 + int(ch - L'0');
        }
        parts[partIndex++] = value;
        if (dot == std::wstring_view::npos) {
            pos = core.size();
            break;
        }
        pos = dot + 1;
        if (pos == core.size()) return {};
    }
    if (partIndex == 0 || pos < core.size()) return {};
    return {parts[0], parts[1], parts[2], std::move(prerelease), true};
}

inline int compareVersions(const SemVer& a, const SemVer& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    if (a.prerelease.empty() != b.prerelease.empty()) return a.prerelease.empty() ? 1 : -1;
    if (a.prerelease != b.prerelease) return a.prerelease < b.prerelease ? -1 : 1;
    return 0;
}

inline bool isNewerVersion(std::wstring_view current, std::wstring_view candidate) {
    const auto cur = parseVersion(current);
    const auto next = parseVersion(candidate);
    if (!cur.valid || !next.valid) return false;
    return compareVersions(cur, next) < 0;
}

inline bool isTrustedDownloadUrl(std::wstring_view url) {
    const auto lower = toLowerAscii(url);
    return lower.rfind(L"https://github.com/", 0) == 0 ||
           lower.rfind(L"https://objects.githubusercontent.com/", 0) == 0 ||
           lower.rfind(L"https://release-assets.githubusercontent.com/", 0) == 0 ||
           lower.rfind(L"https://codeload.github.com/", 0) == 0 ||
           lower.rfind(L"https://gh-proxy.com/https://github.com/kagurazakasakuya/ovrdesktop/", 0) == 0;
}

inline std::wstring defaultReleaseDownloadUrl(std::wstring_view tagName, std::wstring_view assetName = desktop::version::DefaultReleaseAsset) {
    return std::wstring(L"https://github.com/") + desktop::version::GitHubOwner + L"/" + desktop::version::GitHubRepo +
        L"/releases/download/" + std::wstring(tagName) + L"/" + std::wstring(assetName);
}

inline std::wstring defaultMirrorUrlFor(std::wstring_view githubUrl) {
    if (githubUrl.rfind(L"https://github.com/", 0) != 0) return {};
    return std::wstring(desktop::version::DefaultMirrorPrefix) + std::wstring(githubUrl);
}

namespace detail {
inline void skipWhitespace(std::string_view json, size_t& pos) {
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) ++pos;
}

inline bool parseHex4(std::string_view json, size_t pos, unsigned& out) {
    if (pos + 4 > json.size()) return false;
    out = 0;
    for (size_t i = 0; i < 4; ++i) {
        char c = json[pos + i];
        unsigned digit = 0;
        if (c >= '0' && c <= '9') digit = unsigned(c - '0');
        else if (c >= 'a' && c <= 'f') digit = unsigned(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') digit = unsigned(c - 'A' + 10);
        else return false;
        out = (out << 4) | digit;
    }
    return true;
}

inline void appendUtf8Codepoint(std::string& out, unsigned cp) {
    if (cp <= 0x7F) {
        out.push_back(char(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(char(0xC0 | (cp >> 6)));
        out.push_back(char(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(char(0xE0 | (cp >> 12)));
        out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(char(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(char(0xF0 | (cp >> 18)));
        out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(char(0x80 | (cp & 0x3F)));
    }
}

inline bool parseJsonString(std::string_view json, size_t& pos, std::string& out) {
    skipWhitespace(json, pos);
    if (pos >= json.size() || json[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '"') return true;
        if (c != '\\') {
            out.push_back(c);
            continue;
        }
        if (pos >= json.size()) return false;
        char esc = json[pos++];
        switch (esc) {
        case '"': out.push_back('"'); break;
        case '\\': out.push_back('\\'); break;
        case '/': out.push_back('/'); break;
        case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break;
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'u': {
            unsigned code = 0;
            if (!parseHex4(json, pos, code)) return false;
            pos += 4;
            if (code >= 0xD800 && code <= 0xDBFF && pos + 6 <= json.size() && json[pos] == '\\' && json[pos + 1] == 'u') {
                unsigned low = 0;
                if (parseHex4(json, pos + 2, low) && low >= 0xDC00 && low <= 0xDFFF) {
                    pos += 6;
                    code = 0x10000 + (((code - 0xD800) << 10) | (low - 0xDC00));
                }
            }
            appendUtf8Codepoint(out, code);
            break;
        }
        default: out.push_back(esc); break;
        }
    }
    return false;
}

inline bool parseJsonUint(std::string_view json, size_t& pos, std::uint64_t& out) {
    skipWhitespace(json, pos);
    if (pos >= json.size() || json[pos] < '0' || json[pos] > '9') return false;
    out = 0;
    while (pos < json.size() && json[pos] >= '0' && json[pos] <= '9') {
        out = out * 10 + std::uint64_t(json[pos++] - '0');
    }
    return true;
}

inline bool skipJsonValue(std::string_view json, size_t& pos, int depth = 0) {
    if (depth > 32) return false;
    skipWhitespace(json, pos);
    if (pos >= json.size()) return false;
    char c = json[pos];
    if (c == '"') {
        std::string ignored;
        return parseJsonString(json, pos, ignored);
    }
    if (c == '{') {
        ++pos;
        skipWhitespace(json, pos);
        if (pos < json.size() && json[pos] == '}') { ++pos; return true; }
        while (pos < json.size()) {
            std::string key;
            if (!parseJsonString(json, pos, key)) return false;
            skipWhitespace(json, pos);
            if (pos >= json.size() || json[pos] != ':') return false;
            ++pos;
            if (!skipJsonValue(json, pos, depth + 1)) return false;
            skipWhitespace(json, pos);
            if (pos >= json.size()) return false;
            if (json[pos] == '}') { ++pos; return true; }
            if (json[pos] != ',') return false;
            ++pos;
        }
        return false;
    }
    if (c == '[') {
        ++pos;
        skipWhitespace(json, pos);
        if (pos < json.size() && json[pos] == ']') { ++pos; return true; }
        while (pos < json.size()) {
            if (!skipJsonValue(json, pos, depth + 1)) return false;
            skipWhitespace(json, pos);
            if (pos >= json.size()) return false;
            if (json[pos] == ']') { ++pos; return true; }
            if (json[pos] != ',') return false;
            ++pos;
        }
        return false;
    }
    while (pos < json.size() && json[pos] != ',' && json[pos] != '}' && json[pos] != ']' &&
           json[pos] != ' ' && json[pos] != '\t' && json[pos] != '\r' && json[pos] != '\n') ++pos;
    return true;
}

inline int scoreAsset(const ReleaseAsset& asset) {
    if (!isTrustedDownloadUrl(asset.downloadUrl)) return -1;
    const auto lower = toLowerAscii(asset.name);
    if (lower.size() >= 4 && lower.compare(lower.size() - 4, 4, L".zip") == 0) {
        int score = 100;
        if (lower.find(L"ovrdesktop") != std::wstring::npos) score += 20;
        if (lower.find(L"win64") != std::wstring::npos || lower.find(L"x64") != std::wstring::npos) score += 10;
        return score;
    }
    if (lower.size() >= 4 && lower.compare(lower.size() - 4, 4, L".exe") == 0) {
        int score = 50;
        if (lower.find(L"ovrdesktop") != std::wstring::npos) score += 20;
        return score;
    }
    return -1;
}
} // namespace detail

inline std::optional<ReleaseInfo> parseGitHubReleaseJson(std::string_view json) {
    size_t pos = 0;
    detail::skipWhitespace(json, pos);
    if (pos >= json.size() || json[pos] != '{') return {};
    ++pos;
    ReleaseInfo info;
    std::vector<ReleaseAsset> assets;

    detail::skipWhitespace(json, pos);
    if (pos < json.size() && json[pos] == '}') return {};
    while (pos < json.size()) {
        std::string key;
        if (!detail::parseJsonString(json, pos, key)) return {};
        detail::skipWhitespace(json, pos);
        if (pos >= json.size() || json[pos] != ':') return {};
        ++pos;
        detail::skipWhitespace(json, pos);
        if (key == "tag_name" || key == "name" || key == "body" || key == "html_url" ||
            key == "asset_name" || key == "download_url" || key == "asset_sha256") {
            if (pos < json.size() && json[pos] == '"') {
                std::string value;
                if (!detail::parseJsonString(json, pos, value)) return {};
                const auto wide = utf8ToWide(value);
                if (key == "tag_name") info.tagName = wide;
                else if (key == "name") info.name = wide;
                else if (key == "body") info.body = wide;
                else if (key == "html_url") info.htmlUrl = wide;
                else if (key == "asset_name") info.assetName = wide;
                else if (key == "download_url") {
                    if (isTrustedDownloadUrl(wide)) info.assetUrl = wide;
                } else if (key == "asset_sha256") info.assetSha256 = toLowerAscii(wide);
            } else if (!detail::skipJsonValue(json, pos)) return {};
        } else if (key == "asset_size") {
            std::uint64_t size = 0;
            if (detail::parseJsonUint(json, pos, size)) info.assetSize = size;
            else if (!detail::skipJsonValue(json, pos)) return {};
        } else if (key == "mirror_urls" && pos < json.size() && json[pos] == '[') {
            ++pos;
            detail::skipWhitespace(json, pos);
            if (pos < json.size() && json[pos] == ']') {
                ++pos;
            } else {
                while (pos < json.size()) {
                    detail::skipWhitespace(json, pos);
                    if (pos < json.size() && json[pos] == '"') {
                        std::string value;
                        if (!detail::parseJsonString(json, pos, value)) return {};
                        const auto wide = utf8ToWide(value);
                        if (isTrustedDownloadUrl(wide)) info.mirrorUrls.push_back(wide);
                    } else if (!detail::skipJsonValue(json, pos)) return {};
                    detail::skipWhitespace(json, pos);
                    if (pos >= json.size()) return {};
                    if (json[pos] == ']') { ++pos; break; }
                    if (json[pos] != ',') return {};
                    ++pos;
                }
            }
        } else if (key == "assets" && pos < json.size() && json[pos] == '[') {
            ++pos;
            detail::skipWhitespace(json, pos);
            if (pos < json.size() && json[pos] == ']') {
                ++pos;
            } else {
                while (pos < json.size()) {
                    detail::skipWhitespace(json, pos);
                    if (pos >= json.size() || json[pos] != '{') {
                        if (!detail::skipJsonValue(json, pos)) return {};
                    } else {
                        ++pos;
                        ReleaseAsset asset;
                        detail::skipWhitespace(json, pos);
                        if (pos < json.size() && json[pos] == '}') {
                            ++pos;
                        } else {
                            while (pos < json.size()) {
                                std::string akey;
                                if (!detail::parseJsonString(json, pos, akey)) return {};
                                detail::skipWhitespace(json, pos);
                                if (pos >= json.size() || json[pos] != ':') return {};
                                ++pos;
                                detail::skipWhitespace(json, pos);
                                if ((akey == "name" || akey == "browser_download_url") && pos < json.size() && json[pos] == '"') {
                                    std::string value;
                                    if (!detail::parseJsonString(json, pos, value)) return {};
                                    if (akey == "name") asset.name = utf8ToWide(value);
                                    else asset.downloadUrl = utf8ToWide(value);
                                } else if (akey == "size") {
                                    std::uint64_t size = 0;
                                    if (detail::parseJsonUint(json, pos, size)) asset.size = size;
                                    else if (!detail::skipJsonValue(json, pos)) return {};
                                } else if (!detail::skipJsonValue(json, pos)) return {};
                                detail::skipWhitespace(json, pos);
                                if (pos >= json.size()) return {};
                                if (json[pos] == '}') { ++pos; break; }
                                if (json[pos] != ',') return {};
                                ++pos;
                            }
                        }
                        if (!asset.name.empty() && !asset.downloadUrl.empty()) assets.push_back(std::move(asset));
                    }
                    detail::skipWhitespace(json, pos);
                    if (pos >= json.size()) return {};
                    if (json[pos] == ']') { ++pos; break; }
                    if (json[pos] != ',') return {};
                    ++pos;
                }
            }
        } else {
            if (!detail::skipJsonValue(json, pos)) return {};
        }
        detail::skipWhitespace(json, pos);
        if (pos >= json.size()) return {};
        if (json[pos] == '}') { ++pos; break; }
        if (json[pos] != ',') return {};
        ++pos;
    }

    if (info.tagName.empty()) return {};
    if (info.assetUrl.empty()) {
        int bestScore = -1;
        for (const auto& asset : assets) {
            const int score = detail::scoreAsset(asset);
            if (score > bestScore) {
                bestScore = score;
                info.assetName = asset.name;
                info.assetUrl = asset.downloadUrl;
                info.assetSize = asset.size;
            }
        }
    }
    // GitHub's web /releases/latest JSON provides tag_name without an assets array.
    // Fall back to the deterministic package asset URL and its mirror.
    if (info.assetUrl.empty() && assets.empty()) {
        if (info.assetName.empty()) info.assetName = desktop::version::DefaultReleaseAsset;
        info.assetUrl = defaultReleaseDownloadUrl(info.tagName, info.assetName);
    }
    if (!info.assetUrl.empty() && info.mirrorUrls.empty()) {
        if (auto mirror = defaultMirrorUrlFor(info.assetUrl); !mirror.empty() && isTrustedDownloadUrl(mirror)) {
            info.mirrorUrls.push_back(std::move(mirror));
        }
    }
    if (info.htmlUrl.empty()) {
        info.htmlUrl = std::wstring(desktop::version::GitHubReleasesUrl) + L"/tag/" + info.tagName;
    }
    return info;
}

} // namespace desktop::updater

class AppUpdater {
public:
    explicit AppUpdater(std::filesystem::path installRoot);
    ~AppUpdater();
    AppUpdater(const AppUpdater&) = delete;
    AppUpdater& operator=(const AppUpdater&) = delete;

    void checkAsync(bool silent = false);
    void installAsync();
    std::optional<desktop::updater::Snapshot> takeChanges();
    desktop::updater::Snapshot snapshot() const;
    bool consumeExitRequested();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
