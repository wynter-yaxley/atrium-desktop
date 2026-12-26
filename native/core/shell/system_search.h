// Windows settings/tool discovery, search scope, stable identities, and launch plans.
#pragma once

#include "shell/app_catalog.h"
#include "shell/shell_launch.h"

#include <objidl.h>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace atrium {

// Built on AppCatalog's STA worker; never read Windows' search files while typing.
std::vector<CatalogApp> ReadSystemSearchApps();
void MergeSystemSearchApps(std::vector<CatalogApp>& apps, const std::vector<CatalogApp>& extra);
LaunchRequest CatalogLaunchRequest(const CatalogApp& app);
std::wstring SystemSearchIconTarget(const CatalogApp& app);
std::wstring MainSettingsAliases(std::wstring_view page);
inline bool IsSettingsUri(std::wstring_view target) { return target.starts_with(L"ms-settings:") || target.starts_with(L"windowsdefender://"); }
// A settings page's launch URI, or empty when it has none (such a page is not offered).
std::wstring SettingsPageUri(std::wstring_view page);
// Every page given a public URI (kSettingsPages), for system_search_probe's maintenance report.
std::vector<std::wstring> SettingsPagesWithUri();
bool IsPrimarySystemSearchApp(const CatalogApp& app);
void DeduplicateSystemSearchResults(std::vector<CatalogApp>& apps);
// A hidden result also hides its equivalent system aliases, including aliases
// whose hidden representative did not match the current query.
void FilterHiddenSystemSearchResults(std::vector<CatalogApp>& results, const std::vector<CatalogApp>& fullCatalog, const std::vector<std::wstring>& hiddenIds);

namespace system_search_detail {
inline constexpr wchar_t kSettingsApp[] = L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel";
struct SettingNames {
    bool available = false;
    // The first string is the localized display name. Broad OS synonyms are not imported.
    std::map<std::wstring, std::vector<std::wstring>> entries;
};
SettingNames ReadSettingNames();
// pages, when given, receives every settings page Windows indexes and names (with or without a public URI).
std::vector<CatalogApp> ReadSettingsXml(IStream* stream, const SettingNames& names, const std::wstring& windowsDirectory,
                                        std::map<std::wstring, std::wstring>* pages = nullptr);
std::vector<CatalogApp> ReadWindowsSettings(std::map<std::wstring, std::wstring>* pages = nullptr);
} // namespace system_search_detail
} // namespace atrium
