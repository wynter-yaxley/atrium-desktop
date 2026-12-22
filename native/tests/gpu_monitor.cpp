#include "shell/gpu_monitor.h"

#include <gtest/gtest.h>

#include <array>

using namespace atrium;

namespace {

TEST(GpuMonitorTest, ShortensVendorAndMemorySuffixes)
{
    EXPECT_EQ(ShortenGpuDescription(L"NVIDIA GeForce RTX 3060"), L"RTX 3060");
    EXPECT_EQ(ShortenGpuDescription(L"NVIDIA GeForce RTX 4070 Laptop GPU"), L"RTX 4070");
    EXPECT_EQ(ShortenGpuDescription(L"Intel(R) Arc(TM) 140T GPU (15GB)"), L"Arc 140T");
    EXPECT_EQ(ShortenGpuDescription(L"Intel(R) Iris(R) Xe Graphics"), L"Iris Xe");
    EXPECT_EQ(ShortenGpuDescription(L"AMD Radeon(TM) 780M Graphics"), L"780M");
    EXPECT_EQ(ShortenGpuDescription(L""), L"GPU");
}

TEST(GpuMonitorTest, AggregatesMatchingLuidPerPhysicalEngine)
{
    constexpr long kHigh = 0;
    constexpr unsigned long kEgpu = 0x00128CCB;
    const std::array<GpuCounterSample, 6> samples = {{
        {L"pid_100_luid_0x00000000_0x00128ccb_phys_0_eng_0_engtype_3D", 0, 42.0},
        {L"pid_200_luid_0x00000000_0x00128CCB_phys_0_eng_0_engtype_3D", 1, 31.0},
        {L"pid_300_luid_0x00000000_0x00128ccb_phys_0_eng_4_engtype_Copy", 0, 15.0},
        {L"pid_400_luid_0x00000000_0x00010a99_phys_0_eng_0_engtype_3D", 0, 95.0},
        {L"pid_500_luid_0x00000000_0x00128ccb_phys_0_eng_0_engtype_3D", 0x800007D6, 20.0},
        {nullptr, 0, 50.0},
    }};
    EXPECT_NEAR(AggregateGpuEngineUtilization(samples, kHigh, kEgpu), 0.73f, 0.001f);
}

TEST(GpuMonitorTest, ClampsEngineSumAboveOneHundredPercent)
{
    constexpr long kHigh = 0;
    constexpr unsigned long kIgpu = 0x00010A99;
    const std::array<GpuCounterSample, 2> samples = {{
        {L"pid_10_luid_0x00000000_0x00010a99_phys_0_eng_0_engtype_3D", 0, 70.0},
        {L"pid_20_luid_0x00000000_0x00010a99_phys_0_eng_0_engtype_3D", 0, 55.0},
    }};
    EXPECT_FLOAT_EQ(AggregateGpuEngineUtilization(samples, kHigh, kIgpu), 1.f);
}

} // namespace
