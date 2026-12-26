#include "shell/system_search.h"

#include "shell/app_catalog_rules.h"

#include <shlwapi.h>

#include <algorithm>
#include <set>
#include <string_view>

namespace atrium {
namespace {

// A Windows settings page found in Windows' own index, opened by its public ms-settings: URI (Microsoft's
// "Launch Windows Settings" reference); a page without one is not offered, as its activation is not public.
// The aliases are extra search words beside Windows' own name for the page.
struct SettingsPage {
    std::wstring_view page, uri, aliases;
};

constexpr SettingsPage kSettingsPages[] = {
    {L"SettingsPageAbout", L"ms-settings:about", L"About system 系统信息"},
    {L"SettingsPageAccountsEmailApp", L"ms-settings:emailandaccounts", L""},
    {L"SettingsPageAccountsPicture", L"ms-settings:yourinfo", L""},
    {L"SettingsPageAccountsSync", L"ms-settings:sync", L""},
    {L"SettingsPageAccountsUsers", L"ms-settings:otherusers", L""},
    {L"SettingsPageActivate", L"ms-settings:activation", L"Activation 激活"},
    {L"SettingsPageAppsDefaults", L"ms-settings:defaultapps", L"Default apps 默认程序"},
    {L"SettingsPageAppsForWebsites", L"ms-settings:appsforwebsites", L""},
    {L"SettingsPageAppsNotifications", L"ms-settings:notifications", L"Notifications 通知"},
    {L"SettingsPageAudio", L"ms-settings:sound", L"Sound audio 声音 音量"},
    {L"SettingsPageBackground", L"ms-settings:personalization-background", L"Background wallpaper 壁纸"},
    {L"SettingsPageClipboard", L"ms-settings:clipboard", L"Clipboard 剪贴板"},
    {L"SettingsPageColors", L"ms-settings:colors", L"Colors 颜色"},
    {L"SettingsPageContinuum", L"ms-settings:project", L""},
    {L"SettingsPageDeviceEncryption", L"ms-settings:deviceencryption", L""},
    {L"SettingsPageDevices", L"ms-settings:bluetooth", L"Bluetooth 蓝牙"},
    {L"SettingsPageDevicesCameras", L"ms-settings:camera", L""},
    {L"SettingsPageDevicesDL", L"ms-settings:personalization-lighting", L""},
    {L"SettingsPageDevicesMobileDevices", L"ms-settings:mobile-devices", L""},
    {L"SettingsPageDevicesPen", L"ms-settings:pen", L""},
    {L"SettingsPageDevicesPrinters", L"ms-settings:printers", L"Printers scanners 打印机"},
    {L"SettingsPageDevicesTouch", L"ms-settings:devices-touch", L""},
    {L"SettingsPageDevicesTouchpad", L"ms-settings:devices-touchpad", L"Touchpad 触摸板"},
    {L"SettingsPageEaseOfAccessAudio", L"ms-settings:easeofaccess-audio", L""},
    {L"SettingsPageEaseOfAccessClosedCaptioning", L"ms-settings:easeofaccess-closedcaptioning", L""},
    {L"SettingsPageEaseOfAccessColorFilter", L"ms-settings:easeofaccess-colorfilter", L""},
    {L"SettingsPageEaseOfAccessEyeGaze", L"ms-settings:easeofaccess-eyecontrol", L""},
    {L"SettingsPageEaseOfAccessHearingAids", L"ms-settings:easeofaccess-hearingaids", L""},
    {L"SettingsPageEaseOfAccessHighContrast", L"ms-settings:easeofaccess-highcontrast", L""},
    {L"SettingsPageEaseOfAccessKeyboard", L"ms-settings:easeofaccess-keyboard", L"Keyboard accessibility 屏幕键盘"},
    {L"SettingsPageEaseOfAccessMagnifier", L"ms-settings:easeofaccess-magnifier", L"Magnifier 放大镜"},
    {L"SettingsPageEaseOfAccessMouse", L"ms-settings:easeofaccess-mouse", L""},
    {L"SettingsPageEaseOfAccessMousePointer", L"ms-settings:easeofaccess-mousepointer", L""},
    {L"SettingsPageEaseOfAccessNarrator", L"ms-settings:easeofaccess-narrator", L""},
    {L"SettingsPageEaseOfAccessSpeechRecognition", L"ms-settings:easeofaccess-speechrecognition", L""},
    {L"SettingsPageEaseOfAccessTextCursor", L"ms-settings:easeofaccess-cursor", L""},
    {L"SettingsPageEaseOfAccessTextSize", L"ms-settings:easeofaccess-display", L""},
    {L"SettingsPageEaseOfAccessVisualEffects", L"ms-settings:easeofaccess-visualeffects", L""},
    {L"SettingsPageFindMyDevice", L"ms-settings:findmydevice", L""},
    {L"SettingsPageFlights", L"ms-settings:windowsinsider", L""},
    {L"SettingsPageFocus", L"ms-settings:quiethours", L""},
    {L"SettingsPageFonts", L"ms-settings:fonts", L"Fonts 字体"},
    {L"SettingsPageGameBar", L"ms-settings:gaming-gamebar", L""},
    {L"SettingsPageGameDVR", L"ms-settings:gaming-gamedvr", L""},
    {L"SettingsPageGameMode", L"ms-settings:gaming-gamemode", L"Game mode 游戏模式"},
    {L"SettingsPageGpuPreferenceView", L"ms-settings:display-advancedgraphics", L""},
    {L"SettingsPageGroupNetwork", L"ms-settings:network-status", L""},
    {L"SettingsPageGroupPrivacy", L"ms-settings:privacy", L""},
    {L"SettingsPageInstalledApps", L"ms-settings:appsfeatures", L"Installed apps uninstall 卸载应用"},
    {L"SettingsPageLockScreen", L"ms-settings:lockscreen", L"Lock screen 锁屏"},
    {L"SettingsPageMaps", L"ms-settings:maps", L""},
    {L"SettingsPageMultiTasking", L"ms-settings:multitasking", L"Multitasking 多任务"},
    {L"SettingsPageNetworkAirplaneMode", L"ms-settings:network-airplanemode", L""},
    {L"SettingsPageNetworkDialup", L"ms-settings:network-dialup", L""},
    {L"SettingsPageNetworkDirectAccess", L"ms-settings:network-directaccess", L""},
    {L"SettingsPageNetworkEthernet", L"ms-settings:network-ethernet", L"Ethernet 以太网"},
    {L"SettingsPageNetworkManageAdapterOptions", L"ms-settings:network-advancedsettings", L"Network adapters 网络适配器"},
    {L"SettingsPageNetworkMobileBroadband", L"ms-settings:network-cellular", L""},
    {L"SettingsPageNetworkMobileHotspot", L"ms-settings:network-mobilehotspot", L"Mobile hotspot 热点"},
    {L"SettingsPageNetworkProxy", L"ms-settings:network-proxy", L"Proxy 代理"},
    {L"SettingsPageNetworkVPN", L"ms-settings:network-vpn", L"VPN"},
    {L"SettingsPageNetworkWiFi", L"ms-settings:network-wifi", L"WiFi WLAN 无线网络"},
    {L"SettingsPageOptionalFeatures", L"ms-settings:optionalfeatures", L"Optional features 可选功能"},
    {L"SettingsPageOtherUsers", L"ms-settings:otherusers", L"Users accounts 用户账户"},
    {L"SettingsPagePCSystemAutoPlay", L"ms-settings:autoplay", L""},
    {L"SettingsPagePCSystemBluetooth", L"ms-settings:bluetooth", L"Bluetooth 蓝牙"},
    {L"SettingsPagePCSystemDeviceSettings", L"ms-settings:mousetouchpad", L"Mouse 鼠标"},
    {L"SettingsPagePCSystemDevices", L"ms-settings:connecteddevices", L""},
    {L"SettingsPagePCSystemDisplay", L"ms-settings:display", L"Display monitor 显示 屏幕 分辨率"},
    {L"SettingsPagePersonalizationTextInput", L"ms-settings:personalization-textinput", L""},
    {L"SettingsPagePowerAndBattery", L"ms-settings:powersleep", L"Power battery sleep 电源 电池 睡眠"},
    {L"SettingsPagePrivacyAccountInfo", L"ms-settings:privacy-accountinfo", L""},
    {L"SettingsPagePrivacyActivityHistory", L"ms-settings:privacy-activityhistory", L""},
    {L"SettingsPagePrivacyAppDiagnostics", L"ms-settings:privacy-appdiagnostics", L""},
    {L"SettingsPagePrivacyAppRequestedDownloads", L"ms-settings:privacy-automaticfiledownloads", L""},
    {L"SettingsPagePrivacyBroadFileSystemAccess", L"ms-settings:privacy-broadfilesystemaccess", L""},
    {L"SettingsPagePrivacyCalendar", L"ms-settings:privacy-calendar", L""},
    {L"SettingsPagePrivacyCallHistory", L"ms-settings:privacy-callhistory", L""},
    {L"SettingsPagePrivacyContacts", L"ms-settings:privacy-contacts", L""},
    {L"SettingsPagePrivacyCustomPeripherals", L"ms-settings:privacy-customdevices", L""},
    {L"SettingsPagePrivacyDocuments", L"ms-settings:privacy-documents", L""},
    {L"SettingsPagePrivacyDownloadsFolder", L"ms-settings:privacy-downloadsfolder", L""},
    {L"SettingsPagePrivacyEmail", L"ms-settings:privacy-email", L""},
    {L"SettingsPagePrivacyGaze", L"ms-settings:privacy-eyetracker", L""},
    {L"SettingsPagePrivacyGeneral", L"ms-settings:privacy-general", L""},
    {L"SettingsPagePrivacyGraphicsCaptureProgrammatic", L"ms-settings:privacy-graphicscaptureprogrammatic", L""},
    {L"SettingsPagePrivacyGraphicsCaptureWithoutBorder", L"ms-settings:privacy-graphicscapturewithoutborder", L""},
    {L"SettingsPagePrivacyLocation", L"ms-settings:privacy-location", L""},
    {L"SettingsPagePrivacyMessaging", L"ms-settings:privacy-messaging", L""},
    {L"SettingsPagePrivacyMicrophone", L"ms-settings:privacy-microphone", L"Microphone permissions 麦克风权限"},
    {L"SettingsPagePrivacyMotionData", L"ms-settings:privacy-motion", L""},
    {L"SettingsPagePrivacyMusicLibrary", L"ms-settings:privacy-musiclibrary", L""},
    {L"SettingsPagePrivacyNotifications", L"ms-settings:privacy-notifications", L""},
    {L"SettingsPagePrivacyPersonalization", L"ms-settings:privacy-speechtyping", L""},
    {L"SettingsPagePrivacyPhoneCall", L"ms-settings:privacy-phonecalls", L""},
    {L"SettingsPagePrivacyPictures", L"ms-settings:privacy-pictures", L""},
    {L"SettingsPagePrivacyRadios", L"ms-settings:privacy-radios", L""},
    {L"SettingsPagePrivacySIUFSettings", L"ms-settings:privacy-feedback", L""},
    {L"SettingsPagePrivacySpeech", L"ms-settings:privacy-speech", L""},
    {L"SettingsPagePrivacyTasks", L"ms-settings:privacy-tasks", L""},
    {L"SettingsPagePrivacyVideos", L"ms-settings:privacy-videos", L""},
    {L"SettingsPagePrivacyVoiceActivation", L"ms-settings:privacy-voiceactivation", L""},
    {L"SettingsPagePrivacyWebcam", L"ms-settings:privacy-webcam", L"Camera permissions 摄像头权限"},
    {L"SettingsPageRadialController", L"ms-settings:wheel", L""},
    {L"SettingsPageRemoteDesktop", L"ms-settings:remotedesktop", L"Remote desktop 远程桌面"},
    {L"SettingsPageRestoreMusUpdate", L"ms-settings:windowsupdate", L"Windows update 更新"},
    {L"SettingsPageRestoreRestore", L"ms-settings:recovery", L"Recovery reset 恢复 重置"},
    {L"SettingsPageSearchIndex", L"ms-settings:search-moredetails", L"Search index 搜索 索引"},
    {L"SettingsPageSearchPermissionsAndHistory", L"ms-settings:search-permissions", L""},
    {L"SettingsPageSharedExperiences", L"ms-settings:crossdevice", L""},
    {L"SettingsPageSignInOptions", L"ms-settings:signinoptions", L"Sign in password 登录 密码"},
    {L"SettingsPageSpeech", L"ms-settings:speech", L""},
    {L"SettingsPageStart", L"ms-settings:personalization-start", L"Start menu 开始菜单"},
    {L"SettingsPageStartup", L"ms-settings:startupapps", L"Startup 启动应用"},
    {L"SettingsPageStorageSenseAutomaticallyManageStorage", L"ms-settings:storagepolicies", L""},
    {L"SettingsPageStorageSenseStorageOverview", L"ms-settings:storagesense", L"Storage 存储"},
    {L"SettingsPageTaskbar", L"ms-settings:taskbar", L"Taskbar 任务栏"},
    {L"SettingsPageThemes", L"ms-settings:themes", L"Themes 主题"},
    {L"SettingsPageTimeRegionDateTime", L"ms-settings:dateandtime", L"Date time 日期 时间"},
    {L"SettingsPageTimeRegionKeyboard", L"ms-settings:keyboard", L""},
    {L"SettingsPageTimeRegionLanguage", L"ms-settings:regionlanguage", L"Language region 语言 区域"},
    {L"SettingsPageTimeRegionSpelling", L"ms-settings:typing", L""},
    {L"SettingsPageTroubleshoot", L"ms-settings:troubleshoot", L""},
    {L"SettingsPageUsb", L"ms-settings:usb", L""},
    {L"SettingsPageVideo", L"ms-settings:videoplayback", L""},
    {L"SettingsPageSecurityVirusThreat", L"windowsdefender://threat", L"Virus & threat protection 病毒和威胁防护"},
    {L"SettingsPageSecurityDeviceProtection", L"windowsdefender://devicesecurity", L"Device security 设备安全性"},
    {L"SettingsPageWindowsDefender", L"ms-settings:windowsdefender", L"Windows security 安全中心"},
    {L"SettingsPageWorkAccess", L"ms-settings:workplace", L""},
    {L"SettingsPageYourFamilyGroup", L"ms-settings:family-group", L""},
};

const SettingsPage* FindSettingsPage(std::wstring_view page)
{
    const auto* const found = std::ranges::find(kSettingsPages, page, &SettingsPage::page);
    return found == std::end(kSettingsPages) ? nullptr : found;
}

bool CommonTool(const CatalogApp& app)
{
    const auto file = FoldCatalogText(PathFindFileNameW(app.target.c_str()));
    for (const auto* exe : {L"regedit.exe", L"msinfo32.exe", L"msconfig.exe", L"resmon.exe", L"perfmon.exe", L"cleanmgr.exe", L"dfrgui.exe", L"mdsched.exe",
                            L"systempropertiesadvanced.exe", L"systempropertiesprotection.exe", L"optionalfeatures.exe"})
        if (file == exe)
            return true;
    if (file == L"rundll32.exe")
        return FoldCatalogText(app.args) == L"sysdm.cpl,editenvironmentvariables";
    const auto args = FoldCatalogText(app.args);
    constexpr const wchar_t* kConsoleFiles[] = {L"services.msc", L"eventvwr.msc", L"compmgmt.msc", L"taskschd.msc", L"wf.msc", L"devmgmt.msc", L"diskmgmt.msc"};
    return std::ranges::any_of(kConsoleFiles, [&](const wchar_t* msc) { return file == msc || (file == L"mmc.exe" && args.find(msc) != std::wstring::npos); });
}

std::wstring SearchIdentity(const CatalogApp& app)
{
    const auto target = NormalizeCatalogPath(app.target);
    const auto aumid = FoldCatalogText(app.aumid);
    const auto workDir = NormalizeCatalogPath(ResolveCatalogWorkingDir(app.workDir, app.target.empty() ? app.id : app.target, true));
    // A desktop shortcut's AUMID is window identity metadata; its target is
    // what also identifies the equivalent search-only system action.
    if (!aumid.empty() && (app.searchOnly || target.empty()))
        return aumid + L"\n" + app.args + L"\n" + workDir;
    return (target.empty() ? NormalizeCatalogPath(app.id) : target) + L"\n" + app.args + L"\n" + workDir;
}

bool IsFallbackSearchEntry(const CatalogApp& app) { return app.searchOnly && IsCatalogDrivePath(app.id) && FoldCatalogText(app.id).ends_with(L".exe"); }

} // namespace

std::wstring MainSettingsAliases(std::wstring_view page)
{
    const SettingsPage* found = FindSettingsPage(page);
    return found ? std::wstring(found->aliases) : std::wstring();
}

std::vector<std::wstring> SettingsPagesWithUri()
{
    std::vector<std::wstring> pages;
    for (const SettingsPage& entry : kSettingsPages)
        pages.emplace_back(entry.page);
    return pages;
}

std::wstring SettingsPageUri(std::wstring_view page)
{
    const SettingsPage* found = FindSettingsPage(page);
    return found ? std::wstring(found->uri) : std::wstring();
}

// Windows' own lists, whole: the settings pages it opens by a public URI, every Control Panel item, every
// Windows Tools shortcut and its places (This PC, Recycle Bin...); of the classic tasks, the common tools.
bool IsPrimarySystemSearchApp(const CatalogApp& app)
{
    if (!app.searchOnly)
        return true;
    if (app.id.starts_with(L"system-setting:"))
        return IsSettingsUri(app.target) || CommonTool(app);
    if (app.id.starts_with(L"::{") || app.id.starts_with(L"shell:") || FoldCatalogText(app.id).ends_with(L".lnk"))
        return true;
    return CommonTool(app);
}

void DeduplicateSystemSearchResults(std::vector<CatalogApp>& apps)
{
    std::set<std::wstring> seen;
    std::set<std::wstring> indexed;
    // Ordinary shortcuts remain distinct, but represent their system aliases
    // even when a matching alias sorted ahead of them.
    for (const auto& app : apps)
        if (!app.searchOnly)
            seen.insert(SearchIdentity(app));
        else if (!IsFallbackSearchEntry(app))
            indexed.insert(SearchIdentity(app));
    std::erase_if(apps, [&](const auto& app) {
        if (!app.searchOnly)
            return false;
        const auto identity = SearchIdentity(app);
        // Keep Windows' localized XML, Shell or shortcut name when a synthetic
        // executable recovery entry happens to sort ahead of it.
        return (IsFallbackSearchEntry(app) && indexed.contains(identity)) || !seen.insert(identity).second;
    });
}

void FilterHiddenSystemSearchResults(std::vector<CatalogApp>& results, const std::vector<CatalogApp>& fullCatalog, const std::vector<std::wstring>& hiddenIds)
{
    if (hiddenIds.empty())
        return;
    const std::set<std::wstring> hidden(hiddenIds.begin(), hiddenIds.end());
    std::set<std::wstring> identities;
    for (const auto& app : fullCatalog)
        if (hidden.contains(app.id))
            identities.insert(SearchIdentity(app));
    std::erase_if(results, [&](const auto& app) { return hidden.contains(app.id) || (app.searchOnly && identities.contains(SearchIdentity(app))); });
}

} // namespace atrium
