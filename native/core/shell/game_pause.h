// Pure state machine and runtime settings overrides for suspending Atrium while a game runs.
#pragma once

#include "settings.h"

#include <cstdint>

namespace atrium {

struct GamePauseState {
    bool enabled = false;
    bool paused = false;
    bool manualResumePending = false;
    std::uint32_t gamePid = 0;
};

enum class GamePauseAction {
    None,
    EnterPause,
    ExitPause,
};

struct GamePauseStep {
    GamePauseAction action = GamePauseAction::None;
    bool watchProcess = false;
    std::uint32_t watchPid = 0;
};

// Pure transition function for suspending Atrium while a recognized game runs.
// Once paused for `gamePid`, switching away (Win / Alt+Tab) keeps Atrium paused until that
// process closes (`watchedPidAlive == false`) or the user triggers manual resume.
inline GamePauseStep StepGamePause(GamePauseState& state, bool enabled, std::uint32_t detectedGamePid, bool watchedPidAlive, bool manualResumeRequested = false)
{
    state.enabled = enabled;
    GamePauseStep step;

    if (!enabled) {
        state.manualResumePending = false;
        state.gamePid = 0;
        if (state.paused) {
            state.paused = false;
            step.action = GamePauseAction::ExitPause;
        }
        return step;
    }

    if (manualResumeRequested) {
        if (state.paused) {
            state.paused = false;
            state.manualResumePending = true;
            step.action = GamePauseAction::ExitPause;
        }
        if (state.gamePid != 0 && watchedPidAlive) {
            step.watchProcess = true;
            step.watchPid = state.gamePid;
        } else {
            state.gamePid = 0;
            state.manualResumePending = false;
        }
        return step;
    }

    if (state.manualResumePending) {
        if (state.gamePid != 0 && watchedPidAlive) {
            if (detectedGamePid == 0 || detectedGamePid == state.gamePid) {
                step.watchProcess = true;
                step.watchPid = state.gamePid;
                return step;
            }
            // A different game started while the previous game remained open.
            state.manualResumePending = false;
            state.paused = true;
            state.gamePid = detectedGamePid;
            step.action = GamePauseAction::EnterPause;
            step.watchProcess = true;
            step.watchPid = detectedGamePid;
            return step;
        }
        state.manualResumePending = false;
        state.gamePid = 0;
        if (detectedGamePid != 0) {
            state.paused = true;
            state.gamePid = detectedGamePid;
            step.action = GamePauseAction::EnterPause;
            step.watchProcess = true;
            step.watchPid = detectedGamePid;
        }
        return step;
    }

    if (state.paused) {
        if (state.gamePid != 0 && watchedPidAlive) {
            step.watchProcess = true;
            step.watchPid = state.gamePid;
            return step;
        }
        if (detectedGamePid != 0 && detectedGamePid != state.gamePid) {
            state.gamePid = detectedGamePid;
            step.watchProcess = true;
            step.watchPid = detectedGamePid;
            return step;
        }
        state.paused = false;
        state.gamePid = 0;
        step.action = GamePauseAction::ExitPause;
        return step;
    }

    if (detectedGamePid != 0) {
        state.paused = true;
        state.gamePid = detectedGamePid;
        step.action = GamePauseAction::EnterPause;
        step.watchProcess = true;
        step.watchPid = detectedGamePid;
    }
    return step;
}

// Runtime settings applied while paused: suspend overlays, Stage Manager, hooks, and taskbar/banner overrides
// without altering the persisted `user` settings.
inline Settings EffectiveSettingsForRuntime(const Settings& user, const GamePauseState& pause)
{
    if (!pause.paused)
        return user;
    Settings s = user;
    s.bar = false;
    s.menuBar = false;
    s.widgets = false;
    s.stageManager = false;
    s.hideTaskbar = false;
    s.hideBanners = false;
    s.winKeyStart = false;
    s.winNumbers = false;
    s.windowPeek = false;
    s.genieMinimize = false;
    s.imeStatus = false;
    s.imeBubble = false;
    s.imeBubbleWithBar = false;
    s.trayHost = false;
    s.showNowPlaying = false;
    s.desktopLyrics = false;
    return s;
}

struct ShellTrayHostOrder {
    bool stopBeforeChrome = false;
    bool startAfterChrome = false;
};

inline ShellTrayHostOrder PlanShellTrayHostOrder(bool wantTrayHost) { return {!wantTrayHost, wantTrayHost}; }

inline constexpr ULONGLONG kGameWatchDeniedPollMs = 2500;

struct GameWatchPollState {
    std::uint32_t deniedPid = 0;
    ULONGLONG lastPollAt = 0;
};

// When OpenProcess(SYNCHRONIZE) fails on elevated/protected games, restrict Toolhelp snapshot polling to timer ticks.
inline bool ShouldPollGamePidLiveness(const GameWatchPollState& poll, std::uint32_t pid, bool hasProcessHandle, bool fromTimer, bool forcePoll, ULONGLONG nowMs,
                                      ULONGLONG pollIntervalMs = kGameWatchDeniedPollMs)
{
    if (pid == 0)
        return false;
    if (hasProcessHandle || forcePoll || poll.deniedPid != pid || fromTimer)
        return true;
    return poll.lastPollAt == 0 || (nowMs >= poll.lastPollAt && nowMs - poll.lastPollAt >= pollIntervalMs);
}

inline bool ShouldAttemptGameProcessOpen(const GameWatchPollState& poll, std::uint32_t watchedPid, bool hasProcessHandle, std::uint32_t targetPid)
{
    if (targetPid == 0)
        return false;
    if (watchedPid == targetPid && hasProcessHandle)
        return false;
    return poll.deniedPid != targetPid;
}

template<class AddFn, class ModifyFn> inline bool TryRegisterTrayIcon(AddFn&& tryAdd, ModifyFn&& tryModify, bool* modifiedExisting = nullptr)
{
    if (modifiedExisting)
        *modifiedExisting = false;
    if (tryAdd())
        return true;
    if (tryModify()) {
        if (modifiedExisting)
            *modifiedExisting = true;
        return true;
    }
    return false;
}

} // namespace atrium
