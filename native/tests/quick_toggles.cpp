// Only the record's encoding and energy-saver planning: what this PC's switches are set to is not the tests' business.
#include "shell/quick_toggles.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace atrium {

TEST(DesktopDoubleClickTest, UsesWindowsTimeAndDistanceAndConsumesPairs)
{
    DesktopDoubleClick clicks;
    const SIZE tolerance{2, 3};
    EXPECT_FALSE(clicks.Press({-10, 50}, 100, 500, tolerance));
    EXPECT_FALSE(clicks.Press({-10, 50}, 601, 500, tolerance));
    EXPECT_FALSE(clicks.Press({-7, 50}, 620, 500, tolerance));
    EXPECT_FALSE(clicks.Press({-7, 54}, 640, 500, tolerance));
    const auto first = clicks.Press({-9, 51}, 1140, 500, tolerance);
    EXPECT_EQ(first.value_or(POINT{}).x, -7);
    EXPECT_EQ(first.value_or(POINT{}).y, 54);
    EXPECT_FALSE(clicks.Press({-9, 51}, 1160, 500, tolerance));
    clicks.Reset();
    EXPECT_FALSE(clicks.Press({-9, 51}, 1180, 500, tolerance));
}

TEST(DesktopDoubleClickTest, MessageTimeMayWrap)
{
    DesktopDoubleClick clicks;
    EXPECT_FALSE(clicks.Press({0, 0}, 0xfffffff0u, 500, {2, 2}));
    EXPECT_TRUE(clicks.Press({0, 0}, 20, 500, {2, 2}));
}

struct EnergySaverInput {
    bool on = false;
    bool onAc = false;
    uint32_t curAc = 0;
    uint32_t curDc = 0;
    uint32_t defaultAc = 0;
    uint32_t defaultDc = 20;
    std::optional<uint32_t> savedAc;
    std::optional<uint32_t> savedDc;
};

struct EnergySaverPlan {
    std::optional<uint32_t> writeAc;
    std::optional<uint32_t> writeDc;
    std::optional<uint32_t> saveAc;
    std::optional<uint32_t> saveDc;
    bool clearAc = false;
    bool clearDc = false;
    bool NeedsApply() const { return writeAc.has_value() || writeDc.has_value(); }
};

EnergySaverPlan PlanEnergySaver(const EnergySaverInput& in);

} // namespace atrium

using namespace atrium;

namespace {

TEST(QuickTogglesTest, NightLightEncoding)
{
    // Captured from this PC (Windows 11 build 26300) in OFF and ON states.
    const std::vector<uint8_t> capturedOff = {
        0x43, 0x42, 0x01, 0x00, 0x0A, 0x02, 0x01, 0x00, 0x2A, 0x06, 0x9E, 0xD3, 0xE3, 0xD4,
        0x06, 0x2A, 0x2B, 0x0E, 0x05, 0x43, 0x42, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    const std::vector<uint8_t> capturedOn = {
        0x43, 0x42, 0x01, 0x00, 0x0A, 0x02, 0x01, 0x00, 0x2A, 0x06, 0xC3, 0xFE, 0x8E, 0xD8, 0x06,
        0x2A, 0x2B, 0x0E, 0x07, 0x43, 0x42, 0x01, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
    };

    EXPECT_EQ(IsNightLightOn(capturedOff), std::optional<bool>{false}) << "captured OFF record parses as off";
    EXPECT_EQ(IsNightLightOn(capturedOn), std::optional<bool>{true}) << "captured ON record parses as on";
    EXPECT_FALSE(IsNightLightOn({}).has_value()) << "empty record returns nullopt";

    const auto toOn = ToggleNightLightData(capturedOff, true, 1795407683ULL);
    EXPECT_EQ(toOn, capturedOn) << "OFF -> ON produces exact captured ON record";

    const auto toOff = ToggleNightLightData(capturedOn, false, 1795407685ULL);
    EXPECT_EQ(IsNightLightOn(toOff), std::optional<bool>{false}) << "ON -> OFF parses as off";
    ASSERT_EQ(toOff.size(), capturedOff.size()) << "ON -> OFF restores 27-byte length";
    EXPECT_EQ(toOff[18], 0x05u) << "ON -> OFF decrements length byte back to 0x05";

    const auto bumped = ToggleNightLightData(capturedOff, true, 1);
    EXPECT_EQ(IsNightLightOn(bumped), std::optional<bool>{true}) << "stale timestamp toggle still turns on";
    ASSERT_GT(bumped.size(), 10u) << "stale timestamp is bumped";
    EXPECT_NE(bumped[10], capturedOff[10]) << "stale timestamp is bumped";
}

TEST(QuickTogglesTest, EnergySaverPlanning)
{
    // Plugged in (AC): toggles AC threshold only, leaving custom DC threshold untouched.
    const auto acOn = PlanEnergySaver({.on = true, .onAc = true, .curAc = 0, .curDc = 30});
    EXPECT_EQ(acOn.writeAc, std::optional<uint32_t>{100u}) << "AC enable writes AC=100 without touching DC";
    EXPECT_FALSE(acOn.writeDc.has_value()) << "AC enable writes AC=100 without touching DC";
    EXPECT_EQ(acOn.saveAc, std::optional<uint32_t>{0u}) << "AC enable records prior AC=0";
    EXPECT_FALSE(acOn.saveDc.has_value()) << "AC enable records prior AC=0";
    EXPECT_TRUE(acOn.NeedsApply()) << "AC enable records prior AC=0";

    // Restoring after restart when saved AC threshold is reloaded.
    const auto acOff = PlanEnergySaver({.on = false, .onAc = true, .curAc = 100, .curDc = 30, .savedAc = 0u});
    EXPECT_EQ(acOff.writeAc, std::optional<uint32_t>{0u}) << "AC disable restores saved AC=0 and leaves DC=30";
    EXPECT_FALSE(acOff.writeDc.has_value()) << "AC disable restores saved AC=0 and leaves DC=30";
    EXPECT_TRUE(acOff.clearAc) << "AC disable clears saved AC entry";
    EXPECT_FALSE(acOff.clearDc) << "AC disable clears saved AC entry";
    EXPECT_TRUE(acOff.NeedsApply()) << "AC disable clears saved AC entry";

    // On battery (DC): preserves custom threshold 30 across toggle/restart.
    const auto dcOn = PlanEnergySaver({.on = true, .onAc = false, .curAc = 0, .curDc = 30});
    EXPECT_EQ(dcOn.writeDc, std::optional<uint32_t>{100u}) << "DC enable writes DC=100 without touching AC";
    EXPECT_FALSE(dcOn.writeAc.has_value()) << "DC enable writes DC=100 without touching AC";
    EXPECT_EQ(dcOn.saveDc, std::optional<uint32_t>{30u}) << "DC enable saves custom DC=30";
    EXPECT_FALSE(dcOn.saveAc.has_value()) << "DC enable saves custom DC=30";

    // Turned on while on DC, then plugged into AC before turning off: restores DC=30 cleanly.
    const auto dcToAcOff = PlanEnergySaver({.on = false, .onAc = true, .curAc = 0, .curDc = 100, .savedDc = 30u});
    EXPECT_EQ(dcToAcOff.writeDc, std::optional<uint32_t>{30u}) << "disable after DC->AC switch restores DC=30";
    EXPECT_FALSE(dcToAcOff.writeAc.has_value()) << "disable after DC->AC switch restores DC=30";
    EXPECT_TRUE(dcToAcOff.clearDc) << "disable after DC->AC switch clears saved DC entry";
    EXPECT_FALSE(dcToAcOff.clearAc) << "disable after DC->AC switch clears saved DC entry";

    // Already off with custom DC threshold and no saved state: no-op (does not clobber 30 with 20).
    const auto noopOff = PlanEnergySaver({.on = false, .onAc = false, .curAc = 0, .curDc = 30});
    EXPECT_FALSE(noopOff.NeedsApply()) << "disable when already off does not mutate custom threshold";
    EXPECT_FALSE(noopOff.writeDc.has_value()) << "disable when already off does not mutate custom threshold";
    EXPECT_FALSE(noopOff.writeAc.has_value()) << "disable when already off does not mutate custom threshold";

    // Externally enabled on AC without saved entry: falls back to scheme AC default (0), not DC default (20).
    const auto fallbackAcOff = PlanEnergySaver({.on = false, .onAc = true, .curAc = 100, .curDc = 30, .defaultAc = 0, .defaultDc = 30});
    EXPECT_EQ(fallbackAcOff.writeAc, std::optional<uint32_t>{0u}) << "AC disable without saved entry restores AC default 0";
    EXPECT_FALSE(fallbackAcOff.writeDc.has_value()) << "AC disable without saved entry restores AC default 0";

    // Repeated enable while already at 100 with saved state: preserves original saved threshold and avoids redundant apply.
    const auto repeatOn = PlanEnergySaver({.on = true, .onAc = false, .curAc = 0, .curDc = 100, .savedDc = 30u});
    EXPECT_FALSE(repeatOn.saveDc.has_value()) << "repeated DC enable does not overwrite saved=30";
    EXPECT_FALSE(repeatOn.NeedsApply()) << "repeated DC enable does not overwrite saved=30";
}

TEST(QuickTogglesTest, StatusToggles)
{
    EXPECT_EQ(ParseAirplaneRadioState(S_OK, 1, S_OK, 0), std::optional<bool>{true}) << "systemRadiosEnabled=0 parses as airplane mode ON";
    EXPECT_EQ(ParseAirplaneRadioState(S_OK, 1, S_OK, 1), std::optional<bool>{false}) << "systemRadiosEnabled=1 parses as airplane mode OFF";
    EXPECT_FALSE(ParseAirplaneRadioState(S_OK, 0, S_OK, 0).has_value()) << "unsupported radio manager returns nullopt";
    EXPECT_FALSE(ParseAirplaneRadioState(E_FAIL, 1, S_OK, 0).has_value()) << "failed IsRMSupported returns nullopt";
    EXPECT_FALSE(ParseAirplaneRadioState(S_OK, 1, E_FAIL, 0).has_value()) << "failed GetSystemRadioState returns nullopt";

    EXPECT_FALSE(IsQuietProfileActive(L"")) << "empty quiet profile is not active";
    EXPECT_FALSE(IsQuietProfileActive(L"Microsoft.QuietHoursProfile.Unrestricted")) << "Unrestricted profile is not active";
    EXPECT_TRUE(IsQuietProfileActive(L"Microsoft.QuietHoursProfile.AlarmsOnly")) << "AlarmsOnly profile is active";
    EXPECT_TRUE(IsQuietProfileActive(L"Microsoft.QuietHoursProfile.PriorityOnly")) << "PriorityOnly profile is active";
}

} // namespace
