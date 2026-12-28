#include "shell/bluetooth_batteries.h"

#include <gtest/gtest.h>

using atrium::BluetoothBattery;
using atrium::BluetoothKind;
using atrium::ClassifyBluetoothContainer;
using atrium::IsBluetoothDeviceInstance;
using atrium::IsBluetoothInstance;

namespace {

TEST(BluetoothWidgetTest, ContainerCategoryOutranksCompositeHidChildren)
{
    // A BLE mouse can expose a keyboard collection for extra keys. The container is still a mouse.
    EXPECT_EQ(ClassifyBluetoothContainer(L"Input.Mouse", true, true), BluetoothKind::Mouse);
    // A keyboard or shared receiver can expose both collections. The container is still a keyboard.
    EXPECT_EQ(ClassifyBluetoothContainer(L"Input.Keyboard", true, true), BluetoothKind::Keyboard);
    EXPECT_EQ(ClassifyBluetoothContainer(L"Input.Keyboard", false, true), BluetoothKind::Keyboard);
    EXPECT_EQ(ClassifyBluetoothContainer(L"Input.Mouse", false, true), BluetoothKind::Mouse);
    EXPECT_EQ(ClassifyBluetoothContainer(L"Input.Touchpad", true, true), BluetoothKind::Mouse);
    EXPECT_EQ(ClassifyBluetoothContainer(L"input.mouse", true, true), BluetoothKind::Mouse);
    EXPECT_EQ(ClassifyBluetoothContainer(L"INPUT.KEYBOARD", false, true), BluetoothKind::Keyboard);
    EXPECT_EQ(ClassifyBluetoothContainer(L"multimedia.headphone", false, false), BluetoothKind::Headset);
}

TEST(BluetoothWidgetTest, ContainerCategoriesCoverEveryKind)
{
    EXPECT_EQ(ClassifyBluetoothContainer(L"Communication.Headset.Bluetooth", true, true), BluetoothKind::Headset);
    EXPECT_EQ(ClassifyBluetoothContainer(L"Multimedia.Headphone", false, false), BluetoothKind::Headset);
    EXPECT_EQ(ClassifyBluetoothContainer(L"Multimedia.Speaker", false, false), BluetoothKind::Headset);
    EXPECT_EQ(ClassifyBluetoothContainer(L"Audio", false, false), BluetoothKind::Headset);
    EXPECT_EQ(ClassifyBluetoothContainer(L"Input.Gaming", true, true), BluetoothKind::Gamepad);
    EXPECT_EQ(ClassifyBluetoothContainer(L"Input.Pen", false, false), BluetoothKind::Pen);
    EXPECT_EQ(ClassifyBluetoothContainer(L"Communication.Phone", false, false), BluetoothKind::Phone);
}

TEST(BluetoothWidgetTest, HidPartsAreOnlyTheFallbackWithoutACategory)
{
    EXPECT_EQ(ClassifyBluetoothContainer(L"", false, false), BluetoothKind::Other);
    EXPECT_EQ(ClassifyBluetoothContainer(L"", true, false), BluetoothKind::Keyboard);
    EXPECT_EQ(ClassifyBluetoothContainer(L"", false, true), BluetoothKind::Mouse);
    // A mouse with extra keys exposes both collections; without a category it is still a mouse.
    EXPECT_EQ(ClassifyBluetoothContainer(L"", true, true), BluetoothKind::Mouse);
    EXPECT_EQ(ClassifyBluetoothContainer(L"Vendor.Custom", false, true), BluetoothKind::Mouse);
    EXPECT_EQ(ClassifyBluetoothContainer(L"Vendor.Custom", true, false), BluetoothKind::Keyboard);
}

TEST(BluetoothWidgetTest, InstancePrefixesIgnoreCase)
{
    EXPECT_TRUE(IsBluetoothDeviceInstance(L"BTHENUM\\DEV_001122334455"));
    EXPECT_FALSE(IsBluetoothDeviceInstance(L"BTHNUM\\Dev_001122334455"));
    EXPECT_TRUE(IsBluetoothDeviceInstance(L"BTHENUM\\Dev_001122334455"));
    EXPECT_TRUE(IsBluetoothDeviceInstance(L"bthle\\dev_001122334455"));
    EXPECT_TRUE(IsBluetoothDeviceInstance(L"BTHLE\\Dev_001122334455"));
    EXPECT_FALSE(IsBluetoothDeviceInstance(L"BTHENUM\\{00001124-0000-1000-8000-00805f9b34fb}_LOCALMFG&0000"));
    EXPECT_FALSE(IsBluetoothDeviceInstance(L"HID\\VID_0000&PID_0000"));

    EXPECT_TRUE(IsBluetoothInstance(L"BTHENUM\\Dev_001122334455"));
    EXPECT_TRUE(IsBluetoothInstance(L"bthle\\dev_001122334455"));
    EXPECT_TRUE(IsBluetoothInstance(L"bthledevice\\{00001812-0000-1000-8000-00805f9b34fb}_LOCALMFG&0000"));
    EXPECT_TRUE(IsBluetoothInstance(L"BTHLEDevice\\{00001812-0000-1000-8000-00805f9b34fb}_LOCALMFG&0000"));
    EXPECT_FALSE(IsBluetoothInstance(L"HID\\VID_0000&PID_0000"));
}

TEST(BluetoothWidgetTest, MissingBatteryLevelIsUnknownNotEmpty)
{
    BluetoothBattery device;
    EXPECT_EQ(device.percent, -1);
}

} // namespace
