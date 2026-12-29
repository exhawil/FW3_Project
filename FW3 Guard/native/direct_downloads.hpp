#pragma once
#include <string_view>

namespace fw3::guard {
// PAC only. Include descendants only for dedicated download namespaces.
// Never include CDN providers, user file hosting, stores or account services.
inline constexpr std::string_view downloadDomains[]{
    "steamcontent.com", "download.windowsupdate.com", "dl.delivery.mp.microsoft.com"
};

// Each entry matches exactly one host, including on shared CDNs.
inline constexpr std::string_view downloadHosts[]{
    // https://www.epicgames.com/help/c-36624475/a15422130
    "download.epicgames.com", "fastly-download.epicgames.com", "epicgames-download1.akamaized.net",
    "egs-cloudfront-chunks.epicgamescdn.com", "egdownload.fastly-edge.com",
    // Game distribution endpoints curated from https://github.com/uklans/cache-domains
    "dist.blizzard.com", "level3.blizzard.com", "us.cdn.blizzard.com", "eu.cdn.blizzard.com",
    "kr.cdn.blizzard.com", "blzddist1-a.akamaihd.net", "blzddist2-a.akamaihd.net",
    "blzddist3-a.akamaihd.net", "dist.blizzard.com.edgesuite.net",
    "riotgamespatcher-a.akamaihd.net", "origin-a.akamaihd.net", "patches.rockstargames.com",
    "xvcf1.xboxlive.com", "xvcf2.xboxlive.com", "download.xbox.com", "download.xbox.com.edgesuite.net",
    // Windows, Office and development tools
    "download.microsoft.com", "software.download.prss.microsoft.com", "officecdn.microsoft.com",
    "download.visualstudio.microsoft.com", "builds.dotnet.microsoft.com",
    // Drivers and compute runtimes
    "us.download.nvidia.com", "international.download.nvidia.com", "developer.download.nvidia.com",
    "downloadmirror.intel.com", "drivers.amd.com", "download.pytorch.org",
    // https://support.apple.com/en-us/101555
    "appldnld.apple.com", "appldnld.apple.com.edgesuite.net", "swcdn.apple.com",
    "updates.cdn-apple.com", "updates-http.cdn-apple.com",
    // Browsers, SDKs, editors and desktop software
    "dl.google.com", "edgedl.me.gvt1.com", "download-installer.cdn.mozilla.net",
    "download.unity3d.com", "download.packages.unity.com",
    "cdn.packages.unity.com", "download.jetbrains.com", "download-cdn.jetbrains.com",
    "download-cf.jetbrains.com", "download.blender.org", "desktop.docker.com",
    "download.docker.com", "download.oracle.com", "swupdl.adobe.com", "ccmdl.adobe.com",
    "ccmdls.adobe.com"
};
}
