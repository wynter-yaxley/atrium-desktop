// The chat apps Atrium's notification sources name one by one (WeChat, QQ, Feishu, WeCom,
// DingTalk): which of them a notice or a program is, and the plain card for a message that
// came with no text to show.
//
// Each flashes for a new message: its window (FlashWindowEx, HSHELL_FLASH, also a window hidden
// in the tray) or its tray icon. Where its text is read (WeChat's chat list, Feishu's popup, QQ's
// Windows notification) a card follows within moments. A flash no card followed (WeCom and
// DingTalk publish nothing readable; WeChat in the tray before its window was ever opened) still
// gets one: "WeChat · New message", as the reference notifiers do. QQ is excluded:
// its continuing unread-icon flashes are not evidence of new messages; use actual Windows notices.
#pragma once

#include <windows.h>

#include <algorithm>
#include <array>
#include <cwctype>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace atrium {

enum class Messenger { None = -1, WeChat, QQ, Feishu, WeCom, DingTalk, Count };

struct MessengerInfo {
    const wchar_t* key;  // the notice source and the settings' name ("wechat")
    const wchar_t* name; // English display name (Tr)
    std::array<const wchar_t*, 4> exes; // program file names, lower case
    std::array<const wchar_t*, 4> names; // how a Windows notification names it (lower case)
};

inline const MessengerInfo& InfoOf(Messenger m)
{
    static const MessengerInfo kInfo[] = {
        {L"wechat", L"WeChat", {L"weixin.exe", L"wechat.exe", nullptr, nullptr}, {L"weixin", L"wechat", L"微信", nullptr}},
        {L"qq", L"QQ", {L"qq.exe", L"tim.exe", nullptr, nullptr}, {L"qq", L"tim", nullptr, nullptr}},
        {L"feishu", L"Feishu", {L"feishu.exe", L"lark.exe", nullptr, nullptr}, {L"feishu", L"lark", L"飞书", nullptr}},
        {L"wecom", L"WeCom", {L"wxwork.exe", L"wecom.exe", L"wxworklocal.exe", L"wxworklocalpro.exe"}, {L"wxwork", L"wecom", L"企业微信", nullptr}},
        {L"dingtalk", L"DingTalk", {L"dingtalk.exe", nullptr, nullptr, nullptr}, {L"dingtalk", L"钉钉", nullptr, nullptr}},
    };
    return kInfo[int(m)];
}

inline std::wstring MessengerLower(std::wstring s)
{
    if (!s.empty())
        CharLowerBuffW(s.data(), DWORD(s.size()));
    return s;
}

// A program (a full path or a file name).
inline Messenger MessengerOfProgram(const std::wstring& program)
{
    std::wstring file = MessengerLower(program.substr(program.find_last_of(L"\\/") + 1));
    for (int i = 0; i < int(Messenger::Count); ++i)
        for (const wchar_t* exe : InfoOf(Messenger(i)).exes)
            if (exe && file == exe)
                return Messenger(i);
    return Messenger::None;
}

namespace detail {

inline std::wstring_view StripMessengerPidSuffix(std::wstring_view raw)
{
    if (const size_t pidPos = raw.rfind(L"#pid:"); pidPos != std::wstring_view::npos) {
        const std::wstring_view tail = raw.substr(pidPos + 5);
        if (!tail.empty() && std::ranges::all_of(tail, [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
            return raw.substr(0, pidPos);
    }
    return raw;
}

template<size_t ExactN, size_t SuffixN> inline bool MatchesMessengerAumid(std::wstring_view raw, const std::array<std::wstring_view, ExactN>& exacts,
                                                                          const std::array<std::wstring_view, SuffixN>& suffixes)
{
    raw = StripMessengerPidSuffix(raw);
    if (raw.empty() || raw.find(L'\\') != std::wstring_view::npos || raw.find(L'/') != std::wstring_view::npos)
        return false;
    const std::wstring lower = MessengerLower(std::wstring(raw));
    const size_t bang = lower.find(L'!');
    const std::wstring_view pkg = bang == std::wstring::npos ? std::wstring_view(lower) : std::wstring_view(lower).substr(0, bang);
    if (pkg.empty())
        return false;
    const size_t under = pkg.find(L'_');
    const std::wstring_view stem = under == std::wstring_view::npos ? pkg : pkg.substr(0, under);
    const auto matches = [&](std::wstring_view value) {
        if (value.empty())
            return false;
        return std::ranges::any_of(exacts, [&](std::wstring_view exact) { return value == exact; }) ||
               std::ranges::any_of(suffixes, [&](std::wstring_view suffix) { return value.size() > suffix.size() && value.ends_with(suffix); });
    };
    return matches(pkg) || (stem.size() != pkg.size() && matches(stem));
}

} // namespace detail

// Bounded AUMID/key checks for QQ/TIM and WeChat (never substring-matching QQMusic, QQBrowser, etc.).
inline bool IsQqAumidOrKey(std::wstring_view raw)
{
    static constexpr std::array<std::wstring_view, 7> kExact = {
        L"qq", L"tim", L"tencent.qq", L"tencent.tim", L"tencentqq", L"qqdesktop", L"qqnt",
    };
    static constexpr std::array<std::wstring_view, 5> kSuffix = {
        L".qq", L".tim", L".qqnt", L".qqdesktop", L".tencentqq",
    };
    return detail::MatchesMessengerAumid(raw, kExact, kSuffix);
}

inline bool IsWeChatAumidOrKey(std::wstring_view raw)
{
    static constexpr std::array<std::wstring_view, 5> kExact = {
        L"wechat", L"weixin", L"tencent.wechat", L"tencent.weixin", L"xinwechat",
    };
    static constexpr std::array<std::wstring_view, 3> kSuffix = {
        L".wechat",
        L".weixin",
        L".xinwechat",
    };
    return detail::MatchesMessengerAumid(raw, kExact, kSuffix);
}

// True when `key` (exe path, exe name, AUMID, or instance key) identifies WeChat or QQ/TIM,
// which run multiple independent accounts side by side.
inline bool IsMultiInstanceMessenger(std::wstring_view key)
{
    key = detail::StripMessengerPidSuffix(key);
    if (key.empty())
        return false;
    const Messenger byExe = MessengerOfProgram(std::wstring(key));
    if (byExe == Messenger::WeChat || byExe == Messenger::QQ)
        return true;
    return IsQqAumidOrKey(key) || IsWeChatAumidOrKey(key);
}

// A notice: by its source ("wechat", "feishu", a plain card's), else a Windows notification by its
// sender: the AUMID ("QQ", a program path) or the shown name ("钉钉").
inline Messenger MessengerOfNotice(const std::wstring& source, const std::wstring& app, const std::wstring& appId)
{
    for (int i = 0; i < int(Messenger::Count); ++i)
        if (source == InfoOf(Messenger(i)).key)
            return Messenger(i);
    if (source != L"windows")
        return Messenger::None;
    if (Messenger m = MessengerOfProgram(appId); m != Messenger::None)
        return m;
    std::wstring id = MessengerLower(appId), shown = MessengerLower(app);
    if (size_t bang = id.find(L'!'); bang != std::wstring::npos) // packaged: "publisher.app_hash!App"
        id.resize(bang);
    for (int i = 0; i < int(Messenger::Count); ++i)
        for (const wchar_t* n : InfoOf(Messenger(i)).names)
            if (n && (id == n || shown == n || (wcslen(n) > 3 && id.find(n) != std::wstring::npos)))
                return Messenger(i);
    return Messenger::None;
}

// Flashes and cards per app instance (`pid`; 0 when the instance is unknown, e.g. a Windows toast).
// A flash after a quiet spell begins a burst; once the wait is over, a burst no card came for
// (from a little before it) is due its plain card. Within a burst, more flashes add nothing.
class MessengerAlerts {
public:
    static constexpr ULONGLONG kQuietMs = 8000, kWaitMs = 3000, kBeforeMs = 5000;

    struct DueAlert {
        Messenger messenger = Messenger::None;
        DWORD pid = 0;
        bool operator==(const DueAlert&) const = default;
    };

    // True when this flash begins a burst (check Due/DueInstances after kWaitMs).
    bool Flash(Messenger m, ULONGLONG now, DWORD pid = 0)
    {
        if (m == Messenger::None || m == Messenger::QQ)
            return false;
        State& s = state_[{m, pid}];
        const bool begins = !s.pending && (s.last == 0 || now - s.last >= kQuietMs);
        s.last = now;
        if (begins) {
            s.pending = true;
            s.burst = now;
        }
        return begins;
    }
    void Noticed(Messenger m, ULONGLONG now, DWORD pid = 0)
    {
        if (m == Messenger::None)
            return;
        if (pid != 0) {
            state_[{m, pid}].noticed = now;
            return;
        }
        state_[{m, 0}].noticed = now;
        for (auto& [key, s] : state_)
            if (key.first == m)
                s.noticed = now;
    }
    void Cancel(Messenger m, DWORD pid = 0)
    {
        if (m == Messenger::None)
            return;
        if (pid != 0) {
            if (auto it = state_.find({m, pid}); it != state_.end()) {
                it->second.pending = false;
                it->second.last = 0;
            }
            return;
        }
        for (auto& [key, s] : state_) {
            if (key.first == m) {
                s.pending = false;
                s.last = 0;
            }
        }
    }
    std::vector<DueAlert> DueInstances(ULONGLONG now, bool* waiting = nullptr)
    {
        std::vector<DueAlert> out;
        bool more = false;
        const ULONGLONG globalNoticedWeChat = state_.contains({Messenger::WeChat, 0}) ? state_[{Messenger::WeChat, 0}].noticed : 0;
        for (auto& [key, s] : state_) {
            if (!s.pending)
                continue;
            if (now - s.burst < kWaitMs) {
                more = true;
                continue;
            }
            s.pending = false;
            const ULONGLONG noticed = key.first == Messenger::WeChat ? std::max(s.noticed, globalNoticedWeChat) : s.noticed;
            if (!noticed || noticed + kBeforeMs < s.burst)
                out.push_back({key.first, key.second});
        }
        if (waiting)
            *waiting = more;
        return out;
    }
    // Backwards-compatible app-level projection for callers/tests without PID.
    std::vector<Messenger> Due(ULONGLONG now, bool* waiting = nullptr)
    {
        std::vector<Messenger> out;
        for (const DueAlert& alert : DueInstances(now, waiting))
            if (std::ranges::find(out, alert.messenger) == out.end())
                out.push_back(alert.messenger);
        return out;
    }

private:
    struct State {
        ULONGLONG burst = 0, last = 0, noticed = 0;
        bool pending = false;
    };
    std::map<std::pair<Messenger, DWORD>, State> state_;
};

struct MessengerSourceMeta {
    std::wstring program;
    std::wstring hostKey;
};

struct NoticeSourceSettings {
    bool bar = true;
    bool notifyListener = false;
    bool notifyWeChat = false;
    bool notifyQQ = false;
    bool notifyFeishu = false;
    bool notifyWeCom = false;
    bool notifyDingTalk = false;
};

// Returns whether a messenger's own notification toggle (or Other apps for None) is on.
inline bool MessengerEnabled(Messenger m, const NoticeSourceSettings& s)
{
    switch (m) {
    case Messenger::WeChat: return s.notifyWeChat;
    case Messenger::QQ: return s.notifyQQ;
    case Messenger::Feishu: return s.notifyFeishu;
    case Messenger::WeCom: return s.notifyWeCom;
    case Messenger::DingTalk: return s.notifyDingTalk;
    default: return s.notifyListener;
    }
}

// Gates incoming cards by source and resolved messenger without cross-source leakage.
inline bool NoticeSourceEnabled(std::wstring_view source, Messenger messenger, const NoticeSourceSettings& s)
{
    if (source == L"atrium")
        return s.bar;
    if (source == L"windows") {
        if (messenger == Messenger::QQ)
            return s.notifyQQ;
        if (messenger != Messenger::None)
            return s.notifyListener && MessengerEnabled(messenger, s);
        return s.notifyListener;
    }
    for (int i = 0; i < int(Messenger::Count); ++i)
        if (source == InfoOf(Messenger(i)).key)
            return MessengerEnabled(Messenger(i), s);
    return messenger != Messenger::None ? MessengerEnabled(messenger, s) : true;
}

// Tracks taskbar unread badge counts per (messenger, pid) when an app does not expose its own
// exact session unread total (QQ, Feishu, WeCom, DingTalk, or WeChat before its chat list opens).
// Opening the app's main window to the foreground acknowledges its pending count to zero.
class MessengerBadgeTracker {
public:
    void OnMessage(Messenger m, DWORD pid = 0)
    {
        if (m == Messenger::None)
            return;
        int& count = counts_[{m, pid}];
        if (count < 999)
            ++count;
    }

    bool ClearOnForeground(Messenger m, DWORD pid = 0)
    {
        if (m == Messenger::None)
            return false;
        bool cleared = false;
        for (auto it = counts_.begin(); it != counts_.end();) {
            if (it->first.first == m && (pid == 0 || it->first.second == 0 || it->first.second == pid)) {
                cleared |= it->second > 0;
                it = counts_.erase(it);
            } else {
                ++it;
            }
        }
        return cleared;
    }

    int Count(Messenger m) const
    {
        if (m == Messenger::None)
            return 0;
        int total = 0;
        for (const auto& [key, count] : counts_)
            if (key.first == m && count > 0)
                total += count;
        return total;
    }

    int Count(Messenger m, DWORD pid) const
    {
        if (m == Messenger::None)
            return 0;
        if (pid == 0)
            return Count(m);
        int total = 0;
        for (const auto& [key, count] : counts_)
            if (key.first == m && (key.second == pid || key.second == 0) && count > 0)
                total += count;
        return total;
    }

    int ExactCount(Messenger m, DWORD pid) const
    {
        if (m == Messenger::None)
            return 0;
        const auto it = counts_.find({m, pid});
        return (it != counts_.end() && it->second > 0) ? it->second : 0;
    }

    std::vector<DWORD> Pids(Messenger m) const
    {
        std::vector<DWORD> out;
        if (m == Messenger::None)
            return out;
        for (const auto& [key, count] : counts_)
            if (key.first == m && key.second != 0 && count > 0)
                out.push_back(key.second);
        return out;
    }

    void ClearAll() { counts_.clear(); }

private:
    std::map<std::pair<Messenger, DWORD>, int> counts_;
};

} // namespace atrium
