#include "settings.h"
#include "shell/logon_task.h"
#include "shell/system_chrome.h"
#include "ui/stage_manager.h"

#include <gtest/gtest.h>
#include <windows.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

struct TempDir {
    fs::path path;
    explicit TempDir(const wchar_t* prefix)
    {
        static std::atomic<uint64_t> nextSeq{0};
        wchar_t base[MAX_PATH]{};
        GetTempPathW(MAX_PATH, base);
        path = fs::path(base) /
               (std::wstring(prefix) + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++nextSeq));
        std::error_code ec;
        fs::create_directories(path, ec);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

std::string ReadBytes(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    if (!in)
        return {};
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool WriteBytes(const fs::path& p, const std::string& data)
{
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out.write(data.data(), std::streamsize(data.size()));
    return out.good();
}

std::vector<fs::path> ListFiles(const fs::path& dir)
{
    std::vector<fs::path> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!ec && entry.is_regular_file(ec))
            out.push_back(entry.path());
    }
    return out;
}

bool HasTmpFiles(const fs::path& dir)
{
    return std::ranges::any_of(ListFiles(dir), [](const fs::path& p) { return p.extension() == L".tmp"; });
}

std::vector<fs::path> ListCorruptBackups(const fs::path& dir)
{
    std::vector<fs::path> out;
    for (const auto& p : ListFiles(dir)) {
        const std::wstring name = p.filename().wstring();
        if (name.starts_with(L"settings.corrupt.") && name.ends_with(L".json"))
            out.push_back(p);
    }
    return out;
}

bool JsonFlag(const winrt::Windows::Data::Json::JsonObject& o, const wchar_t* key)
{
    return o.HasKey(key) && o.GetNamedValue(key).ValueType() == winrt::Windows::Data::Json::JsonValueType::Boolean && o.GetNamedBoolean(key);
}

std::wstring JsonText(const winrt::Windows::Data::Json::JsonObject& o, const wchar_t* key)
{
    if (o.HasKey(key) && o.GetNamedValue(key).ValueType() == winrt::Windows::Data::Json::JsonValueType::String)
        return std::wstring(o.GetNamedString(key));
    return {};
}

bool ParseJsonFile(const fs::path& p, winrt::Windows::Data::Json::JsonObject& out)
{
    const std::wstring raw = atrium::ReadTextFile(p.wstring());
    return !raw.empty() && winrt::Windows::Data::Json::JsonObject::TryParse(raw, out);
}

bool SamePlan(const atrium::StartupPlan& a, const atrium::StartupPlan& b)
{
    return a.ok == b.ok && a.removeTask == b.removeTask && a.writeRun == b.writeRun && a.deleteRun == b.deleteRun && a.createTask == b.createTask;
}

TEST(PersistenceRecoveryTest, WriteTextFile)
{
    const TempDir temp(L"atrium-persist-");
    const fs::path dir = temp.path / L"write";
    fs::create_directories(dir);
    const fs::path target = dir / L"sample.txt";
    EXPECT_TRUE(atrium::WriteTextFile(target.wstring(), L"hello \u4e2d\u6587 1")) << "WriteTextFile writes initial UTF-8 text";
    EXPECT_TRUE(atrium::WriteTextFile(target.wstring(), L"hello \u4e2d\u6587 2")) << "WriteTextFile overwrites atomically";
    EXPECT_EQ(atrium::ReadTextFile(target.wstring()), L"hello \u4e2d\u6587 2") << "ReadTextFile reads overwritten UTF-8 text";
    EXPECT_FALSE(HasTmpFiles(dir)) << "WriteTextFile leaves no .tmp files on success";

    const fs::path dirTarget = dir / L"occupied_dir";
    fs::create_directories(dirTarget);
    SetLastError(ERROR_SUCCESS);
    EXPECT_FALSE(atrium::WriteTextFile(dirTarget.wstring(), L"fail")) << "WriteTextFile fails when MoveFileExW target is an existing directory";
    EXPECT_NE(GetLastError(), static_cast<DWORD>(ERROR_SUCCESS)) << "WriteTextFile preserves Win32 error code on MoveFileExW failure";
    EXPECT_FALSE(HasTmpFiles(dir)) << "WriteTextFile cleans up .tmp when MoveFileExW fails";
}

TEST(PersistenceRecoveryTest, SettingsCorruptAndFuture)
{
    const TempDir temp(L"atrium-persist-");
    const fs::path dir = temp.path / L"settings";
    fs::create_directories(dir);
    const fs::path cfg = dir / L"settings.json";

    const std::string corruptBytes = "{broken-first";
    EXPECT_TRUE(WriteBytes(cfg, corruptBytes)) << "write corrupt fixture";
    atrium::SettingsFileState state = atrium::SettingsFileState::Missing;
    bool backupOk = false;
    atrium::Settings loaded = atrium::LoadSettingsFrom(cfg.wstring(), &state, &backupOk);
    EXPECT_EQ(state, atrium::SettingsFileState::Corrupt) << "LoadSettingsFrom detects corrupt JSON and backs it up";
    EXPECT_TRUE(backupOk) << "LoadSettingsFrom detects corrupt JSON and backs it up";
    EXPECT_EQ(loaded.height, atrium::Settings{}.height) << "LoadSettingsFrom returns default settings for corrupt JSON";
    EXPECT_EQ(ReadBytes(cfg), corruptBytes) << "LoadSettingsFrom keeps original corrupt file until overwrite";
    const auto backups1 = ListCorruptBackups(dir);
    ASSERT_EQ(backups1.size(), 1u) << "corrupt backup preserves exact original bytes";
    EXPECT_EQ(ReadBytes(backups1[0]), corruptBytes) << "corrupt backup preserves exact original bytes";
    loaded = atrium::LoadSettingsFrom(cfg.wstring(), &state, &backupOk);
    EXPECT_EQ(state, atrium::SettingsFileState::Corrupt) << "repeated LoadSettingsFrom on unchanged corrupt file deduplicates backup";
    EXPECT_TRUE(backupOk) << "repeated LoadSettingsFrom on unchanged corrupt file deduplicates backup";
    EXPECT_EQ(ListCorruptBackups(dir).size(), 1u) << "repeated LoadSettingsFrom on unchanged corrupt file deduplicates backup";

    atrium::Settings modified;
    modified.height = 72;
    std::wstring error;
    for (int i = 0; i < 4; ++i) {
        const std::string payload = "{broken-round-" + std::to_string(i);
        EXPECT_TRUE(WriteBytes(cfg, payload)) << "write corrupt file before SaveSettingsTo";
        bool startupChanged = false;
        EXPECT_TRUE(atrium::SaveSettingsTo(cfg.wstring(), modified, &error, {}, &startupChanged)) << "SaveSettingsTo backs up corrupt file and saves";
        EXPECT_FALSE(startupChanged) << "SaveSettingsTo backs up corrupt file and saves";
        EXPECT_TRUE(error.empty()) << "SaveSettingsTo leaves error empty on success";
    }
    const auto backupsN = ListCorruptBackups(dir);
    EXPECT_EQ(backupsN.size(), 3u) << "corrupt backups are capped at 3 files in the directory";
    EXPECT_EQ(atrium::LoadSettingsFrom(cfg.wstring(), &state).height, 72) << "saved valid settings reload cleanly";
    EXPECT_EQ(state, atrium::SettingsFileState::Valid) << "saved valid settings reload cleanly";

    atrium::Settings startupFlipped = modified;
    startupFlipped.startOnLogin = !modified.startOnLogin;
    bool startupChanged = false;
    EXPECT_TRUE(atrium::SaveSettingsTo(cfg.wstring(), startupFlipped, &error, {}, &startupChanged))
        << "SaveSettingsTo reports startupChanged when startOnLogin changes";
    EXPECT_TRUE(startupChanged) << "SaveSettingsTo reports startupChanged when startOnLogin changes";
    EXPECT_TRUE(atrium::SaveSettingsTo(cfg.wstring(), startupFlipped, &error, {}, &startupChanged))
        << "SaveSettingsTo clears startupChanged when startOnLogin is unchanged";
    EXPECT_FALSE(startupChanged) << "SaveSettingsTo clears startupChanged when startOnLogin is unchanged";
    atrium::Settings startupModeFlipped = modified;
    startupModeFlipped.startOnLogin = true;
    startupModeFlipped.startupMode = L"run";
    EXPECT_TRUE(atrium::SaveSettingsTo(cfg.wstring(), startupModeFlipped, &error, {}, &startupChanged)) << "SaveSettingsTo baseline for startupMode change";
    startupModeFlipped.startupMode = L"task";
    EXPECT_TRUE(atrium::SaveSettingsTo(cfg.wstring(), startupModeFlipped, &error, {}, &startupChanged))
        << "SaveSettingsTo reports startupChanged when startupMode changes while startOnLogin is true";
    EXPECT_TRUE(startupChanged) << "SaveSettingsTo reports startupChanged when startupMode changes while startOnLogin is true";
    EXPECT_TRUE(atrium::SaveSettingsTo(cfg.wstring(), startupModeFlipped, &error, {}, &startupChanged))
        << "SaveSettingsTo clears startupChanged when startupMode is unchanged";
    EXPECT_FALSE(startupChanged) << "SaveSettingsTo clears startupChanged when startupMode is unchanged";
    atrium::Settings disabledModeFlipped = startupModeFlipped;
    disabledModeFlipped.startOnLogin = false;
    EXPECT_TRUE(atrium::SaveSettingsTo(cfg.wstring(), disabledModeFlipped, &error, {}, &startupChanged))
        << "SaveSettingsTo reports startupChanged when disabling startOnLogin";
    EXPECT_TRUE(startupChanged) << "SaveSettingsTo reports startupChanged when disabling startOnLogin";
    disabledModeFlipped.startupMode = L"run";
    EXPECT_TRUE(atrium::SaveSettingsTo(cfg.wstring(), disabledModeFlipped, &error, {}, &startupChanged))
        << "SaveSettingsTo ignores startupMode changes while startOnLogin is false";
    EXPECT_FALSE(startupChanged) << "SaveSettingsTo ignores startupMode changes while startOnLogin is false";

    const std::string lockedCorrupt = "{broken-backup-must-fail";
    EXPECT_TRUE(WriteBytes(cfg, lockedCorrupt)) << "write corrupt file for backup failure test";
    EXPECT_FALSE(atrium::SaveSettingsTo(cfg.wstring(), modified, &error, [](const std::wstring&) { return false; }))
        << "SaveSettingsTo refuses overwrite when corrupt backup fails";
    EXPECT_FALSE(error.empty()) << "SaveSettingsTo sets clear error when corrupt backup fails";
    EXPECT_EQ(ReadBytes(cfg), lockedCorrupt) << "SaveSettingsTo preserves corrupt original bytes when backup fails";

    const std::string futureJson = R"({"version":99,"height":80,"futureNested":{"k":"v"}})";
    EXPECT_TRUE(WriteBytes(cfg, futureJson)) << "write future-version fixture";
    loaded = atrium::LoadSettingsFrom(cfg.wstring(), &state, &backupOk);
    EXPECT_EQ(state, atrium::SettingsFileState::FutureVersion) << "LoadSettingsFrom reads compatible fields from future version read-only";
    EXPECT_EQ(loaded.height, 80) << "LoadSettingsFrom reads compatible fields from future version read-only";
    modified.height = 44;
    EXPECT_FALSE(atrium::SaveSettingsTo(cfg.wstring(), modified, &error)) << "SaveSettingsTo refuses to overwrite future version";
    EXPECT_FALSE(error.empty()) << "SaveSettingsTo sets clear error when refusing future version";
    EXPECT_EQ(ReadBytes(cfg), futureJson) << "SaveSettingsTo preserves future-version file byte-for-byte";
    EXPECT_FALSE(atrium::BackupCorruptSettings((dir / L"missing.json").wstring(), 3)) << "BackupCorruptSettings fails on missing file";
    EXPECT_FALSE(HasTmpFiles(dir)) << "settings tests leave no .tmp files";
}

TEST(PersistenceRecoveryTest, StageState)
{
    std::wstring saved;
    int calls = 0;
    bool failNext = true;
    auto writer = [&](const std::wstring& text) {
        ++calls;
        if (failNext)
            return false;
        return !text.empty();
    };
    const std::wstring payload = LR"({"parked":[{"hwnd":1,"key":"a.exe|1"}],"sets":[["a.exe|1"]]})";
    EXPECT_FALSE(atrium::SaveStageState(payload, saved, writer)) << "SaveStageState returns false when writer fails";
    EXPECT_TRUE(saved.empty()) << "SaveStageState does not advance saved_ on failure";
    EXPECT_EQ(calls, 1) << "SaveStageState does not advance saved_ on failure";
    failNext = false;
    EXPECT_TRUE(atrium::SaveStageState(payload, saved, writer)) << "SaveStageState retries identical content after failure";
    EXPECT_EQ(saved, payload) << "SaveStageState advances saved_ after retry succeeds";
    EXPECT_EQ(calls, 2) << "SaveStageState advances saved_ after retry succeeds";
    EXPECT_TRUE(atrium::SaveStageState(payload, saved, writer)) << "SaveStageState skips unchanged content after success";
    EXPECT_EQ(calls, 2) << "SaveStageState skips unchanged content after success";
    const std::wstring emptyState = LR"({"parked":[],"sets":[]})";
    EXPECT_TRUE(atrium::SaveStageState(emptyState, saved, writer)) << "SaveStageState writes empty restored state";
    EXPECT_EQ(saved, emptyState) << "SaveStageState writes empty restored state";
    EXPECT_EQ(calls, 3) << "SaveStageState writes empty restored state";
    failNext = true;
    EXPECT_FALSE(atrium::SaveStageState(payload, saved, writer)) << "consecutive SaveStageState failures do not wedge";
    EXPECT_FALSE(atrium::SaveStageState(L"other", saved, writer)) << "consecutive SaveStageState failures do not wedge";
    failNext = false;
    EXPECT_TRUE(atrium::SaveStageState(payload, saved, writer)) << "SaveStageState recovers cleanly after consecutive failures";
    EXPECT_EQ(saved, payload) << "SaveStageState recovers cleanly after consecutive failures";
    EXPECT_EQ(calls, 6) << "SaveStageState recovers cleanly after consecutive failures";
}

TEST(PersistenceRecoveryTest, SystemChromeTaskbar)
{
    using namespace atrium;
    std::vector<std::string> events;
    bool saveShouldSucceed = false;
    bool setAutoHideShouldSucceed = true;
    int setAutoHideCount = 0;
    int hideCount = 0;
    int showCount = 0;
    int watchCount = 0;
    int stopWatchCount = 0;
    ChromeRecord lastRecord;
    TaskbarChromeState state;
    TaskbarChromeOps ops{
        .queryAutoHide = []() -> std::optional<bool> { return false; },
        .setAutoHide =
            [&](bool on) {
                ++setAutoHideCount;
                events.emplace_back(on ? "setAutoHide(true)" : "setAutoHide(false)");
                return setAutoHideShouldSucceed;
            },
        .hasShellTaskbar = [] { return true; },
        .hideTaskbars =
            [&] {
                ++hideCount;
                events.emplace_back("hideTaskbars");
            },
        .showTaskbars =
            [&] {
                ++showCount;
                events.emplace_back("showTaskbars");
            },
        .watch =
            [&] {
                ++watchCount;
                events.emplace_back("watch");
            },
        .stopWatch =
            [&] {
                ++stopWatchCount;
                events.emplace_back("stopWatch");
            },
        .scheduleRefit = [&] { events.emplace_back("scheduleRefit"); },
        .setHidden = [&](bool h) { events.emplace_back(h ? "setHidden(true)" : "setHidden(false)"); },
        .saveRecord =
            [&](const ChromeRecord& rec) {
                lastRecord = rec;
                events.emplace_back("saveRecord");
                return saveShouldSucceed;
            },
    };

    ApplyTaskbarHidden(true, state, {}, ops);
    EXPECT_FALSE(state.hidden) << "hide aborted when SaveRecord fails";
    EXPECT_FALSE(state.autoHideOurs) << "hide aborted when SaveRecord fails";
    EXPECT_EQ(setAutoHideCount, 0) << "no taskbar or auto-hide mutation when SaveRecord fails";
    EXPECT_EQ(hideCount, 0) << "no taskbar or auto-hide mutation when SaveRecord fails";
    EXPECT_EQ(watchCount, 0) << "no taskbar or auto-hide mutation when SaveRecord fails";

    events.clear();
    saveShouldSucceed = true;
    ApplyTaskbarHidden(true, state, {}, ops);
    EXPECT_TRUE(state.hidden) << "hide succeeds when SaveRecord succeeds";
    EXPECT_TRUE(state.autoHideOurs) << "hide succeeds when SaveRecord succeeds";
    EXPECT_TRUE(lastRecord.taskbarHidden) << "SaveRecord received intended taskbar + autoHide record";
    EXPECT_TRUE(lastRecord.autoHide) << "SaveRecord received intended taskbar + autoHide record";
    const auto saveIt = std::ranges::find(events, "saveRecord");
    const auto autoIt = std::ranges::find(events, "setAutoHide(true)");
    const auto hideIt = std::ranges::find(events, "hideTaskbars");
    EXPECT_NE(saveIt, events.end()) << "SaveRecord executes strictly before SetAutoHide and HideTaskbars";
    EXPECT_NE(autoIt, events.end()) << "SaveRecord executes strictly before SetAutoHide and HideTaskbars";
    EXPECT_NE(hideIt, events.end()) << "SaveRecord executes strictly before SetAutoHide and HideTaskbars";
    EXPECT_LT(saveIt, autoIt) << "SaveRecord executes strictly before SetAutoHide and HideTaskbars";
    EXPECT_LT(saveIt, hideIt) << "SaveRecord executes strictly before SetAutoHide and HideTaskbars";

    events.clear();
    saveShouldSucceed = false;
    ApplyTaskbarHidden(false, state, {}, ops);
    EXPECT_FALSE(state.hidden) << "restore clears flags even when SaveRecord fails";
    EXPECT_FALSE(state.autoHideOurs) << "restore clears flags even when SaveRecord fails";
    EXPECT_EQ(stopWatchCount, 1) << "restore runs stopWatch, showTaskbars and SetAutoHide(false) despite SaveRecord failure";
    EXPECT_EQ(showCount, 1) << "restore runs stopWatch, showTaskbars and SetAutoHide(false) despite SaveRecord failure";
    EXPECT_EQ(setAutoHideCount, 2) << "restore runs stopWatch, showTaskbars and SetAutoHide(false) despite SaveRecord failure";

    TaskbarChromeState rollbackState;
    events.clear();
    saveShouldSucceed = true;
    setAutoHideShouldSucceed = false;
    ApplyTaskbarHidden(true, rollbackState, {}, ops);
    EXPECT_TRUE(rollbackState.hidden) << "failed SetAutoHide rolls back autoHide claim in system.json";
    EXPECT_FALSE(rollbackState.autoHideOurs) << "failed SetAutoHide rolls back autoHide claim in system.json";
    EXPECT_FALSE(lastRecord.autoHide) << "failed SetAutoHide rolls back autoHide claim in system.json";
}

TEST(PersistenceRecoveryTest, SystemChromeBanners)
{
    using namespace atrium;
    std::vector<std::string> events;
    bool saveShouldSucceed = false;
    bool setQuietShouldSucceed = true;
    std::wstring currentQuiet = kQuietProfileOff;
    bool autoPlayShown = true;
    int setQuietCount = 0;
    int setAutoPlayCount = 0;
    ChromeRecord lastRecord;
    BannerChromeState state;
    BannerChromeOps ops{
        .quietProfile = [&] { return currentQuiet; },
        .setQuietProfile =
            [&](const wchar_t* profile) {
                ++setQuietCount;
                events.emplace_back("setQuietProfile");
                if (!setQuietShouldSucceed)
                    return false;
                currentQuiet = profile;
                return true;
            },
        .autoPlayBannerShown = [&] { return autoPlayShown; },
        .setAutoPlayBanner =
            [&](bool shown) {
                ++setAutoPlayCount;
                autoPlayShown = shown;
                events.emplace_back("setAutoPlayBanner");
                return true;
            },
        .saveRecord =
            [&](const ChromeRecord& rec) {
                lastRecord = rec;
                events.emplace_back("saveRecord");
                return saveShouldSucceed;
            },
    };

    ApplyBannersHidden(true, state, {}, ops);
    EXPECT_FALSE(state.bannersHidden) << "banner hide aborted when SaveRecord fails";
    EXPECT_FALSE(state.quietOurs) << "banner hide aborted when SaveRecord fails";
    EXPECT_FALSE(state.quietReady) << "banner hide aborted when SaveRecord fails";
    EXPECT_FALSE(state.autoPlayBannerOurs) << "banner hide aborted when SaveRecord fails";
    EXPECT_FALSE(state.autoPlayBannerReady) << "banner hide aborted when SaveRecord fails";
    EXPECT_EQ(setQuietCount, 0) << "no DND or AutoPlay registry mutation when SaveRecord fails";
    EXPECT_EQ(setAutoPlayCount, 0) << "no DND or AutoPlay registry mutation when SaveRecord fails";
    EXPECT_EQ(currentQuiet, kQuietProfileOff) << "no DND or AutoPlay registry mutation when SaveRecord fails";
    EXPECT_TRUE(autoPlayShown) << "no DND or AutoPlay registry mutation when SaveRecord fails";

    events.clear();
    saveShouldSucceed = true;
    ApplyBannersHidden(true, state, {}, ops);
    EXPECT_TRUE(state.bannersHidden) << "banner hide succeeds when SaveRecord succeeds";
    EXPECT_TRUE(state.quietOurs) << "banner hide succeeds when SaveRecord succeeds";
    EXPECT_TRUE(state.quietReady) << "banner hide succeeds when SaveRecord succeeds";
    EXPECT_TRUE(state.autoPlayBannerOurs) << "banner hide succeeds when SaveRecord succeeds";
    EXPECT_TRUE(state.autoPlayBannerReady) << "banner hide succeeds when SaveRecord succeeds";
    EXPECT_TRUE(lastRecord.quiet) << "SaveRecord received intended DND + AutoPlay record";
    EXPECT_EQ(lastRecord.quietRestore, kQuietProfileOff) << "SaveRecord received intended DND + AutoPlay record";
    EXPECT_TRUE(lastRecord.autoPlayBanner) << "SaveRecord received intended DND + AutoPlay record";
    const auto saveIt = std::ranges::find(events, "saveRecord");
    const auto quietIt = std::ranges::find(events, "setQuietProfile");
    const auto autoPlayIt = std::ranges::find(events, "setAutoPlayBanner");
    EXPECT_NE(saveIt, events.end()) << "SaveRecord executes strictly before SetQuietProfile and SetAutoPlayBanner";
    EXPECT_NE(quietIt, events.end()) << "SaveRecord executes strictly before SetQuietProfile and SetAutoPlayBanner";
    EXPECT_NE(autoPlayIt, events.end()) << "SaveRecord executes strictly before SetQuietProfile and SetAutoPlayBanner";
    EXPECT_LT(saveIt, quietIt) << "SaveRecord executes strictly before SetQuietProfile and SetAutoPlayBanner";
    EXPECT_LT(saveIt, autoPlayIt) << "SaveRecord executes strictly before SetQuietProfile and SetAutoPlayBanner";

    setQuietShouldSucceed = false;
    ApplyBannersHidden(false, state, {}, ops);
    EXPECT_FALSE(state.bannersHidden) << "failed DND restore keeps quietOurs and system.json quiet recovery record";
    EXPECT_TRUE(state.quietOurs) << "failed DND restore keeps quietOurs and system.json quiet recovery record";
    EXPECT_EQ(state.quietBefore, kQuietProfileOff) << "failed DND restore keeps quietOurs and system.json quiet recovery record";
    EXPECT_TRUE(lastRecord.quiet) << "failed DND restore keeps quietOurs and system.json quiet recovery record";
    EXPECT_EQ(lastRecord.quietRestore, kQuietProfileOff) << "failed DND restore keeps quietOurs and system.json quiet recovery record";
    EXPECT_FALSE(state.autoPlayBannerOurs) << "failed DND restore keeps quietOurs and system.json quiet recovery record";
    EXPECT_TRUE(autoPlayShown) << "failed DND restore keeps quietOurs and system.json quiet recovery record";
    setQuietShouldSucceed = true;
    ApplyBannersHidden(false, state, {}, ops);
    EXPECT_FALSE(state.quietOurs) << "subsequent retry completes DND restore and clears quiet record";
    EXPECT_TRUE(state.quietBefore.empty()) << "subsequent retry completes DND restore and clears quiet record";
    EXPECT_EQ(currentQuiet, kQuietProfileOff) << "subsequent retry completes DND restore and clears quiet record";
    EXPECT_FALSE(lastRecord.quiet) << "subsequent retry completes DND restore and clears quiet record";

    ApplyBannersHidden(true, state, {}, ops);
    currentQuiet.clear();
    ApplyBannersHidden(false, state, {}, ops);
    EXPECT_TRUE(state.quietOurs) << "unavailable QuietHours service keeps quietOurs and recovery record for retry";
    EXPECT_TRUE(lastRecord.quiet) << "unavailable QuietHours service keeps quietOurs and recovery record for retry";
    EXPECT_EQ(lastRecord.quietRestore, kQuietProfileOff) << "unavailable QuietHours service keeps quietOurs and recovery record for retry";
    currentQuiet = kQuietProfile;
    saveShouldSucceed = false;
    ApplyBannersHidden(false, state, {}, ops);
    EXPECT_FALSE(state.bannersHidden) << "banner restore clears flags even when SaveRecord fails";
    EXPECT_FALSE(state.quietOurs) << "banner restore clears flags even when SaveRecord fails";
    EXPECT_FALSE(state.quietReady) << "banner restore clears flags even when SaveRecord fails";
    EXPECT_FALSE(state.autoPlayBannerOurs) << "banner restore clears flags even when SaveRecord fails";
    EXPECT_FALSE(state.autoPlayBannerReady) << "banner restore clears flags even when SaveRecord fails";
    EXPECT_EQ(currentQuiet, kQuietProfileOff) << "banner restore reverts DND and AutoPlay despite SaveRecord failure";
    EXPECT_TRUE(autoPlayShown) << "banner restore reverts DND and AutoPlay despite SaveRecord failure";
}

TEST(PersistenceRecoveryTest, SaveChromeRecord)
{
    const TempDir temp(L"atrium-persist-");
    const fs::path dir = temp.path / L"chrome_record";
    fs::create_directories(dir);
    const fs::path sysPath = dir / L"system.json";
    const atrium::ChromeRecord rec{true, true, true, atrium::kQuietProfileOff, true};
    EXPECT_TRUE(atrium::SaveChromeRecord(sysPath.wstring(), rec)) << "SaveChromeRecord writes non-empty system.json";
    EXPECT_TRUE(fs::exists(sysPath)) << "system.json exists after SaveChromeRecord";
    EXPECT_TRUE(atrium::SaveChromeRecord(sysPath.wstring(), atrium::ChromeRecord{})) << "SaveChromeRecord deletes empty system.json";
    EXPECT_FALSE(fs::exists(sysPath)) << "system.json removed when ChromeRecord is Empty()";
    EXPECT_FALSE(HasTmpFiles(dir)) << "SaveChromeRecord leaves no .tmp files";
}

TEST(PersistenceRecoveryTest, LegacySpotlightIndexerMigration)
{
    using namespace atrium;
    TempDir dir(L"settings-legacy-spotlight-");
    const fs::path path = dir.path / "settings.json";
    ASSERT_TRUE(WriteBytes(path, R"({"version":1,"spotlight":true,"spotlightWsl":true})"));

    SettingsFileState state = SettingsFileState::Missing;
    Settings settings = LoadSettingsFrom(path.wstring(), &state);
    EXPECT_EQ(state, SettingsFileState::Valid);
    EXPECT_TRUE(settings.spotlightIndexer) << "a legacy file without spotlightIndexer keeps enhanced search allowed";
    EXPECT_FALSE(settings.spotlightEverything) << "a legacy file still opts out of Everything linkage";

    settings.spotlightIndexer = false;
    ASSERT_TRUE(WriteTextFile(path.wstring(), settings.ToJson()));
    settings = LoadSettingsFrom(path.wstring(), &state);
    EXPECT_FALSE(settings.spotlightIndexer) << "an explicit false survives an upgrade read";

    const Settings fresh = LoadSettingsFrom((dir.path / "missing.json").wstring(), &state);
    EXPECT_EQ(state, SettingsFileState::Missing);
    EXPECT_FALSE(fresh.spotlightIndexer) << "a new installation still defaults the new indexer switch off";
}

TEST(PersistenceRecoveryTest, UndoLeftoverRetry)
{
    using namespace atrium;
    const TempDir temp(L"atrium-persist-");
    const fs::path dir = temp.path / L"undo_leftover";
    fs::create_directories(dir);
    const fs::path sysPath = dir / L"system.json";
    const std::wstring priorQuiet = L"Microsoft.QuietHoursProfile.PriorityOnly";
    std::vector<std::string> events;
    bool autoHideSucceeds = true;
    std::wstring currentQuiet;
    bool setQuietSucceeds = false;
    bool autoPlaySucceeds = false;
    int autoHideCalls = 0;
    int setQuietCalls = 0;
    int autoPlayCalls = 0;
    std::wstring restoredQuiet;
    UndoLeftoverOps ops{
        .showTaskbars = [&] { events.emplace_back("showTaskbars"); },
        .setAutoHide =
            [&](bool on) {
                ++autoHideCalls;
                events.emplace_back(on ? "setAutoHide(true)" : "setAutoHide(false)");
                return autoHideSucceeds;
            },
        .quietProfile = [&] { return currentQuiet; },
        .setQuietProfile =
            [&](const wchar_t* profile) {
                ++setQuietCalls;
                events.emplace_back("setQuietProfile");
                if (!setQuietSucceeds)
                    return false;
                restoredQuiet = profile;
                currentQuiet = profile;
                return true;
            },
        .setAutoPlayBanner =
            [&](bool shown) {
                ++autoPlayCalls;
                events.emplace_back(shown ? "setAutoPlay(true)" : "setAutoPlay(false)");
                return autoPlaySucceeds;
            },
        .saveRecord = [&](const ChromeRecord& rec) { return SaveChromeRecord(sysPath.wstring(), rec); },
    };

    // Scenario A: multi-pass partial clear & retry on same system.json
    EXPECT_TRUE(SaveChromeRecord(sysPath.wstring(), {true, true, true, priorQuiet, true})) << "seed system.json for Scenario A";
    EXPECT_TRUE(ApplyUndoLeftover(sysPath.wstring(), ops)) << "Scenario A pass 1 returns true";
    ASSERT_FALSE(events.empty()) << "pass 1 shows taskbars first before autoHide/autoPlay";
    EXPECT_EQ(events.front(), "showTaskbars") << "pass 1 shows taskbars first before autoHide/autoPlay";
    EXPECT_EQ(autoHideCalls, 1) << "pass 1 skips setQuietProfile when service unavailable";
    EXPECT_EQ(setQuietCalls, 0) << "pass 1 skips setQuietProfile when service unavailable";
    EXPECT_EQ(autoPlayCalls, 1) << "pass 1 skips setQuietProfile when service unavailable";
    EXPECT_TRUE(fs::exists(sysPath)) << "system.json kept after pass 1 failures";
    winrt::Windows::Data::Json::JsonObject parsed{nullptr};
    EXPECT_TRUE(ParseJsonFile(sysPath, parsed)) << "parse system.json after pass 1";
    EXPECT_FALSE(JsonFlag(parsed, L"taskbarHidden")) << "pass 1 clears taskbarHidden/autoHide and keeps only quiet + autoPlayBanner";
    EXPECT_FALSE(JsonFlag(parsed, L"autoHide")) << "pass 1 clears taskbarHidden/autoHide and keeps only quiet + autoPlayBanner";
    EXPECT_TRUE(JsonFlag(parsed, L"quiet")) << "pass 1 clears taskbarHidden/autoHide and keeps only quiet + autoPlayBanner";
    EXPECT_EQ(JsonText(parsed, L"quietRestore"), priorQuiet) << "pass 1 clears taskbarHidden/autoHide and keeps only quiet + autoPlayBanner";
    EXPECT_TRUE(JsonFlag(parsed, L"autoPlayBanner")) << "pass 1 clears taskbarHidden/autoHide and keeps only quiet + autoPlayBanner";

    events.clear();
    currentQuiet = kQuietProfile;
    autoPlaySucceeds = true;
    EXPECT_TRUE(ApplyUndoLeftover(sysPath.wstring(), ops)) << "Scenario A pass 2 returns true";
    EXPECT_EQ(autoHideCalls, 1) << "pass 2 retries only failed quiet and autoPlay";
    EXPECT_EQ(setQuietCalls, 1) << "pass 2 retries only failed quiet and autoPlay";
    EXPECT_EQ(autoPlayCalls, 2) << "pass 2 retries only failed quiet and autoPlay";
    EXPECT_TRUE(fs::exists(sysPath)) << "system.json still kept after pass 2 DND failure";
    EXPECT_TRUE(ParseJsonFile(sysPath, parsed)) << "parse system.json after pass 2";
    EXPECT_FALSE(JsonFlag(parsed, L"taskbarHidden")) << "pass 2 clears autoPlayBanner and keeps only failed quiet record";
    EXPECT_FALSE(JsonFlag(parsed, L"autoHide")) << "pass 2 clears autoPlayBanner and keeps only failed quiet record";
    EXPECT_TRUE(JsonFlag(parsed, L"quiet")) << "pass 2 clears autoPlayBanner and keeps only failed quiet record";
    EXPECT_EQ(JsonText(parsed, L"quietRestore"), priorQuiet) << "pass 2 clears autoPlayBanner and keeps only failed quiet record";
    EXPECT_FALSE(JsonFlag(parsed, L"autoPlayBanner")) << "pass 2 clears autoPlayBanner and keeps only failed quiet record";

    setQuietSucceeds = true;
    EXPECT_TRUE(ApplyUndoLeftover(sysPath.wstring(), ops)) << "Scenario A pass 3 completes recovery";
    EXPECT_EQ(autoPlayCalls, 2) << "pass 3 restores prior quiet profile and deletes system.json once all items clear";
    EXPECT_EQ(restoredQuiet, priorQuiet) << "pass 3 restores prior quiet profile and deletes system.json once all items clear";
    EXPECT_FALSE(fs::exists(sysPath)) << "pass 3 restores prior quiet profile and deletes system.json once all items clear";
    EXPECT_FALSE(ApplyUndoLeftover(sysPath.wstring(), ops)) << "pass 4 returns false when system.json is gone";

    // Scenario B: autoHide failure retry + user-overridden DND profile cleared
    autoHideCalls = 0;
    setQuietCalls = 0;
    autoHideSucceeds = false;
    currentQuiet = priorQuiet;
    EXPECT_TRUE(SaveChromeRecord(sysPath.wstring(), {true, true, true, kQuietProfileOff, false})) << "seed system.json for Scenario B";
    EXPECT_TRUE(ApplyUndoLeftover(sysPath.wstring(), ops)) << "Scenario B pass 1 returns true";
    EXPECT_EQ(autoHideCalls, 1) << "Scenario B pass 1 skips setQuietProfile for user-chosen DND and keeps failed autoHide";
    EXPECT_EQ(setQuietCalls, 0) << "Scenario B pass 1 skips setQuietProfile for user-chosen DND and keeps failed autoHide";
    EXPECT_TRUE(fs::exists(sysPath)) << "Scenario B pass 1 skips setQuietProfile for user-chosen DND and keeps failed autoHide";
    EXPECT_TRUE(ParseJsonFile(sysPath, parsed)) << "Scenario B pass 1 retains autoHide and clears user-changed quiet";
    EXPECT_TRUE(JsonFlag(parsed, L"autoHide")) << "Scenario B pass 1 retains autoHide and clears user-changed quiet";
    EXPECT_FALSE(JsonFlag(parsed, L"quiet")) << "Scenario B pass 1 retains autoHide and clears user-changed quiet";
    autoHideSucceeds = true;
    EXPECT_TRUE(ApplyUndoLeftover(sysPath.wstring(), ops)) << "Scenario B pass 2 clears autoHide and deletes system.json";
    EXPECT_EQ(autoHideCalls, 2) << "Scenario B pass 2 clears autoHide and deletes system.json";
    EXPECT_FALSE(fs::exists(sysPath)) << "Scenario B pass 2 clears autoHide and deletes system.json";
    EXPECT_FALSE(HasTmpFiles(dir)) << "UndoLeftover retry tests leave no .tmp files";
}

TEST(PersistenceRecoveryTest, StartupHandoffFromLeftover)
{
    using namespace atrium;
    const TempDir temp(L"atrium-persist-");
    const fs::path dir = temp.path / L"startup_handoff";
    fs::create_directories(dir);
    const fs::path sysPath = dir / L"system.json";
    const std::wstring priorQuiet = L"Microsoft.QuietHoursProfile.PriorityOnly";

    bool autoHideSucceeds = false;
    bool autoPlayShown = false;
    std::wstring currentQuiet;
    int setAutoHideCalls = 0;

    UndoLeftoverOps undoOps{
        .showTaskbars = [] {},
        .setAutoHide = [&](bool) { return ++setAutoHideCalls, autoHideSucceeds; },
        .quietProfile = [&] { return currentQuiet; },
        .setQuietProfile = [&](const wchar_t*) { return false; },
        .setAutoPlayBanner = [&](bool) { return false; },
        .saveRecord = [&](const ChromeRecord& rec) { return SaveChromeRecord(sysPath.wstring(), rec); },
    };

    EXPECT_TRUE(SaveChromeRecord(sysPath.wstring(), {true, true, true, priorQuiet, true})) << "seed system.json for startup handoff";
    ChromeRecord leftover{};
    EXPECT_TRUE(ApplyUndoLeftover(sysPath.wstring(), undoOps, &leftover)) << "partial UndoLeftover outputs remaining record";
    EXPECT_FALSE(leftover.taskbarHidden) << "leftover captures un-restored autoHide, quiet, quietRestore, autoPlayBanner";
    EXPECT_TRUE(leftover.autoHide) << "leftover captures un-restored autoHide, quiet, quietRestore, autoPlayBanner";
    EXPECT_TRUE(leftover.quiet) << "leftover captures un-restored autoHide, quiet, quietRestore, autoPlayBanner";
    EXPECT_EQ(leftover.quietRestore, priorQuiet) << "leftover captures un-restored autoHide, quiet, quietRestore, autoPlayBanner";
    EXPECT_TRUE(leftover.autoPlayBanner) << "leftover captures un-restored autoHide, quiet, quietRestore, autoPlayBanner";

    TaskbarChromeState tbState{false, leftover.autoHide};
    BannerChromeState bnState{false, false, leftover.quiet, leftover.quietRestore, leftover.autoPlayBanner, false};
    TaskbarChromeOps tbOps{
        .queryAutoHide = []() -> std::optional<bool> { return true; },
        .setAutoHide = [&](bool) { return ++setAutoHideCalls, autoHideSucceeds; },
        .hasShellTaskbar = [] { return true; },
        .hideTaskbars = [] {},
        .showTaskbars = [] {},
        .watch = [] {},
        .stopWatch = [] {},
        .scheduleRefit = [] {},
        .setHidden = [](bool) {},
        .saveRecord = [&](const ChromeRecord& rec) { return SaveChromeRecord(sysPath.wstring(), rec); },
    };
    BannerChromeOps bnOps{
        .quietProfile = [&] { return currentQuiet; },
        .setQuietProfile =
            [&](const wchar_t* profile) {
                currentQuiet = profile;
                return true;
            },
        .autoPlayBannerShown = [&] { return autoPlayShown; },
        .setAutoPlayBanner =
            [&](bool shown) {
                autoPlayShown = shown;
                return true;
            },
        .saveRecord = [&](const ChromeRecord& rec) { return SaveChromeRecord(sysPath.wstring(), rec); },
    };

    // Failure A: SetTaskbarHidden(true) must preserve adopted quiet/autoPlay recovery records in system.json
    const ChromeRecord adoptedBanner{false, false, bnState.quietOurs, bnState.quietBefore, bnState.autoPlayBannerOurs};
    ApplyTaskbarHidden(true, tbState, adoptedBanner, tbOps);
    winrt::Windows::Data::Json::JsonObject parsed{nullptr};
    EXPECT_TRUE(ParseJsonFile(sysPath, parsed)) << "SetTaskbarHidden preserves leftover quiet, quietRestore and autoPlayBanner";
    EXPECT_TRUE(JsonFlag(parsed, L"taskbarHidden")) << "SetTaskbarHidden preserves leftover quiet, quietRestore and autoPlayBanner";
    EXPECT_TRUE(JsonFlag(parsed, L"autoHide")) << "SetTaskbarHidden preserves leftover quiet, quietRestore and autoPlayBanner";
    EXPECT_TRUE(JsonFlag(parsed, L"quiet")) << "SetTaskbarHidden preserves leftover quiet, quietRestore and autoPlayBanner";
    EXPECT_EQ(JsonText(parsed, L"quietRestore"), priorQuiet) << "SetTaskbarHidden preserves leftover quiet, quietRestore and autoPlayBanner";
    EXPECT_TRUE(JsonFlag(parsed, L"autoPlayBanner")) << "SetTaskbarHidden preserves leftover quiet, quietRestore and autoPlayBanner";

    // Failure B: SetBannersHidden(true) -> (false) preserves and restores priorQuiet instead of treating AlarmsOnly as user-owned
    currentQuiet = kQuietProfile;
    ApplyBannersHidden(true, bnState, {tbState.hidden, tbState.autoHideOurs, false, {}, false}, bnOps);
    EXPECT_TRUE(bnState.quietReady) << "SetBannersHidden(true) preserves leftover quietBefore and autoPlay ownership";
    EXPECT_TRUE(bnState.quietOurs) << "SetBannersHidden(true) preserves leftover quietBefore and autoPlay ownership";
    EXPECT_EQ(bnState.quietBefore, priorQuiet) << "SetBannersHidden(true) preserves leftover quietBefore and autoPlay ownership";
    EXPECT_TRUE(bnState.autoPlayBannerReady) << "SetBannersHidden(true) preserves leftover quietBefore and autoPlay ownership";
    EXPECT_TRUE(bnState.autoPlayBannerOurs) << "SetBannersHidden(true) preserves leftover quietBefore and autoPlay ownership";
    ApplyBannersHidden(false, bnState, {false, false, false, {}, false}, bnOps);
    EXPECT_EQ(currentQuiet, priorQuiet) << "SetBannersHidden(false) restores priorQuiet/AutoPlay and cleans system.json";
    EXPECT_TRUE(autoPlayShown) << "SetBannersHidden(false) restores priorQuiet/AutoPlay and cleans system.json";
    EXPECT_FALSE(bnState.quietOurs) << "SetBannersHidden(false) restores priorQuiet/AutoPlay and cleans system.json";
    EXPECT_TRUE(bnState.quietBefore.empty()) << "SetBannersHidden(false) restores priorQuiet/AutoPlay and cleans system.json";
    EXPECT_FALSE(bnState.autoPlayBannerOurs) << "SetBannersHidden(false) restores priorQuiet/AutoPlay and cleans system.json";
    EXPECT_FALSE(fs::exists(sysPath)) << "SetBannersHidden(false) restores priorQuiet/AutoPlay and cleans system.json";

    // Failure C: ApplyTaskbarHidden(false) must retry autoHide when hidden==false but autoHideOurs==true
    TaskbarChromeState tbRetry{false, true};
    autoHideSucceeds = true;
    const int beforeCalls = setAutoHideCalls;
    ApplyTaskbarHidden(false, tbRetry, {}, tbOps);
    EXPECT_EQ(setAutoHideCalls, beforeCalls + 1) << "ApplyTaskbarHidden(false) retries leftover autoHide when hidden==false";
    EXPECT_FALSE(tbRetry.autoHideOurs) << "ApplyTaskbarHidden(false) retries leftover autoHide when hidden==false";
    EXPECT_FALSE(fs::exists(sysPath)) << "ApplyTaskbarHidden(false) retries leftover autoHide when hidden==false";
    EXPECT_FALSE(HasTmpFiles(dir)) << "startup handoff test leaves no .tmp files";
}

TEST(PersistenceRecoveryTest, LogonTaskDecisions)
{
    using namespace atrium;
    const uint8_t enabled2[]{0x02, 0x00};
    const uint8_t enabled6[]{0x06, 0x00};
    const uint8_t disabled3[]{0x03, 0x00};
    const uint8_t disabled7[]{0x07, 0x00};
    EXPECT_FALSE(IsStartupApprovedDisabled(nullptr, 0)) << "StartupApproved empty slice is enabled";
    EXPECT_FALSE(IsStartupApprovedDisabled(enabled2, sizeof(enabled2))) << "StartupApproved even first byte is enabled";
    EXPECT_FALSE(IsStartupApprovedDisabled(enabled6, sizeof(enabled6))) << "StartupApproved even first byte is enabled";
    EXPECT_TRUE(IsStartupApprovedDisabled(disabled3, sizeof(disabled3))) << "StartupApproved odd first byte is disabled";
    EXPECT_TRUE(IsStartupApprovedDisabled(disabled7, sizeof(disabled7))) << "StartupApproved odd first byte is disabled";

    EXPECT_FALSE(ShouldSyncStartupOnLaunch(true, true, true, false)) << "ShouldSyncStartupOnLaunch skips development build";
    EXPECT_FALSE(ShouldSyncStartupOnLaunch(false, false, true, false)) << "ShouldSyncStartupOnLaunch skips unregistered install";
    EXPECT_FALSE(ShouldSyncStartupOnLaunch(false, true, false, false)) << "ShouldSyncStartupOnLaunch skips when startOnLogin is off";
    EXPECT_FALSE(ShouldSyncStartupOnLaunch(false, true, true, true)) << "ShouldSyncStartupOnLaunch skips when StartupApproved is off";
    EXPECT_TRUE(ShouldSyncStartupOnLaunch(false, true, true, false)) << "ShouldSyncStartupOnLaunch syncs registered release build";

    const std::wstring exe = LR"(C:\Program Files\Atrium\Atrium.exe)";
    const std::wstring exeAltCase = LR"(c:\program files\atrium\atrium.exe)";
    const std::wstring otherExe = LR"(D:\Portable\Atrium\Atrium.exe)";
    const std::wstring cmd = L"\"" + exe + L"\"";
    const std::wstring cmdAltCase = L"\"" + exeAltCase + L"\"";
    const std::wstring otherCmd = L"\"" + otherExe + L"\"";

    EXPECT_EQ(ParseStartupMode(L"task"), StartupMode::Task) << "ParseStartupMode maps task and falls back to Run";
    EXPECT_EQ(ParseStartupMode(L"run"), StartupMode::Run) << "ParseStartupMode maps task and falls back to Run";
    EXPECT_EQ(ParseStartupMode(L"other"), StartupMode::Run) << "ParseStartupMode maps task and falls back to Run";

    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, exeAltCase, {}, false, true}, true), {true, true, true, false, false}))
        << "enable migrates own legacy task and writes Run";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, exeAltCase, cmd, true, true}, true), {true, true, false, false, false}))
        << "enable removes own legacy task and skips identical Run";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, otherExe, {}, false, true}, true), {true, true, true, false, false}))
        << "enable removes other install task and writes Run";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, {}, cmd, true, true}, true), {true, false, false, false, false}))
        << "enable is a no-op when Run already matches";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, {}, otherCmd, true, true}, true), {true, false, true, false, false}))
        << "enable updates stale Run entry to current exe";

    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, {}, {}, false, true}, true, StartupMode::Task), {true, false, false, false, true}))
        << "task mode creates logon task when neither entry exists";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, {}, cmd, true, true}, true, StartupMode::Task), {true, false, false, true, true}))
        << "task mode migrates Run entry to logon task";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, exeAltCase, {}, false, true}, true, StartupMode::Task), {true, false, false, false, false}))
        << "task mode is a no-op when own task already exists";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, otherExe, cmd, true, true}, true, StartupMode::Task), {true, false, false, true, true}))
        << "task mode replaces other install task and removes Run";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, {}, {}, false, false}, true, StartupMode::Task), {false, false, false, false, false}))
        << "task mode refuses when Run registry read fails";

    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, exeAltCase, cmdAltCase, true, true}, false), {true, true, false, true, false}))
        << "disable removes own task and own Run (case-insensitive)";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, exeAltCase, {}, false, true}, false), {true, true, false, false, false}))
        << "disable removes only own task when Run is absent";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, {}, cmdAltCase, true, true}, false), {true, false, false, true, false}))
        << "disable removes only own Run when task is absent";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, {}, {}, false, true}, false), {true, false, false, false, false}))
        << "disable succeeds when neither entry exists";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, {}, otherCmd, true, true}, false), {false, false, false, false, false}))
        << "disable refuses when Run belongs to another install";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, otherExe, cmd, true, true}, false), {false, false, false, false, false}))
        << "disable refuses when task belongs to another install";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, exe, {}, false, false}, false), {false, false, false, false, false}))
        << "disable refuses when Run registry read fails";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, {}, {}, false, true, false}, true, StartupMode::Run), {false, false, false, false, false}))
        << "Run mode refuses when Task Scheduler query fails";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, {}, {}, false, true, false}, true, StartupMode::Task), {false, false, false, false, false}))
        << "Task mode refuses when Task Scheduler query fails";
    EXPECT_TRUE(SamePlan(PlanStartupChange({exe, {}, cmd, true, true, false}, false), {false, false, false, false, false}))
        << "disable refuses when Task Scheduler query fails";
}

} // namespace
