#include "shell/app_processes.h"
#include "shell/task_model.h"
#include "shell/task_rules.h"

#include <gtest/gtest.h>
#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include <filesystem>
#include <iostream>
#include <memory>
#include <vector>

using namespace atrium;
namespace fs = std::filesystem;

namespace {

using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

Handle Spawn(const fs::path& exe, const std::vector<std::wstring>& arguments)
{
    std::wstring command = L"\"" + exe.wstring() + L"\"";
    for (const auto& argument : arguments)
        command += L" \"" + argument + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process) == FALSE) {
        std::cerr << "FAIL: start isolated probe process\n";
        return Handle(nullptr, CloseHandle);
    }
    CloseHandle(process.hThread);
    return Handle(process.hProcess, CloseHandle);
}

Handle FindProcess(const fs::path& exe)
{
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0), CloseHandle);
    if (snapshot.get() == INVALID_HANDLE_VALUE) {
        ADD_FAILURE() << "snapshot probe processes";
        return Handle(nullptr, CloseHandle);
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot.get(), &entry); more; more = Process32NextW(snapshot.get(), &entry)) {
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, entry.th32ProcessID), CloseHandle);
        wchar_t path[32768]{};
        DWORD length = ARRAYSIZE(path);
        if (process && WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT && QueryFullProcessImageNameW(process.get(), 0, path, &length) &&
            _wcsicmp(path, exe.c_str()) == 0)
            return process;
    }
    return Handle(nullptr, CloseHandle);
}

fs::path SelfPath()
{
    wchar_t self[32768]{};
    const DWORD len = GetModuleFileNameW(nullptr, self, ARRAYSIZE(self));
    EXPECT_NE(len, 0u) << "read test executable path";
    return len != 0 ? fs::path(self) : fs::path{};
}

struct Fixture {
    fs::path root;
    std::vector<fs::path> copies;
    std::vector<Handle> children;

    Fixture()
    {
        wchar_t temporary[MAX_PATH]{};
        if (GetTempPathW(ARRAYSIZE(temporary), temporary) == 0) {
            ADD_FAILURE() << "read temporary directory";
            return;
        }
        root = fs::path(temporary) / (L"Atrium-process-tests-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        fs::create_directory(root);
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    fs::path Copy(const fs::path& source, const wchar_t* directory, const wchar_t* name)
    {
        const auto folder = root / directory;
        fs::create_directory(folder);
        const auto destination = folder / name;
        fs::copy_file(source, destination);
        copies.push_back(destination);
        return destination;
    }

    ~Fixture()
    {
        // Cleanup only disposable probe copies, even if a check failed halfway through.
        for (auto& process : children) {
            if (!process)
                continue;
            TerminateProcess(process.get(), ERROR_PROCESS_ABORTED);
            WaitForSingleObject(process.get(), 5000);
        }
        for (const auto& copy : copies)
            while (auto process = FindProcess(copy)) {
                TerminateProcess(process.get(), ERROR_PROCESS_ABORTED);
                if (WaitForSingleObject(process.get(), 5000) != WAIT_OBJECT_0)
                    break;
            }
        std::error_code ignored;
        for (const auto& copy : copies) {
            fs::remove(copy, ignored);
            fs::remove(copy.parent_path(), ignored);
        }
        if (!root.empty())
            fs::remove(root, ignored);
    }
};

IconImage MakeBadge(int size, uint8_t r, uint8_t g, uint8_t b, bool splitPattern = false)
{
    std::vector<uint8_t> px(static_cast<size_t>(size) * static_cast<size_t>(size) * 4, 0);
    const int pad = size / 8;
    for (int y = pad; y < size - pad; ++y) {
        for (int x = pad; x < size - pad; ++x) {
            const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4;
            const bool rightHalf = splitPattern && x >= size / 2;
            px[off + 0] = rightHalf ? r : b;
            px[off + 1] = g;
            px[off + 2] = rightHalf ? b : r;
            px[off + 3] = 255;
        }
    }
    return IconImage::FromBgra(size, size, std::move(px));
}

TEST(AppProcessesTest, SharedFolders)
{
    auto known = [](REFKNOWNFOLDERID id) {
        PWSTR raw = nullptr;
        const HRESULT hr = SHGetKnownFolderPath(id, 0, nullptr, &raw);
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> guard(raw, CoTaskMemFree);
        EXPECT_TRUE(SUCCEEDED(hr) && raw != nullptr) << "query known folder path";
        return (SUCCEEDED(hr) && raw != nullptr) ? fs::path(raw) : fs::path{};
    };
    wchar_t buffer[MAX_PATH]{};
    ASSERT_NE(GetWindowsDirectoryW(buffer, ARRAYSIZE(buffer)), 0u) << "read Windows directory";
    const fs::path windowsDir(buffer);
    ASSERT_NE(GetSystemDirectoryW(buffer, ARRAYSIZE(buffer)), 0u) << "read System32 directory";
    const fs::path systemDir(buffer);
    ASSERT_NE(GetTempPathW(ARRAYSIZE(buffer), buffer), 0u) << "read temporary directory";
    const fs::path tempDir(buffer);
    const fs::path programFiles = known(FOLDERID_ProgramFiles);
    const fs::path downloads = known(FOLDERID_Downloads);
    const fs::path localAppData = known(FOLDERID_LocalAppData);
    ASSERT_FALSE(programFiles.empty());
    ASSERT_FALSE(downloads.empty());
    ASSERT_FALSE(localAppData.empty());

    EXPECT_TRUE(IsSharedAppFolder(L"")) << "empty folder is treated as shared";
    EXPECT_TRUE(IsSharedAppFolder(L"C:\\")) << "drive root is treated as shared";
    EXPECT_TRUE(IsSharedAppFolder(L"c:/")) << "drive root with forward slash is treated as shared";
    EXPECT_TRUE(IsSharedAppFolder(windowsDir.wstring())) << "Windows directory root is shared";
    EXPECT_FALSE(IsSharedAppFolder((windowsDir / L"CustomApp").wstring())) << "Windows subdirectory outside System32/SysWOW64 is allowed";
    EXPECT_TRUE(IsSharedAppFolder(systemDir.wstring())) << "System32 is shared";
    EXPECT_TRUE(IsSharedAppFolder((systemDir / L"WindowsPowerShell\\v1.0\\").wstring())) << "System32 subdirectory is shared";
    EXPECT_TRUE(IsSharedAppFolder((systemDir.wstring() + L"/WindowsPowerShell//v1.0"))) << "normalized System32 subdirectory is shared";
    if (GetSystemWow64DirectoryW(buffer, ARRAYSIZE(buffer)) != 0) {
        const fs::path sysWow64(buffer);
        EXPECT_TRUE(IsSharedAppFolder(sysWow64.wstring())) << "SysWOW64 is shared";
        EXPECT_TRUE(IsSharedAppFolder((sysWow64 / L"WindowsPowerShell\\v1.0\\").wstring())) << "SysWOW64 subdirectory is shared";
    }
    EXPECT_TRUE(IsSharedAppFolder(programFiles.wstring())) << "Program Files root is shared";
    EXPECT_TRUE(IsSharedAppFolder(downloads.wstring())) << "Downloads root is shared";
    EXPECT_TRUE(IsSharedAppFolder(tempDir.wstring())) << "Temp root is shared";
    EXPECT_FALSE(IsSharedAppFolder(L"C:\\Program Files\\MyApp\\")) << "dedicated Program Files app folder is not shared";
    EXPECT_FALSE(IsSharedAppFolder((programFiles / L"MyApp").wstring())) << "Program Files app subfolder is not shared";
    EXPECT_FALSE(IsSharedAppFolder((localAppData / L"Programs\\MyApp\\").wstring())) << "LocalAppData Programs app folder is not shared";
}

TEST(AppProcessesTest, Termination)
{
    const fs::path self = SelfPath();
    ASSERT_FALSE(self.empty());

    EXPECT_FALSE(CanTerminateApp({})) << "missing identity is disabled";
    EXPECT_FALSE(CanTerminateApp({L"C:\\Windows\\EXPLORER.EXE", {}})) << "Explorer is protected regardless of case";
    EXPECT_FALSE(CanTerminateApp({L"C:\\Windows\\System32\\ApplicationFrameHost.exe", L"app!id"})) << "shared UWP host is protected";
    EXPECT_TRUE(CanTerminateApp({{}, L"package!app"})) << "packaged apps can use AUMID alone";

    Fixture fixture;
    ASSERT_FALSE(fixture.root.empty());
    EXPECT_FALSE(IsSharedAppFolder((fixture.root / L"app").wstring())) << "isolated test app folder is not shared";
    const auto app = fixture.Copy(self, L"app", L"probe.exe");
    // The app starts a helper from its own folder, which starts another program from elsewhere.
    const auto helper = fixture.Copy(self, L"app\\bin", L"helper.exe");
    const auto grandchild = fixture.Copy(self, L"game", L"background.exe");
    const auto unrelated = fixture.Copy(self, L"unrelated", L"probe.exe");
    const auto shell = fixture.Copy(self, L"shell", L"explorer.exe");
    const auto eventName = L"Local\\AtriumProcessTests-" + std::to_wstring(GetCurrentProcessId());
    Handle ready(CreateEventW(nullptr, TRUE, FALSE, eventName.c_str()), CloseHandle);
    ASSERT_TRUE(bool(ready)) << "create probe readiness event";
    fixture.children.push_back(Spawn(app, {L"--probe", eventName, helper.wstring(), grandchild.wstring()}));
    ASSERT_TRUE(bool(fixture.children.back())) << "start probe root";
    ASSERT_EQ(WaitForSingleObject(ready.get(), 5000), WAIT_OBJECT_0) << "helper tree is ready";
    fixture.children.push_back(FindProcess(helper));
    fixture.children.push_back(FindProcess(grandchild));
    ASSERT_TRUE(bool(fixture.children[1]) && bool(fixture.children[2])) << "capture helper tree handles";
    fixture.children.push_back(Spawn(app, {L"--probe", eventName}));
    fixture.children.push_back(Spawn(unrelated, {L"--probe", eventName}));
    fixture.children.push_back(Spawn(shell, {L"--probe", eventName}));
    ASSERT_TRUE(bool(fixture.children[3]) && bool(fixture.children[4]) && bool(fixture.children[5])) << "start sibling probes";

    std::wstring upperPath = app.wstring();
    CharUpperBuffW(upperPath.data(), DWORD(upperPath.size()));
    const AppProcessIdentity target{upperPath, {}};
    EXPECT_TRUE(TerminateAppProcesses({&target, 1})) << "end application and background processes";
    for (size_t i : {0, 1, 3})
        EXPECT_EQ(WaitForSingleObject(fixture.children[i].get(), 5000), WAIT_OBJECT_0) << "app, its helper and background instance exit";
    EXPECT_EQ(WaitForSingleObject(fixture.children[2].get(), 0), static_cast<DWORD>(WAIT_TIMEOUT)) << "a program the app started from elsewhere stays alive";
    EXPECT_EQ(WaitForSingleObject(fixture.children[4].get(), 0), static_cast<DWORD>(WAIT_TIMEOUT)) << "same filename in another directory stays alive";

    const AppProcessIdentity shellTarget{shell.wstring(), {}};
    EXPECT_TRUE(TerminateAppProcesses({&shellTarget, 1})) << "protected hosts are skipped";
    EXPECT_EQ(WaitForSingleObject(fixture.children[5].get(), 0), static_cast<DWORD>(WAIT_TIMEOUT)) << "Explorer process is never terminated";
    const AppProcessIdentity selfTarget{self.wstring(), {}};
    EXPECT_TRUE(TerminateAppProcesses({&selfTarget, 1})) << "current process is protected";
    EXPECT_EQ(WaitForSingleObject(fixture.children[4].get(), 0), static_cast<DWORD>(WAIT_TIMEOUT))
        << "current process descendants stay alive when it is skipped";
}

TEST(AppProcessesTest, ShowDesktopKeepsFullscreenPlayer)
{
    EXPECT_TRUE(KeepCloakedTask(DWM_CLOAKED_SHELL, true, false, true));
    EXPECT_TRUE(KeepCloakedTask(DWM_CLOAKED_SHELL, false, true, true));
    EXPECT_FALSE(KeepCloakedTask(DWM_CLOAKED_SHELL, false, false, true));
    EXPECT_FALSE(KeepCloakedTask(DWM_CLOAKED_SHELL, true, false, false));
    EXPECT_FALSE(KeepCloakedTask(DWM_CLOAKED_APP, true, false, true));
}

TEST(AppProcessesTest, TaskRules)
{
    EXPECT_TRUE(AcceptUntitledTask(WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX, 0));
    EXPECT_TRUE(AcceptUntitledTask(WS_POPUP, WS_EX_APPWINDOW));
    EXPECT_FALSE(AcceptUntitledTask(WS_POPUP | WS_SYSMENU, 0));
    EXPECT_FALSE(IsTaskbarWindowCandidate(WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX, 0, true, false, 900, 600));
    EXPECT_TRUE(IsTaskbarWindowCandidate(WS_OVERLAPPEDWINDOW, 0, false, false, 1200, 800)) << "normal overlapped window is accepted";
    EXPECT_TRUE(IsTaskbarWindowCandidate(WS_OVERLAPPEDWINDOW, 0, false, true, 0, 0)) << "iconic window with zero rect is accepted";
    EXPECT_TRUE(IsTaskbarWindowCandidate(WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX, 0, false, false, 1280, 720))
        << "frameless Chrome/Electron window with WS_SYSMENU|WS_MINIMIZEBOX is accepted";
    EXPECT_TRUE(IsTaskbarWindowCandidate(WS_POPUP, WS_EX_TOPMOST, false, false, 800, 600)) << "large frameless WS_POPUP window is accepted";
    EXPECT_FALSE(IsTaskbarWindowCandidate(WS_POPUP, WS_EX_TOPMOST, false, false, 200, 60)) << "small floating horizontal WS_POPUP widget is rejected";
    EXPECT_FALSE(IsTaskbarWindowCandidate(WS_POPUP, WS_EX_TOPMOST, false, false, 64, 64)) << "small floating 64x64 WS_POPUP widget is rejected";
    EXPECT_FALSE(IsTaskbarWindowCandidate(WS_POPUP, WS_EX_NOACTIVATE, false, false, 120, 240)) << "small floating vertical WS_POPUP widget is rejected";
    EXPECT_FALSE(IsTaskbarWindowCandidate(WS_OVERLAPPEDWINDOW, WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_APPWINDOW, false, false, 1920, 1080))
        << "click-through layered overlay is rejected";
    EXPECT_FALSE(IsTaskbarWindowCandidate(WS_OVERLAPPEDWINDOW, WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_APPWINDOW, false, false, 1200, 800))
        << "WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE is rejected even with WS_EX_APPWINDOW";
    EXPECT_FALSE(IsTaskbarWindowCandidate(WS_OVERLAPPEDWINDOW, 0, false, false, 0, 0)) << "zero-size non-iconic window is rejected";
    EXPECT_FALSE(IsTaskbarWindowCandidate(WS_OVERLAPPEDWINDOW, 0, true, false, 800, 600)) << "owned window without WS_EX_APPWINDOW is rejected";
    EXPECT_TRUE(IsTaskbarWindowCandidate(WS_OVERLAPPEDWINDOW, WS_EX_APPWINDOW, true, false, 800, 600)) << "owned window with WS_EX_APPWINDOW is accepted";

    EXPECT_TRUE(AllowsMultipleWindows(PinnedApp{L"Explorer", L"C:\\Windows\\explorer.exe", {}, L"Microsoft.Windows.Explorer", std::nullopt}))
        << "Explorer defaults to multiple windows when unspecified";
    EXPECT_FALSE(AllowsMultipleWindows(PinnedApp{L"Explorer", L"C:\\Windows\\explorer.exe", {}, L"Microsoft.Windows.Explorer", false}))
        << "explicit multipleWindows=false overrides Explorer default";
    EXPECT_FALSE(AllowsMultipleWindows(PinnedApp{L"Explorer", {}, {}, L"Microsoft.Windows.Explorer", false}))
        << "explicit multipleWindows=false overrides Explorer AUMID default";
    EXPECT_TRUE(AllowsMultipleWindows(PinnedApp{L"Chrome", L"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe", {}, {}, std::nullopt}))
        << "browsers default to multiple windows when unspecified";
    EXPECT_FALSE(AllowsMultipleWindows(PinnedApp{L"Notes", L"C:\\Apps\\notes.exe", {}, {}, std::nullopt}))
        << "other desktop apps default to single-window activation";
    EXPECT_TRUE(AllowsMultipleWindows(PinnedApp{L"Notes", L"C:\\Apps\\notes.exe", {}, {}, true}))
        << "explicit multipleWindows=true enables new windows for other apps";

    const IconImage badge32 = MakeBadge(32, 220, 40, 40);
    const IconImage badge64 = MakeBadge(64, 220, 40, 40);
    const IconImage blue64 = MakeBadge(64, 40, 40, 220);
    const IconImage split64 = MakeBadge(64, 220, 40, 40, true);
    const IconImage empty;
    EXPECT_FALSE(ImagesVisuallyDifferent(badge32, badge64)) << "identical badge at 32x32 and 64x64 compares equal";
    EXPECT_TRUE(ImagesVisuallyDifferent(badge32, blue64)) << "red vs blue badges compare different";
    EXPECT_TRUE(ImagesVisuallyDifferent(badge64, split64)) << "distinct badge patterns compare different";
    EXPECT_FALSE(ImagesVisuallyDifferent(empty, empty)) << "two empty images compare safe and equal";
    EXPECT_TRUE(ImagesVisuallyDifferent(empty, badge32)) << "empty vs valid image is safe";
}

TEST(AppProcessesTest, PendingRestores)
{
    const HWND a = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1001));
    const HWND b = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1002));
    const HWND c = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1003));
    std::vector<PendingRestore> pending{{a, 2000}, {b, 2000}, {c, 3000}};
    auto ready = TakeRestored(pending, 1000, [&](HWND h) { return h == a ? WindowShow::Shown : h == b ? WindowShow::Gone : WindowShow::Minimized; });
    EXPECT_TRUE(ready.size() == 1 && ready[0] == a && pending.size() == 1 && pending[0].window == c) << "a restored window is taken, a gone one dropped";
    ready = TakeRestored(pending, 3000, [](HWND) { return WindowShow::Minimized; });
    EXPECT_TRUE(ready.empty() && pending.empty()) << "a window still minimized at its deadline is dropped, not activated";
}

TEST(AppProcessesTest, HiddenMainWindow)
{
    EXPECT_EQ(PickHiddenMainWindow({}), -1) << "no hidden window, none picked";
    EXPECT_EQ(PickHiddenMainWindow({{{0, 0, 1200, 800}, WS_OVERLAPPEDWINDOW, 0, true},
                                    {{0, 0, 1200, 800}, WS_OVERLAPPEDWINDOW, WS_EX_TOOLWINDOW, false},
                                    {{100, 100, 299, 300}, WS_OVERLAPPEDWINDOW, 0, false},
                                    {{100, 100, 400, 249}, WS_OVERLAPPEDWINDOW, 0, false}}),
              -1)
        << "owned, tool and small windows are never the main one";
    EXPECT_EQ(PickHiddenMainWindow({{{0, 0, 1920, 1080}, WS_POPUP | WS_THICKFRAME, 0, false},
                                    {{0, 0, 400, 300}, WS_OVERLAPPEDWINDOW, 0, false},
                                    {{152, 152, 2880, 1591}, WS_CAPTION | WS_THICKFRAME, 0, false}}),
              2)
        << "the largest captioned window comes before a larger uncaptioned one";
    EXPECT_EQ(PickHiddenMainWindow({{{0, 0, 300, 200}, WS_POPUP | WS_THICKFRAME, 0, false}, {{0, 0, 1280, 800}, WS_POPUP | WS_THICKFRAME, 0, false}}), 1)
        << "among uncaptioned custom-chrome windows the largest";
    EXPECT_EQ(PickHiddenMainWindow({{{0, 0, 1134, 361}, WS_POPUP, 0, false}, {{0, 0, 1134, 361}, WS_POPUP, WS_EX_TOPMOST, false}}), -1)
        << "frameless popup overlays without app frame style are skipped";
}

TEST(AppProcessesTest, StickyMultiInstancePinBinding)
{
    const std::vector<bool> isMulti{false, true, false};
    std::vector<uint32_t> boundPid;
    std::vector<uint64_t> boundCreated;
    bool pid100Alive = true;
    auto aliveFn = [&](size_t, uint32_t pid, uint64_t created) { return pid == 100 && created == 1000 && pid100Alive; };

    // Two WeChat/QQ instances running: slot 1 binds deterministically to oldest (pid=100, created=1000).
    AssignMultiInstancePinSlots(isMulti, {{1, 200, 2000}, {1, 100, 1000}}, boundPid, boundCreated, aliveFn);
    EXPECT_EQ(boundPid, (std::vector<uint32_t>{0, 100, 0}));
    EXPECT_EQ(boundCreated, (std::vector<uint64_t>{0, 1000, 0}));

    // Instance 100 hides to tray (not in scan) while 200 stays visible: slot keeps 100, 200 does not jump slots.
    AssignMultiInstancePinSlots(isMulti, {{1, 200, 2000}}, boundPid, boundCreated, aliveFn);
    EXPECT_EQ(boundPid, (std::vector<uint32_t>{0, 100, 0}));

    // Instance 100 reopens: stays bound to slot 1.
    AssignMultiInstancePinSlots(isMulti, {{1, 200, 2000}, {1, 100, 1000}}, boundPid, boundCreated, aliveFn);
    EXPECT_EQ(boundPid, (std::vector<uint32_t>{0, 100, 0}));

    // Instance 100 exits (aliveFn returns false) while 200 is still running: slot binds to 200.
    pid100Alive = false;
    AssignMultiInstancePinSlots(isMulti, {{1, 200, 2000}}, boundPid, boundCreated, aliveFn);
    EXPECT_EQ(boundPid, (std::vector<uint32_t>{0, 200, 0}));
    EXPECT_EQ(boundCreated, (std::vector<uint64_t>{0, 2000, 0}));

    // Instance 200 exits and OS recycles PID 200 for a new instance with created=3000 before next rebuild:
    // stale binding must rebind to created=3000 rather than preserving 2000.
    AssignMultiInstancePinSlots(isMulti, {{1, 200, 3000}}, boundPid, boundCreated, aliveFn);
    EXPECT_EQ(boundPid, (std::vector<uint32_t>{0, 200, 0}));
    EXPECT_EQ(boundCreated, (std::vector<uint64_t>{0, 3000, 0}));

    // Instance 200 exits too (or PID reused with wrong creation time): slot clears to 0.
    AssignMultiInstancePinSlots(isMulti, {}, boundPid, boundCreated, aliveFn);
    EXPECT_EQ(boundPid, (std::vector<uint32_t>{0, 0, 0}));
}

TEST(AppProcessesTest, PidScopedTerminationAndTree)
{
    const fs::path self = SelfPath();
    ASSERT_FALSE(self.empty());
    Fixture fixture;
    ASSERT_FALSE(fixture.root.empty());

    const auto app = fixture.Copy(self, L"wechat", L"probe.exe");
    const auto helper = fixture.Copy(self, L"wechat\\bin", L"helper.exe");
    const auto ev1Name = L"Local\\AtriumPidScope1-" + std::to_wstring(GetCurrentProcessId());
    const auto ev2Name = L"Local\\AtriumPidScope2-" + std::to_wstring(GetCurrentProcessId());
    Handle ev1(CreateEventW(nullptr, TRUE, FALSE, ev1Name.c_str()), CloseHandle);
    Handle ev2(CreateEventW(nullptr, TRUE, FALSE, ev2Name.c_str()), CloseHandle);
    ASSERT_TRUE(ev1 && ev2);

    // Instance A (with child helper) and sibling Instance B (same exe).
    fixture.children.push_back(Spawn(app, {L"--probe", ev1Name, helper.wstring()}));
    ASSERT_TRUE(bool(fixture.children[0]));
    ASSERT_EQ(WaitForSingleObject(ev1.get(), 5000), WAIT_OBJECT_0);
    fixture.children.push_back(FindProcess(helper));
    ASSERT_TRUE(bool(fixture.children[1]));
    fixture.children.push_back(Spawn(app, {L"--probe", ev2Name}));
    ASSERT_TRUE(bool(fixture.children[2]));
    ASSERT_EQ(WaitForSingleObject(ev2.get(), 5000), WAIT_OBJECT_0);

    auto createdOf = [](HANDLE h) -> uint64_t {
        FILETIME c{}, e{}, k{}, u{};
        return GetProcessTimes(h, &c, &e, &k, &u) ? ((uint64_t(c.dwHighDateTime) << 32) | c.dwLowDateTime) : 0;
    };
    const DWORD pidA = GetProcessId(fixture.children[0].get());
    const DWORD helperPidA = GetProcessId(fixture.children[1].get());
    const DWORD pidB = GetProcessId(fixture.children[2].get());
    const uint64_t createdA = createdOf(fixture.children[0].get());
    const uint64_t createdB = createdOf(fixture.children[2].get());
    ASSERT_TRUE(pidA && helperPidA && pidB && createdA && createdB);

    // ExpandAppProcessTree includes Instance A + its child helper, excludes sibling Instance B.
    const AppProcessIdentity targetA{app.wstring(), {}, pidA, createdA};
    const auto treeA = ExpandAppProcessTree({&targetA, 1});
    EXPECT_TRUE(std::ranges::any_of(treeA, [&](const AppProcessIdentity& id) { return id.pid == pidA; })) << "tree includes target root PID";
    EXPECT_TRUE(std::ranges::any_of(treeA, [&](const AppProcessIdentity& id) { return id.pid == helperPidA; })) << "tree includes child utility/helper PID";
    EXPECT_FALSE(std::ranges::any_of(treeA, [&](const AppProcessIdentity& id) { return id.pid == pidB; })) << "tree excludes sibling messenger instance";

    // PID-reuse guard: mismatched creation time rejects both tree expansion and termination.
    const AppProcessIdentity staleB{app.wstring(), {}, pidB, createdB + 1};
    EXPECT_TRUE(ExpandAppProcessTree({&staleB, 1}).empty()) << "stale creation time fails PID-reuse guard";
    EXPECT_TRUE(TerminateAppProcesses({&staleB, 1}));
    EXPECT_EQ(WaitForSingleObject(fixture.children[2].get(), 0), static_cast<DWORD>(WAIT_TIMEOUT)) << "stale creation time must not kill live process";

    // Terminating Instance A kills A + its child helper, leaving sibling Instance B running.
    EXPECT_TRUE(TerminateAppProcesses({&targetA, 1}));
    EXPECT_EQ(WaitForSingleObject(fixture.children[0].get(), 5000), WAIT_OBJECT_0) << "instance A exits";
    EXPECT_EQ(WaitForSingleObject(fixture.children[1].get(), 5000), WAIT_OBJECT_0) << "instance A child helper exits";
    EXPECT_EQ(WaitForSingleObject(fixture.children[2].get(), 0), static_cast<DWORD>(WAIT_TIMEOUT)) << "sibling instance B stays alive";
}

TEST(AppProcessesTest, BrowserExesSkipHiddenMainWindowRestore)
{
    const fs::path self = SelfPath();
    ASSERT_FALSE(self.empty());
    Fixture fixture;
    ASSERT_FALSE(fixture.root.empty());

    const auto normalExe = fixture.Copy(self, L"normal", L"probe.exe");
    const auto edgeExe = fixture.Copy(self, L"browser", L"msedge.exe");
    const auto evNormalName = L"Local\\AtriumHiddenNormal-" + std::to_wstring(GetCurrentProcessId());
    const auto evEdgeName = L"Local\\AtriumHiddenEdge-" + std::to_wstring(GetCurrentProcessId());
    Handle evNormal(CreateEventW(nullptr, TRUE, FALSE, evNormalName.c_str()), CloseHandle);
    Handle evEdge(CreateEventW(nullptr, TRUE, FALSE, evEdgeName.c_str()), CloseHandle);
    ASSERT_TRUE(evNormal && evEdge);

    fixture.children.push_back(Spawn(normalExe, {L"--probe-hidden", evNormalName}));
    fixture.children.push_back(Spawn(edgeExe, {L"--probe-hidden", evEdgeName}));
    ASSERT_TRUE(bool(fixture.children[0]) && bool(fixture.children[1]));
    ASSERT_EQ(WaitForSingleObject(evNormal.get(), 5000), WAIT_OBJECT_0);
    ASSERT_EQ(WaitForSingleObject(evEdge.get(), 5000), WAIT_OBJECT_0);

    const DWORD normalPid = GetProcessId(fixture.children[0].get());
    const DWORD edgePid = GetProcessId(fixture.children[1].get());
    EXPECT_NE(detail::FindHiddenMainWindowForExe(normalExe.wstring(), normalPid), nullptr) << "non-browser hidden main window is still found";
    EXPECT_EQ(detail::FindHiddenMainWindowForExe(edgeExe.wstring(), edgePid), nullptr) << "#589: msedge.exe hidden background window is never restored";
    for (const wchar_t* browser : {L"C:\\Apps\\chrome.exe", L"C:\\Apps\\firefox.exe", L"C:\\Apps\\brave.exe", L"C:\\Apps\\opera.exe", L"C:\\Apps\\vivaldi.exe",
                                   L"C:\\Apps\\chromium.exe"})
        EXPECT_EQ(detail::FindHiddenMainWindowForExe(browser), nullptr) << "#589: browser exe skipped";
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc >= 3 && std::wstring(argv[1]) == L"--probe-hidden") {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.lpszClassName = L"AtriumHiddenProbe";
        RegisterClassW(&wc);
        HWND hidden = CreateWindowExW(0, wc.lpszClassName, L"Hidden Main", WS_OVERLAPPEDWINDOW, 100, 100, 800, 600, nullptr, nullptr, nullptr, nullptr);
        if (!hidden)
            return 1;
        Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, argv[2]), CloseHandle);
        if (!ready || !SetEvent(ready.get()))
            return 1;
        Handle idle(CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle);
        if (idle)
            WaitForSingleObject(idle.get(), INFINITE);
        DestroyWindow(hidden);
        return 0;
    }
    if (argc >= 3 && std::wstring(argv[1]) == L"--probe") {
        if (argc > 3) {
            std::vector<std::wstring> arguments{L"--probe", argv[2]};
            for (int i = 4; i < argc; ++i)
                arguments.emplace_back(argv[i]);
            auto child = Spawn(argv[3], arguments);
            if (!child)
                return 1;
        } else {
            Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, argv[2]), CloseHandle);
            if (!ready || !SetEvent(ready.get())) {
                std::cerr << "FAIL: signal probe readiness\n";
                return 1;
            }
        }
        Handle idle(CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle);
        if (idle)
            WaitForSingleObject(idle.get(), INFINITE);
        return 0;
    }

    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
