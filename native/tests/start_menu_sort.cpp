#include "ui/start_menu_sort.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

using namespace atrium;

namespace {

struct TestTile {
    std::wstring name;
    bool folder = false;
};

struct TestRow {
    wchar_t letter = 0;
    int folder = -1;
    CatalogApp app;
};

std::wstring RowName(const std::vector<TestTile>& tiles, const TestRow& row)
{
    if (row.letter)
        return row.letter == kStartMenuHiddenHead ? L"[HIDDEN]" : std::wstring(1, row.letter);
    return row.folder >= 0 ? tiles[size_t(row.folder)].name : row.app.name;
}

int IndexOfRow(const std::vector<TestTile>& tiles, const std::vector<TestRow>& rows, const std::wstring& targetName, int expectedFolder = -2,
               const std::wstring& expectedId = L"")
{
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].letter)
            continue;
        if (expectedFolder != -2 && rows[i].folder != expectedFolder)
            continue;
        if (!expectedId.empty() && rows[i].app.id != expectedId)
            continue;
        if (RowName(tiles, rows[i]) == targetName)
            return int(i);
    }
    return -1;
}

TEST(StartMenuSortTest, IndexLetters)
{
    EXPECT_EQ(IndexLetter(L"  alpha"), L'A') << "leading whitespace skipped and lowercase uppercased";
    EXPECT_EQ(IndexLetter(L"\uFF3Aebra"), L'Z') << "full-width Latin maps to ASCII uppercase";
    EXPECT_EQ(IndexLetter(L"7-Zip"), L'#') << "digit maps to #";
    EXPECT_EQ(IndexLetter(L""), L'#') << "empty name maps to #";
    EXPECT_EQ(IndexLetter(L"\u5fae\u4fe1"), L'W') << "Chinese name maps to Pinyin initial";
}

TEST(StartMenuSortTest, LargeMixedSort)
{
    const std::vector<TestTile> tiles = {
        {L"7-Zip", true},
        {L"Alpha Tools", true},
        {L"App 3", true},
        {L"Dev Suite", true},
        {L"Shared Name", true},
        {L"Utilities", true},
        {L"\u5de5\u5177\u7bb1", true}, // 工具箱 (G)
        {L"\u529e\u516c\u8f6f\u4ef6", true}, // 办公软件 (B)
        {L"NonFolderTile", false},
    };

    std::vector<CatalogApp> apps;
    auto addApp = [&](const std::wstring& name, const std::wstring& id) {
        CatalogApp a;
        a.name = name;
        a.id = id;
        apps.push_back(std::move(a));
    };

    // > 64 total entries in unsorted order so std::ranges::stable_sort exercises merge buffer moves.
    addApp(L"Zed", L"zed");
    addApp(L"App 10", L"app10");
    addApp(L"App 2", L"app2");
    addApp(L"app 20", L"app20");
    addApp(L"App 1", L"app1");
    addApp(L"Archive", L"archive");
    addApp(L"Shared Name", L"shared_app_1");
    addApp(L"Shared Name", L"shared_app_2");
    addApp(L"1Password", L"1password");
    addApp(L"3D Viewer", L"3dviewer");
    addApp(L"\u5fae\u4fe1", L"wechat");       // 微信 (W)
    addApp(L"\u7f51\u6613\u4e91\u97f3\u4e50", L"netease"); // 网易云音乐 (W)
    addApp(L"\u652f\u4ed8\u5b9d", L"alipay"); // 支付宝 (Z)
    addApp(L"\u9489\u9489", L"dingtalk");     // 钉钉 (D)
    addApp(L"\u817e\u8baf\u4f1a\u8bae", L"meeting"); // 腾讯会议 (T)
    addApp(L"Hidden 10", L"hid10");
    addApp(L"Hidden 2", L"hid2");

    for (int i = 60; i >= 1; --i) {
        const wchar_t letter = static_cast<wchar_t>(L'B' + (i % 24));
        addApp(std::wstring(1, letter) + L" Item " + std::to_wstring(i), L"bulk_" + std::to_wstring(i));
    }

    const std::vector<std::wstring> hiddenIds = {L"hid10", L"hid2"};
    const std::vector<TestRow> rows =
        BuildStartMenuAllAppsRows<TestRow>(tiles, apps, [&](const std::wstring& id) { return std::ranges::find(hiddenIds, id) != hiddenIds.end(); });

    // Collect every non-heading entry in order and verify strict non-decreasing sort invariant.
    std::vector<std::pair<wchar_t, std::wstring>> sortedItems;
    std::vector<std::wstring> hiddenNames;
    bool inHidden = false;
    wchar_t prevHeading = 0;
    for (const TestRow& row : rows) {
        if (row.letter) {
            if (row.letter == kStartMenuHiddenHead) {
                inHidden = true;
                continue;
            }
            EXPECT_FALSE(inHidden) << "no letter headings appear after hidden heading";
            if (prevHeading)
                EXPECT_LT(StartMenuLetterRank(prevHeading), StartMenuLetterRank(row.letter)) << "letter headings are strictly ordered (# then A..Z)";
            prevHeading = row.letter;
            continue;
        }
        const std::wstring name = RowName(tiles, row);
        if (inHidden)
            hiddenNames.push_back(name);
        else
            sortedItems.emplace_back(prevHeading, name);
    }

    EXPECT_EQ(sortedItems.size(), 83u) << "all 8 non-empty folders and 75 visible apps appear";
    EXPECT_EQ(hiddenNames, (std::vector<std::wstring>{L"Hidden 2", L"Hidden 10"})) << "hidden apps sort with natural digit order";

    for (size_t i = 1; i < sortedItems.size(); ++i) {
        const auto& [prevLetter, prevName] = sortedItems[i - 1];
        const auto& [curLetter, curName] = sortedItems[i];
        if (prevLetter != curLetter) {
            EXPECT_LT(StartMenuLetterRank(prevLetter), StartMenuLetterRank(curLetter)) << "letters strictly increase across groups";
        } else {
            EXPECT_FALSE(CompareStartMenuAppNames(curName, prevName)) << "within-letter entries are non-decreasing under CompareStartMenuAppNames";
        }
    }

    const int i1p = IndexOfRow(tiles, rows, L"1Password");
    const int i3d = IndexOfRow(tiles, rows, L"3D Viewer");
    const int i7z = IndexOfRow(tiles, rows, L"7-Zip");
    const int iApp1 = IndexOfRow(tiles, rows, L"App 1");
    const int iApp2 = IndexOfRow(tiles, rows, L"App 2");
    const int iApp3 = IndexOfRow(tiles, rows, L"App 3");
    const int iApp10 = IndexOfRow(tiles, rows, L"App 10");
    const int iApp20 = IndexOfRow(tiles, rows, L"app 20");
    const int iAlpha = IndexOfRow(tiles, rows, L"Alpha Tools");
    const int iArchive = IndexOfRow(tiles, rows, L"Archive");
    const int iSharedFolder = IndexOfRow(tiles, rows, L"Shared Name", 4);
    const int iSharedApp1 = IndexOfRow(tiles, rows, L"Shared Name", -1, L"shared_app_1");
    const int iSharedApp2 = IndexOfRow(tiles, rows, L"Shared Name", -1, L"shared_app_2");

    EXPECT_GE(i1p, 0) << "# group precedes A and sorts numerically";
    EXPECT_GT(i3d, i1p) << "# group precedes A and sorts numerically";
    EXPECT_GT(i7z, i3d) << "# group precedes A and sorts numerically";
    EXPECT_GT(iAlpha, i7z) << "# group precedes A and sorts numerically";
    EXPECT_LT(iAlpha, iApp1) << "mixed folders and apps under A sort naturally with digits as numbers";
    EXPECT_LT(iApp1, iApp2) << "mixed folders and apps under A sort naturally with digits as numbers";
    EXPECT_LT(iApp2, iApp3) << "mixed folders and apps under A sort naturally with digits as numbers";
    EXPECT_LT(iApp3, iApp10) << "mixed folders and apps under A sort naturally with digits as numbers";
    EXPECT_LT(iApp10, iApp20) << "mixed folders and apps under A sort naturally with digits as numbers";
    EXPECT_LT(iApp20, iArchive) << "mixed folders and apps under A sort naturally with digits as numbers";
    EXPECT_GE(iSharedFolder, 0) << "stable_sort preserves relative order of folder and apps sharing a name";
    EXPECT_LT(iSharedFolder, iSharedApp1) << "stable_sort preserves relative order of folder and apps sharing a name";
    EXPECT_LT(iSharedApp1, iSharedApp2) << "stable_sort preserves relative order of folder and apps sharing a name";
    EXPECT_EQ(IndexOfRow(tiles, rows, L"NonFolderTile"), -1) << "non-folder tiles are excluded from All apps folder rows";
}

TEST(StartMenuSortTest, AllAppsFiltersUninstallersAndKeepsControlPanel)
{
    const std::vector<TestTile> tiles;
    CatalogApp controlPanel{L"\u63a7\u5236\u9762\u677f", L"::{26EE0668-A00A-44D7-9371-BEB064C98683}", L"", L"", L""};
    CatalogApp realControlPanel{L"\u63a7\u5236\u9762\u677f", L"Microsoft.Windows.ControlPanel", L"", L"::{5399E694-6CE5-4D6C-8FCE-1D8870FDCBA0}", L""};
    CatalogApp realExplorer{L"\u6587\u4ef6\u8d44\u6e90\u7ba1\u7406\u5668", L"Microsoft.Windows.Explorer", L"", L"::{52205FD8-5DFB-447D-801A-D0B52F2E83E1}",
                            L""};
    CatalogApp realRunDialog{L"\u8fd0\u884c", L"Microsoft.Windows.Shell.RunDialog", L"", L"::{2559A1F3-21D7-11D4-BDAF-00C04F60B9F0}", L""};
    CatalogApp servicesMsc{L"\u670d\u52a1", L"C:\\ProgramData\\Microsoft\\Windows\\Start Menu\\Programs\\Administrative Tools\\services.lnk", L"",
                           L"C:\\Windows\\System32\\services.msc", L""};
    CatalogApp controlPanelSubItem{L"Sound", L"::{26EE0668-A00A-44D7-9371-BEB064C98683}\\0\\sound", L"", L"", L""};
    controlPanelSubItem.searchOnly = true;
    const CatalogApp baiduApp{L"\u767e\u5ea6\u7f51\u76d8", L"C:\\Start\\BaiduNetdisk.lnk", L"", L"C:\\Program Files\\Baidu\\BaiduNetdisk.exe", L""};
    const CatalogApp baiduUninstaller{L"\u5378\u8f7d\u767e\u5ea6\u7f51\u76d8", L"C:\\Start\\uninst.lnk", L"", L"C:\\Program Files\\Baidu\\uninst.exe", L""};
    const CatalogApp englishUninstaller{L"Uninstall Foo", L"C:\\Start\\UninstallFoo.lnk", L"", L"C:\\Program Files\\Foo\\foo.exe", L""};
    const CatalogApp webShortcut{L"Project Site", L"https://example.com", L"", L"", L""};
    const CatalogApp docShortcut{L"User Guide", L"C:\\Start\\Guide.pdf", L"", L"C:\\Docs\\Guide.pdf", L""};
    const CatalogApp helpShortcut{L"Foo Help", L"C:\\Start\\FooHelp.lnk", L"", L"C:\\Program Files\\Foo\\foo.exe", L""};

    EXPECT_TRUE(IsStartMenuAllAppsEntry(controlPanel)) << "Control Panel (::{...}) must stay in All apps";
    EXPECT_TRUE(IsStartMenuAllAppsEntry(realControlPanel)) << "real AppsFolder Control Panel (target=::{...}) must stay in All apps";
    EXPECT_TRUE(IsStartMenuAllAppsEntry(realExplorer)) << "real AppsFolder File Explorer (target=::{...}) must stay in All apps";
    EXPECT_TRUE(IsStartMenuAllAppsEntry(realRunDialog)) << "real AppsFolder Run dialog (target=::{...}) must stay in All apps";
    EXPECT_TRUE(IsStartMenuAllAppsEntry(servicesMsc)) << ".msc system tools must stay in All apps";
    EXPECT_FALSE(AppCatalog::IsLaunchable(realControlPanel)) << "Launchpad keeps excluding ::{...} target entries to avoid duplicate Control Panel";
    EXPECT_TRUE(IsStartMenuAllAppsEntry(baiduApp)) << "ordinary desktop app stays in All apps";
    EXPECT_FALSE(IsStartMenuAllAppsEntry(controlPanelSubItem)) << "search-only Control Panel item stays out of All apps";
    EXPECT_FALSE(IsStartMenuAllAppsEntry(baiduUninstaller)) << "Chinese uninstaller must be filtered from All apps";
    EXPECT_FALSE(IsStartMenuAllAppsEntry(englishUninstaller)) << "English uninstaller must be filtered from All apps";
    EXPECT_FALSE(IsStartMenuAllAppsEntry(webShortcut)) << "web shortcut must be filtered from All apps";
    EXPECT_FALSE(IsStartMenuAllAppsEntry(docShortcut)) << "document shortcut must be filtered from All apps";
    EXPECT_FALSE(IsStartMenuAllAppsEntry(helpShortcut)) << "help shortcut must be filtered from All apps";

    const std::vector<CatalogApp> apps = {controlPanel,       controlPanelSubItem, baiduApp,    baiduUninstaller,
                                          englishUninstaller, webShortcut,         docShortcut, helpShortcut};
    const std::vector<TestRow> rows = BuildStartMenuAllAppsRows<TestRow>(tiles, apps, [](const std::wstring&) { return false; });

    EXPECT_GE(IndexOfRow(tiles, rows, controlPanel.name, -1, controlPanel.id), 0) << "Control Panel appears in All apps rows";
    EXPECT_GE(IndexOfRow(tiles, rows, baiduApp.name, -1, baiduApp.id), 0) << "ordinary app appears in All apps rows";
    EXPECT_EQ(IndexOfRow(tiles, rows, baiduUninstaller.name), -1) << "uninstaller does not appear in All apps rows";
    EXPECT_EQ(IndexOfRow(tiles, rows, englishUninstaller.name), -1);
    EXPECT_EQ(IndexOfRow(tiles, rows, webShortcut.name), -1);
    EXPECT_EQ(IndexOfRow(tiles, rows, docShortcut.name), -1);
    EXPECT_EQ(IndexOfRow(tiles, rows, helpShortcut.name), -1);
    EXPECT_EQ(IndexOfRow(tiles, rows, controlPanelSubItem.name), -1);
}

} // namespace
