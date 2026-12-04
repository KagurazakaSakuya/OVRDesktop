#pragma once

namespace desktop::version {
inline constexpr wchar_t Current[] = L"1.0.0";
inline constexpr char CurrentUtf8[] = "1.0.0";
inline constexpr wchar_t GitHubOwner[] = L"KagurazakaSakuya";
inline constexpr wchar_t GitHubRepo[] = L"OVRDesktop";
inline constexpr wchar_t DefaultReleaseAsset[] = L"OVRDesktop-performance-win64.zip";
inline constexpr wchar_t GitHubReleasesUrl[] = L"https://github.com/KagurazakaSakuya/OVRDesktop/releases";
inline constexpr wchar_t GitHubLatestManifestUrl[] = L"https://github.com/KagurazakaSakuya/OVRDesktop/releases/latest/download/latest.json";
inline constexpr wchar_t MirrorLatestManifestUrl[] = L"https://gh-proxy.com/https://github.com/KagurazakaSakuya/OVRDesktop/releases/latest/download/latest.json";
inline constexpr wchar_t JsDelivrLatestManifestUrl[] = L"https://cdn.jsdelivr.net/gh/KagurazakaSakuya/OVRDesktop@main/latest.json";
inline constexpr wchar_t GitHubWebLatestUrl[] = L"https://github.com/KagurazakaSakuya/OVRDesktop/releases/latest";
inline constexpr wchar_t GitHubApiLatestUrl[] = L"https://api.github.com/repos/KagurazakaSakuya/OVRDesktop/releases/latest";
inline constexpr wchar_t DefaultMirrorPrefix[] = L"https://gh-proxy.com/";
}
