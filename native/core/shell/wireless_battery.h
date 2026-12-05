// Extra battery readings from the Wireless-Device-Battery-Monitor companion
// (WirelessBattery.exe --list): the wireless peripherals Windows' own battery
// property does not cover, such as a mouse behind a USB receiver. It is a
// separate process (GPL-3.0); this reads its console output and links nothing.
#pragma once

#include "shell/bluetooth_batteries.h"

#include <string>
#include <string_view>
#include <vector>

namespace atrium {

// Where the monitor is, if found: WIRELESS_BATTERY_EXE, next to Atrium.exe,
// %LOCALAPPDATA%\Atrium, or its own install folders. Empty when absent.
std::wstring WirelessBatteryPath();

// The devices it reports with a level now (empty when it is missing or slow).
std::vector<BluetoothBattery> ReadWirelessBatteries();

// The `--list` text turned into devices: a line per device, `name  [transport]
// {brand}  78%  (key)`. Exposed for the parser tests.
std::vector<BluetoothBattery> ParseWirelessBatteryList(std::string_view text);

} // namespace atrium
