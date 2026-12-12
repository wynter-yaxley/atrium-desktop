// Quick system switches for the control centre: Energy saver, Dark mode and
// Mobile hotspot (Night light, no longer one of its modules, is kept readable). These can block (registry, powrprof,
// SendMessageTimeout, WinRT async): use a worker thread (MTA) unless noted otherwise.
#pragma once

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace atrium {

// Pure CloudStore bluelightreductionstate record helpers (exposed for tests).
std::optional<bool> IsNightLightOn(const std::vector<uint8_t>& data);
std::vector<uint8_t> ToggleNightLightData(const std::vector<uint8_t>& data, bool on, uint64_t timestampSec);
std::optional<bool> ParseAirplaneRadioState(HRESULT isSupportedHr, uint32_t supported, HRESULT stateHr, int systemRadiosEnabled);
bool IsQuietProfileActive(const std::wstring& profile);

std::optional<bool> ReadNightLight();
bool SetNightLight(bool on);

std::optional<bool> ReadEnergySaver();
bool SetEnergySaver(bool on);

std::optional<bool> ReadDarkMode();
bool SetDarkMode(bool on);

std::optional<bool> ReadMobileHotspot();
bool SetMobileHotspot(bool on);

std::optional<bool> ReadAirplaneMode();
bool SetAirplaneMode(bool on);
bool ReadAirplaneModeFast();

// The desktop's icons hidden (Explorer's View > Show desktop icons off), as Explorer's own menu does it.
// Reading only checks window state and is safe on the UI thread.
std::optional<bool> ReadDesktopIconsHidden();
bool SetDesktopIconsHidden(bool hidden);

class DesktopDoubleClick {
public:
    // Return the first point of a completed pair. A third press starts a new pair.
    std::optional<POINT> Press(POINT at, DWORD time, DWORD interval, SIZE tolerance);
    void Reset() { first_.reset(); }

private:
    std::optional<POINT> first_;
    DWORD time_ = 0;
};

bool IsDesktopIconSurface(HWND window);
void ToggleDesktopIconsOnBackground(POINT first, POINT second);

} // namespace atrium
