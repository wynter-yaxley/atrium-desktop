// The Bluetooth devices connected now, for the Bluetooth widget: the level Windows keeps for a
// device (what Settings > Bluetooth & devices shows), or -1 where Windows has none. Read with
// SetupAPI on a worker thread every 30 seconds while such a widget is on the desktop.
#pragma once

#include <windows.h>

#include <condition_variable>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace atrium {

enum class BluetoothKind { Other, Headset, Gamepad, Keyboard, Mouse, Pen, Phone };

struct BluetoothBattery {
    std::wstring name;
    BluetoothKind kind = BluetoothKind::Other;
    int percent = -1; // 0..100, or -1 when Windows reports no battery level
};

class BluetoothBatteries {
public:
    // `message` is posted to `notify` when Latest() changes.
    BluetoothBatteries(HWND notify, UINT message);
    ~BluetoothBatteries();
    BluetoothBatteries(const BluetoothBatteries&) = delete;
    BluetoothBatteries& operator=(const BluetoothBatteries&) = delete;

    void SetActive(bool on);
    std::vector<BluetoothBattery> Latest();
    bool Read(); // false until the first reading

private:
    void Run();

    HWND notify_;
    UINT message_;
    std::mutex lock_;
    std::condition_variable wake_;
    bool active_ = false, quit_ = false, read_ = false;
    std::vector<BluetoothBattery> latest_;
    std::thread thread_;
};

// Device instance IDs compare without regard to case on Windows. These helpers recognise the
// Bluetooth device node (which carries the name and connection state) and its service/HID parts.
bool IsBluetoothInstance(std::wstring_view instance);
bool IsBluetoothDeviceInstance(std::wstring_view instance);

// The kind of a Bluetooth container. Windows' container category is authoritative: a mouse may
// expose a keyboard collection, and a keyboard may expose a mouse collection. The HID flags are
// only a fallback for devices without a category; an ambiguous composite is treated as a mouse.
BluetoothKind ClassifyBluetoothContainer(std::wstring_view category, bool hasKeyboardHid, bool hasMouseHid);

// Connected Bluetooth devices, by name, including input and audio devices whose battery Windows
// does not report (percent -1).
std::vector<BluetoothBattery> ReadBluetoothBatteries();

} // namespace atrium
