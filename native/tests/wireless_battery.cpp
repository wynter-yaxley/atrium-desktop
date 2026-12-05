// The Wireless-Device-Battery-Monitor `--list` parser: its output is a line per
// device, `name  [transport]  {brand}  78%  (key)`; only lines with a level count.
#include "shell/wireless_battery.h"

#include <gtest/gtest.h>

#include <string>

using namespace atrium;

namespace {

TEST(WirelessBatteryTest, ReadsLevelNameAndKind)
{
    const auto devices = ParseWirelessBatteryList(
        "MX Master 3S  [Logitech HID++ · receiver]  {Logitech}  78%   (logitech:0xc548:1)\n"
        "G304  [Logitech HID++ · Lightspeed]  {Logitech}  55%, charging   (logitech:0xc547:2)\n"
        "HyperX Cloud III Wireless  [HID]  {HyperX}  90%   (hyperx:03f0:0b53)\n");
    ASSERT_EQ(devices.size(), 3u);
    EXPECT_EQ(devices[0].name, L"G304") << "sorted by name";
    EXPECT_EQ(devices[0].percent, 55) << "', charging' does not hide the level";
    EXPECT_EQ(devices[0].kind, BluetoothKind::Other) << "a product code alone names no kind";
    EXPECT_EQ(devices[1].name, L"HyperX Cloud III Wireless");
    EXPECT_EQ(devices[1].kind, BluetoothKind::Other) << "only names with a kind word give one";
    EXPECT_EQ(devices[1].percent, 90);
    EXPECT_EQ(devices[2].name, L"MX Master 3S") << "the transport and brand stay out of the name";
    EXPECT_EQ(devices[2].percent, 78);
}

TEST(WirelessBatteryTest, SkipsLinesWithoutALevel)
{
    const auto devices = ParseWirelessBatteryList(
        "No devices with battery info found.\n"
        "Keyboard  [HID]  {Generic}  off / not connected   (kbd:1)\n"
        "Mouse  [HID]  {Generic}  asleep   (mouse:2)\n"
        "Controller  [Bluetooth]  {Sony}  unknown   (dualsense:3)\n");
    EXPECT_TRUE(devices.empty()) << "no percentage, nothing to show";
}

TEST(WirelessBatteryTest, ReadsTheDeviceLevelNotANumberInTheName)
{
    // The monitor prints the parts' levels inside the transport bracket (a headset's
    // left, right and case); the device's own level is the field after the brand.
    const auto devices = ParseWirelessBatteryList("Earbuds  [Bluetooth · L 95%  R 80%  case 100%]  {Apple}  70%   (airpods:1)\n");
    ASSERT_EQ(devices.size(), 1u);
    EXPECT_EQ(devices[0].percent, 70) << "the last percentage before the key is the device's";
    EXPECT_EQ(devices[0].kind, BluetoothKind::Headset);
}

TEST(WirelessBatteryTest, KeepsSpacesInNames)
{
    const auto devices = ParseWirelessBatteryList("神奇的海螺 - Find My  [Bluetooth]  {Apple}  100%   (airpods:2027:神奇的海螺 - Find My)\n");
    ASSERT_EQ(devices.size(), 1u);
    EXPECT_EQ(devices[0].name, L"神奇的海螺 - Find My");
    EXPECT_EQ(devices[0].percent, 100);
}

TEST(WirelessBatteryTest, EmptyOutputIsEmptyList) { EXPECT_TRUE(ParseWirelessBatteryList("").empty()); }

} // namespace
