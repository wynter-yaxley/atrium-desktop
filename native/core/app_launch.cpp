#include "app_launch.h"

#include "guard_process.h"
#include "host_messages.h"
#include "lifecycle_server.h"
#include "localization.h"
#include "log.h"
#include "settings.h"
#include "shell/app_registration.h"
#include "shell/desktop_agent_host.h"
#include "shell/logon_task.h"
#include "shell/process_integrity.h"
#include "shell/shell_launch.h"
#include "win32_path.h"

#include <shellapi.h>

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace atrium {

namespace {

struct AtriumWindowInfo {
    DWORD pid = 0;
    std::wstring imagePath;
};

AtriumWindowInfo VerifiedAtriumWindowInfo(HWND window)
{
    if (!window)
        return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!pid)
        return {};
    const std::wstring image = ProcessImagePath(pid);
    const size_t slash = image.find_last_of(L"\\/");
    const std::wstring base = slash == std::wstring::npos ? image : image.substr(slash + 1);
    if (!image.empty() && FoldCase(base) == L"atrium.exe")
        return {pid, image};
    return {};
}

bool AdvanceGenerationOrRelease(HANDLE mutex, int& exitCode, const wchar_t* reason)
{
    if (AdvanceInstanceGeneration())
        return true;
    Log(L"core: could not advance instance generation (%s); exiting", reason);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    exitCode = 1;
    return false;
}

bool SignalOtherOpenSettings(HWND other)
{
    if (other && PostMessageW(other, WM_OPEN_SETTINGS, 0, 0) != 0)
        return true;
    const DWORD err = other ? GetLastError() : ERROR_ACCESS_DENIED;
    if (other && err != ERROR_ACCESS_DENIED)
        return false;
    const std::wstring selfExe = ModulePath();
    const bool sameOrUnknown = !other || SameExecutableWindow(other, selfExe);
    const AtriumWindowInfo otherInfo = VerifiedAtriumWindowInfo(other);
    if (!sameOrUnknown && otherInfo.imagePath.empty())
        return false;
    LifecycleReply reply;
    return SendLifecycleCommand(L"open-settings", {}, &reply, {}, 2000, otherInfo.pid, sameOrUnknown ? selfExe : otherInfo.imagePath) && reply.ok;
}

bool QuitOtherInstance(HWND other, DWORD timeoutMs, const std::wstring& expectedExePath = {})
{
    const AtriumWindowInfo otherInfo = VerifiedAtriumWindowInfo(other);
    DWORD pid = otherInfo.pid;
    if (!pid) {
        LifecycleReply ping;
        if (SendLifecycleCommand(L"ping", {}, &ping, {}, 2000, 0, expectedExePath) && ping.ok)
            pid = ping.pid;
    }
    HANDLE process = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    bool sent = other && PostMessageW(other, WM_CLOSE, 0, 0) != 0;
    if (!sent) {
        const DWORD err = other ? GetLastError() : ERROR_ACCESS_DENIED;
        if (!other || err == ERROR_ACCESS_DENIED) {
            LifecycleReply reply;
            sent = SendLifecycleCommand(L"quit", {}, &reply, {}, 2000, pid, expectedExePath) && reply.ok;
        }
    }
    if (!sent) {
        if (process)
            CloseHandle(process);
        return false;
    }
    bool exited = false;
    if (process) {
        exited = WaitForSingleObject(process, timeoutMs) == WAIT_OBJECT_0;
        CloseHandle(process);
    } else {
        const ULONGLONG deadline = GetTickCount64() + timeoutMs;
        while (GetTickCount64() < deadline) {
            LifecycleReply ping;
            if (!SendLifecycleCommand(L"ping", {}, &ping, {}, 250, pid, expectedExePath) || !ping.ok) {
                exited = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
    WaitForGuard();
    return exited;
}

std::optional<int> SettingsPageIndex(const wchar_t* page)
{
    if (!page || !*page)
        return std::nullopt;
    static constexpr std::pair<std::wstring_view, int> kPages[] = {
        {L"material", 0}, {L"shape", 1},      {L"dock", 2},     {L"notify", 3},     {L"widgets", 4},  {L"stage", 5},  {L"displays", 6}, {L"system", 7},
        {L"design", 8},   {L"about", 9},      {L"start", 10},   {L"tray", 11},      {L"status", 12},  {L"clock", 13}, {L"ime", 14},     {L"nowplaying", 15},
        {L"stacks", 16},  {L"launchpad", 17}, {L"menubar", 18}, {L"spotlight", 19}, {L"sidebar", 20}, {L"icons", 21},
    };
    const std::wstring_view id(page);
    for (const auto& [name, index] : kPages) {
        if (name == id)
            return index;
    }
    return std::nullopt;
}

LPARAM SettingsWidgetTarget(const std::wstring& widget, bool addFrom)
{
    if (widget.empty() || widget.size() > 8)
        return 0;
    for (wchar_t ch : widget) {
        if (!std::iswxdigit(ch))
            return 0;
    }
    errno = 0;
    wchar_t* end = nullptr;
    const unsigned long parsed = std::wcstoul(widget.c_str(), &end, 16);
    if (errno == ERANGE || end != widget.c_str() + widget.size())
        return 0;
    const uint32_t id = static_cast<uint32_t>(parsed);
    return id == 0 ? 0 : (addFrom ? -static_cast<LPARAM>(id) : static_cast<LPARAM>(id));
}

bool ActivateExistingSettingsWindow(const std::wstring& exe, const wchar_t* page, const std::wstring& widget, bool addFrom)
{
    struct Match {
        const std::wstring* exe = nullptr;
        HWND hwnd = nullptr;
    };
    Match match{&exe, nullptr};
    EnumWindows(
        [](HWND hwnd, LPARAM data) -> BOOL {
            if (!IsWindow(hwnd) || !GetPropW(hwnd, L"Atrium.Settings.Window"))
                return TRUE;
            auto* m = reinterpret_cast<Match*>(data);
            if (!SameExecutableWindow(hwnd, *m->exe))
                return TRUE;
            m->hwnd = hwnd;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&match));
    if (!match.hwnd || !IsWindow(match.hwnd))
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(match.hwnd, &pid);
    if (pid)
        AllowSetForegroundWindow(pid);
    ShowWindowAsync(match.hwnd, IsIconic(match.hwnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(match.hwnd);
    if (const auto pageIndex = SettingsPageIndex(page)) {
        constexpr UINT kOpenPageMessage = WM_APP + 31; // App.OpenPageMessage
        if (!PostMessageW(match.hwnd, kOpenPageMessage, static_cast<WPARAM>(*pageIndex), SettingsWidgetTarget(widget, addFrom)))
            return false;
    }
    return true;
}

void OpenSettingsImpl(const wchar_t* page, bool showErrorUi, const std::wstring& widget = {}, bool addFrom = false)
{
    const std::wstring dir = ExeDir();
    std::vector<std::wstring> candidates = {dir + L"\\Settings\\Atrium.Settings.exe", dir + L"\\Atrium.Settings.exe"};
    // A development build (native\build\win-x64\Release): the packaged settings app of the same repository.
    for (std::wstring up = dir; IsDevelopmentBuild(); candidates.push_back(up + L"\\dist\\Development\\Atrium\\Settings\\Atrium.Settings.exe")) {
        const size_t pos = up.find_last_of(L'\\');
        if (pos == std::wstring::npos || pos <= 2)
            break;
        up.resize(pos);
    }
    for (const std::wstring& exe : candidates) {
        if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES)
            continue;
        if (ActivateExistingSettingsWindow(exe, page, widget, addFrom))
            return;
        std::wstring args = FormatSettingsLaunchArgs(page, DataDirectoryArgs());
        if (!widget.empty())
            args += (addFrom ? L" --add-from " : L" --widget ") + widget;
        // The settings app keeps a single instance itself and activates it; fail closed if delegation fails.
        LaunchRequest req;
        req.target = exe;
        req.parameters = args;
        req.kind = LaunchTargetKind::Executable;
        req.privilege = LaunchPrivilege::ShellDefault;
        req.show = SW_SHOWNORMAL;
        const LaunchResult result = ShellLaunch(req);
        if (result.outcome == LaunchOutcome::Succeeded)
            return;
        Log(L"settings: could not launch %s (outcome=%d, err=%lu)", exe.c_str(), int(result.outcome), result.error);
        if (showErrorUi && result.outcome == LaunchOutcome::Failed) {
            std::wstring message = std::wstring(Tr(L"Could not start")) + L"\n" + exe;
            if (result.error)
                message += L"\nWin32 " + std::to_wstring(result.error);
            MessageBoxW(nullptr, message.c_str(), L"Atrium", MB_ICONWARNING);
        }
        return;
    }
    Log(L"settings: Atrium.Settings.exe not found next to %s", dir.c_str());
    if (showErrorUi) {
        MessageBoxW(nullptr, Tr(L"Atrium.Settings.exe was not found. Make sure the Settings folder in the installation directory is complete."), L"Atrium",
                    MB_ICONWARNING);
    }
}

} // namespace

std::wstring ExeDir() { return ParentDirectoryPath(ModulePath()); }

// page: the settings app opens on it ("widgets"); an open window just comes to the front.
void OpenSettings(const wchar_t* page, const std::wstring& widget, bool addFrom) { OpenSettingsImpl(page, true, widget, addFrom); }

void OpenSettingsQuiet(const wchar_t* page) { OpenSettingsImpl(page, false); }

std::thread StartLogonUpdate(const Settings& settings)
{
    if (!ShouldSyncStartupOnLaunch(IsDevelopmentBuild(), IsRegisteredApplication(ExeDir()), settings.startOnLogin,
                                   ParseStartupMode(settings.startupMode) == StartupMode::Run && StartupTurnedOff()))
        return {};
    return std::thread([mode = settings.startupMode] {
        if (!UpdateLogonTask(true, mode))
            Log(L"startup: could not update the Windows logon entry");
    });
}

std::optional<int> HandleLaunchCommand(const CoreLaunchOptions& launch, HINSTANCE instance)
{
    if (launch.uninstall) {
        if (MessageBoxW(nullptr, Tr(L"Uninstall Atrium? Your personal settings and desktop widget layout will be kept."), L"Atrium",
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND) != IDYES)
            return 0;
        wchar_t system[MAX_PATH]{};
        GetSystemDirectoryW(system, MAX_PATH);
        const std::wstring powershell = std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
        const std::wstring arguments = L"-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + ExeDir() + L"\\Uninstall.ps1\" -Confirmed";
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", powershell.c_str(), arguments.c_str(), nullptr, SW_HIDE)) > 32 ? 0 : 1;
    }
    if (launch.desktopAgent)
        return launch.desktopAgentCorePid ?
                   RunDesktopAgent(launch.desktopAgentCorePid, launch.desktopAgentGeneration, instance ? instance : GetModuleHandleW(nullptr)) :
                   1;
    if (launch.guard)
        return launch.guardPid ? RunGuard(launch.guardPid, kHostClass, launch.guardGeneration) : 1;
    if (!launch.exitRequested)
        return std::nullopt;
    const std::wstring selfExe = ModulePath();
    HWND other = FindWindowForExecutable(kHostClass, selfExe);
    if (!other)
        return 0;
    return QuitOtherInstance(other, 10000, selfExe) ? 0 : 1;
}

bool ReplaceOtherInstanceIfConfirmed(HWND other, bool same, const std::wstring& selfExe)
{
    if (!same && other &&
        MessageBoxW(nullptr, Tr(L"Atrium is running from another location. Quit it and use the version in this folder?"), L"Atrium",
                    MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) != IDYES) {
        return false;
    }
    if (same || !other)
        return QuitOtherInstance(other, 15000, selfExe);
    const AtriumWindowInfo otherInfo = VerifiedAtriumWindowInfo(other);
    if (!otherInfo.imagePath.empty())
        return QuitOtherInstance(other, 15000, otherInfo.imagePath);
    Log(L"core: refusing to replace other instance because its executable path could not be verified");
    return false;
}

HANDLE AcquireInstanceMutex(int& exitCode, bool replace)
{
    KernelObjectSecurity security = KernelObjectSecurity::CreateSameUserMutex();
    if (!security.Valid()) {
        Log(L"core: could not build security descriptor for instance mutex (%lu)", GetLastError());
        exitCode = 1;
        return nullptr;
    }
    HANDLE mutex = CreateMutexExW(security.Get(), kInstanceMutex, CREATE_MUTEX_INITIAL_OWNER, MUTEX_ALL_ACCESS);
    const DWORD err = GetLastError();
    if (!mutex && err != ERROR_ACCESS_DENIED) {
        exitCode = 1;
        return nullptr;
    }
    if (mutex && err != ERROR_ALREADY_EXISTS) {
        if (!AdvanceGenerationOrRelease(mutex, exitCode, L"initial"))
            return nullptr;
        return mutex;
    }
    const std::wstring selfExe = ModulePath();
    HWND other = FindWindowW(kHostClass, nullptr);
    const bool same = other && SameExecutableWindow(other, selfExe);
    if ((same || !other) && !replace) {
        SignalOtherOpenSettings(other);
        if (mutex)
            CloseHandle(mutex);
        exitCode = 0;
        return nullptr;
    }
    const bool replaced = (other || replace || err == ERROR_ACCESS_DENIED) && ReplaceOtherInstanceIfConfirmed(other, same, selfExe);
    if (!replaced && replace && mutex && err == ERROR_ALREADY_EXISTS) {
        const DWORD wait = WaitForSingleObject(mutex, 15000);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
            WaitForGuard();
            if (!AdvanceGenerationOrRelease(mutex, exitCode, L"exiting takeover"))
                return nullptr;
            Log(L"core: took over from an exiting instance");
            return mutex;
        }
    }
    if (mutex)
        CloseHandle(mutex);
    if (!replaced) {
        exitCode = 0;
        return nullptr;
    }
    mutex = CreateMutexExW(security.Get(), kInstanceMutex, CREATE_MUTEX_INITIAL_OWNER, MUTEX_ALL_ACCESS);
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex)
            CloseHandle(mutex);
        exitCode = 0;
        return nullptr;
    }
    if (!AdvanceGenerationOrRelease(mutex, exitCode, L"replacement takeover"))
        return nullptr;
    Log(L"core: took over from %s", same ? L"an existing instance" : L"the copy at another location");
    return mutex;
}

} // namespace atrium
