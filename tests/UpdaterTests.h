#pragma once
#include "../src/Updater.h"

inline void testUpdater() {
    using namespace desktop::updater;
    auto v1 = parseVersion(L"v1.0.0");
    require(v1.valid && v1.major == 1 && v1.minor == 0 && v1.patch == 0 && v1.prerelease.empty(), "parse v1.0.0");
    auto v2 = parseVersion(L"1.2.10");
    require(v2.valid && v2.major == 1 && v2.minor == 2 && v2.patch == 10, "parse 1.2.10");
    auto vPre = parseVersion(L"v1.2.0-beta.1");
    require(vPre.valid && vPre.prerelease == L"beta.1", "parse prerelease");
    require(!parseVersion(L"not-a-version").valid, "reject invalid version");

    require(isNewerVersion(L"1.0.0", L"v1.0.1"), "patch bump is newer");
    require(isNewerVersion(L"1.0.9", L"v1.1.0"), "minor bump is newer");
    require(isNewerVersion(L"1.9.9", L"2.0.0"), "major bump is newer");
    require(!isNewerVersion(L"1.0.0", L"v1.0.0"), "equal version is not newer");
    require(!isNewerVersion(L"1.2.0", L"v1.1.9"), "older version is not newer");
    require(isNewerVersion(L"1.2.0-beta.1", L"v1.2.0"), "stable beats prerelease");
    require(!isNewerVersion(L"1.2.0", L"v1.2.0-beta.1"), "prerelease does not beat stable");

    require(isTrustedDownloadUrl(L"https://github.com/KagurazakaSakuya/OVRDesktop/releases/download/v1.0.1/OVRDesktop-win64.zip"),
        "trust GitHub release URL");
    require(isTrustedDownloadUrl(L"https://objects.githubusercontent.com/github-production-release-asset/123"),
        "trust GitHub objects CDN URL");
    require(!isTrustedDownloadUrl(L"http://github.com/KagurazakaSakuya/OVRDesktop/releases/download/v1.0.1/a.zip"),
        "reject insecure HTTP download URL");
    require(!isTrustedDownloadUrl(L"https://evil.example.com/OVRDesktop-win64.zip"),
        "reject untrusted external download URL");

    const std::string sampleJson = R"({
      "url": "https://api.github.com/repos/KagurazakaSakuya/OVRDesktop/releases/1",
      "html_url": "https://github.com/KagurazakaSakuya/OVRDesktop/releases/tag/v1.2.0",
      "tag_name": "v1.2.0",
      "name": "OVR Desktop v1.2.0",
      "draft": false,
      "body": "## Changes\r\n- Fix Pico 4 Ultra overlay alpha\r\n- Add \"OTA\" updater",
      "assets": [
        {
          "name": "SHA256SUMS.txt",
          "size": 128,
          "browser_download_url": "https://github.com/KagurazakaSakuya/OVRDesktop/releases/download/v1.2.0/SHA256SUMS.txt"
        },
        {
          "name": "OVRDesktop-performance-win64.zip",
          "size": 2457600,
          "browser_download_url": "https://github.com/KagurazakaSakuya/OVRDesktop/releases/download/v1.2.0/OVRDesktop-performance-win64.zip"
        },
        {
          "name": "OVRDesktop.exe",
          "size": 1048576,
          "browser_download_url": "https://github.com/KagurazakaSakuya/OVRDesktop/releases/download/v1.2.0/OVRDesktop.exe"
        }
      ]
    })";
    auto parsed = parseGitHubReleaseJson(sampleJson);
    require(parsed.has_value(), "parse valid GitHub release JSON");
    require(parsed->tagName == L"v1.2.0", "extract tag_name");
    require(parsed->name == L"OVR Desktop v1.2.0", "extract release name");
    require(parsed->htmlUrl == L"https://github.com/KagurazakaSakuya/OVRDesktop/releases/tag/v1.2.0", "extract html_url");
    require(parsed->assetName == L"OVRDesktop-performance-win64.zip", "prefer win64 zip asset over txt and standalone exe");
    require(parsed->assetSize == 2457600, "extract asset size");
    require(parsed->body.find(L"Fix Pico 4 Ultra") != std::wstring::npos, "unescape release body");
    require(parsed->body.find(L"\"OTA\"") != std::wstring::npos, "unescape quotes in release body");

    const std::string untrustedJson = R"({
      "tag_name": "v1.3.0",
      "assets": [{
        "name": "OVRDesktop-win64.zip",
        "size": 1000,
        "browser_download_url": "https://untrusted.example.org/OVRDesktop-win64.zip"
      }]
    })";
    auto untrusted = parseGitHubReleaseJson(untrustedJson);
    require(untrusted.has_value() && untrusted->assetUrl.empty(), "ignore untrusted download URL in release assets");

    // GitHub web /releases/latest JSON (rate-limit-free, tag_name only)
    const std::string webLatestJson = R"({"id":469367853,"tag_name":"v1.4.0","update_url":"/KagurazakaSakuya/OVRDesktop/releases/tag/v1.4.0"})";
    auto webParsed = parseGitHubReleaseJson(webLatestJson);
    require(webParsed.has_value(), "parse GitHub web latest JSON");
    require(webParsed->tagName == L"v1.4.0", "extract tag from web latest JSON");
    require(webParsed->assetUrl == L"https://github.com/KagurazakaSakuya/OVRDesktop/releases/download/v1.4.0/OVRDesktop-performance-win64.zip",
        "derive default release zip URL from web latest JSON");
    require(!webParsed->mirrorUrls.empty() && isTrustedDownloadUrl(webParsed->mirrorUrls.front()),
        "attach trusted mirror fallback URL");

    // Static latest.json manifest format (with SHA-256 and mirrors)
    const std::string manifestJson = R"({
      "tag_name": "v1.5.0",
      "name": "OVR Desktop v1.5.0",
      "body": "Mirror release notes",
      "asset_name": "OVRDesktop-performance-win64.zip",
      "asset_size": 1024000,
      "asset_sha256": "ABCDEF0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789",
      "download_url": "https://github.com/KagurazakaSakuya/OVRDesktop/releases/download/v1.5.0/OVRDesktop-performance-win64.zip",
      "mirror_urls": [
        "https://gh-proxy.com/https://github.com/KagurazakaSakuya/OVRDesktop/releases/download/v1.5.0/OVRDesktop-performance-win64.zip",
        "https://evil.example.com/fake.zip"
      ]
    })";
    auto manifest = parseGitHubReleaseJson(manifestJson);
    require(manifest.has_value(), "parse latest.json manifest");
    require(manifest->assetSha256 == L"abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789", "normalize sha256 to lowercase");
    require(manifest->mirrorUrls.size() == 1 && manifest->mirrorUrls[0].find(L"gh-proxy.com") != std::wstring::npos,
        "keep only trusted mirror URLs");
}
