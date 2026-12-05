#include "shell/wireless_battery.h"

#include "log.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cstddef>
#include <cwctype>
#include <string>
#include <vector>

namespace atrium {

namespace {

std::wstring ExeDirectory()
{
    wchar_t path[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!n || n >= MAX_PATH)
        return {};
    std::wstring s(path, n);
    const size_t slash = s.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring() : s.substr(0, slash);
}

std::wstring LocalAppData()
{
    wchar_t buf[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(buf, n) : std::wstring();
}

std::wstring KnownFolder(REFKNOWNFOLDERID id)
{
    PWSTR p = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &p)) || !p)
        return {};
    std::wstring s = p;
    CoTaskMemFree(p);
    return s;
}

bool FileExists(const std::wstring& path) { return !path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

void Trim(std::wstring& s)
{
    const auto space = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r'; };
    while (!s.empty() && space(s.back()))
        s.pop_back();
    size_t i = 0;
    while (i < s.size() && space(s[i]))
        ++i;
    s.erase(0, i);
}

std::wstring Lower(std::wstring s)
{
    for (wchar_t& c : s)
        c = wchar_t(std::towlower(c));
    return s;
}

bool Has(const std::wstring& haystack, const wchar_t* needle) { return haystack.find(needle) != std::wstring::npos; }

// The monitor prints name, transport and brand before the level, so the device
// kind has to come from the name ("MX Master 3S", "耳机", "Keyboard").
BluetoothKind KindOfName(const std::wstring& name)
{
    const std::wstring n = Lower(name);
    if (Has(n, L"mouse") || Has(n, L"鼠标") || Has(n, L"mice"))
        return BluetoothKind::Mouse;
    if (Has(n, L"keyboard") || Has(n, L"键盘"))
        return BluetoothKind::Keyboard;
    if (Has(n, L"headset") || Has(n, L"headphone") || Has(n, L"earbud") || Has(n, L"airpods") || Has(n, L"buds") ||
        Has(n, L"耳机") || Has(n, L"耳麦"))
        return BluetoothKind::Headset;
    if (Has(n, L"gamepad") || Has(n, L"controller") || Has(n, L"手柄"))
        return BluetoothKind::Gamepad;
    if (Has(n, L"pen") || Has(n, L"stylus") || Has(n, L"触控笔"))
        return BluetoothKind::Pen;
    return BluetoothKind::Other;
}

// One line of `--list`:
//   name  [transport]  {brand}  78%   (key)
//   name  [transport]  ...  off / not connected   (key)
// A level that is not a percentage ("unknown", a sleeping device) is skipped.
bool ParseLine(const std::wstring& line, BluetoothBattery& out)
{
    const size_t bracket = line.find(L"  [");
    if (bracket == std::wstring::npos || bracket == 0)
        return false;
    std::wstring name = line.substr(0, bracket);
    Trim(name);
    if (name.empty())
        return false;

    const size_t key = line.rfind(L'(');
    const std::wstring head = key == std::wstring::npos ? line : line.substr(0, key);
    if (Has(head, L"off / not connected") || Has(head, L"asleep"))
        return false;

    const size_t percent = head.rfind(L'%');
    if (percent == std::wstring::npos)
        return false;
    size_t begin = percent;
    while (begin > 0 && std::iswdigit(head[begin - 1]))
        --begin;
    if (begin == percent)
        return false;
    const int level = std::stoi(head.substr(begin, percent - begin));
    if (level < 0 || level > 100)
        return false;

    out.name = std::move(name);
    out.kind = KindOfName(out.name);
    out.percent = level;
    return true;
}

std::vector<BluetoothBattery> ParseText(std::string_view utf8)
{
    if (utf8.empty())
        return {};
    const int wide = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    std::wstring text(size_t(wide), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), text.data(), wide);

    std::vector<BluetoothBattery> out;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(L'\n', at);
        if (end == std::wstring::npos)
            end = text.size();
        BluetoothBattery device;
        if (ParseLine(text.substr(at, end - at), device))
            out.push_back(std::move(device));
        at = end + 1;
    }
    std::ranges::sort(out, [](const BluetoothBattery& a, const BluetoothBattery& b) { return a.name < b.name; });
    return out;
}

} // namespace

std::vector<BluetoothBattery> ParseWirelessBatteryList(std::string_view text) { return ParseText(text); }

std::wstring WirelessBatteryPath()
{
    wchar_t env[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"WIRELESS_BATTERY_EXE", env, MAX_PATH);
    if (n && n < MAX_PATH && FileExists(env))
        return env;

    std::vector<std::wstring> candidates;
    if (const std::wstring dir = ExeDirectory(); !dir.empty())
        candidates.push_back(dir + L"\\WirelessBattery.exe");
    if (const std::wstring local = LocalAppData(); !local.empty()) {
        candidates.push_back(local + L"\\Atrium\\WirelessBattery.exe");
        candidates.push_back(local + L"\\Programs\\Wireless Battery\\WirelessBattery.exe");
    }
    if (const std::wstring programFiles = KnownFolder(FOLDERID_ProgramFiles); !programFiles.empty())
        candidates.push_back(programFiles + L"\\Wireless Battery\\WirelessBattery.exe");
    for (const std::wstring& path : candidates)
        if (FileExists(path))
            return path;
    return {};
}

std::vector<BluetoothBattery> ReadWirelessBatteries()
{
    const std::wstring exe = WirelessBatteryPath();
    if (exe.empty())
        return {};

    SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &inherit, 0))
        return {};
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writeEnd;
    si.hStdError = writeEnd;
    si.hStdInput = nullptr;
    PROCESS_INFORMATION pi{};
    std::wstring command = L"\"" + exe + L"\" --list";
    const BOOL started = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(writeEnd);
    if (!started) {
        Log(L"wireless: could not start the monitor (%lu)", GetLastError());
        CloseHandle(readEnd);
        return {};
    }

    std::string text;
    char buffer[4096];
    constexpr ULONGLONG kGiveUpMs = 10 * 1000; // a BLE scan can take a few seconds; never hang the widget
    const ULONGLONG from = GetTickCount64();
    for (;;) {
        DWORD available = 0;
        if (PeekNamedPipe(readEnd, nullptr, 0, nullptr, &available, nullptr) && available) {
            DWORD got = 0;
            if (ReadFile(readEnd, buffer, sizeof(buffer), &got, nullptr) && got)
                text.append(buffer, got);
            continue;
        }
        if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0)
            break;
        if (GetTickCount64() - from > kGiveUpMs) {
            Log(L"wireless: the monitor is still running after %llu ms, stopped", kGiveUpMs);
            TerminateProcess(pi.hProcess, 1);
            break;
        }
    }
    for (;;) { // what is left in the pipe once it has written and exited
        DWORD got = 0;
        if (!ReadFile(readEnd, buffer, sizeof(buffer), &got, nullptr) || !got)
            break;
        text.append(buffer, got);
    }
    CloseHandle(readEnd);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return ParseWirelessBatteryList(text);
}

} // namespace atrium
