// Per-display GPU utilization and short adapter name sampler for the System monitor widget.
#pragma once

#include <windows.h>

#include <span>
#include <string>

namespace atrium {

struct GpuCounterSample {
    const wchar_t* instanceName = nullptr;
    unsigned long status = 0;
    double value = 0.0;
};

struct GpuReading {
    float utilization = 0.f;
    std::wstring shortName;
};

// Strips trademark suffixes, vendor prefixes, and memory tags into a compact card badge (e.g. "RTX 3060", "Arc 140T").
std::wstring ShortenGpuDescription(std::wstring description);

// Sums PDH "\GPU Engine(*)\Utilization Percentage" samples per physical engine on the given adapter LUID and returns the busiest engine in [0, 1].
float AggregateGpuEngineUtilization(std::span<const GpuCounterSample> samples, long luidHigh, unsigned long luidLow);

// Tracks the physical scanout adapter driving `monitor` so hybrid/eGPU setups follow the active screen automatically.
class GpuMonitor {
public:
    GpuMonitor() = default;
    ~GpuMonitor();
    GpuMonitor(const GpuMonitor&) = delete;
    GpuMonitor& operator=(const GpuMonitor&) = delete;

    GpuReading Sample(HMONITOR monitor);
    void Reset();

private:
    bool EnsureAdapter(HMONITOR monitor);
    void CloseQuery();

    void* query_ = nullptr;
    void* counter_ = nullptr;
    long luidHigh_ = 0;
    unsigned long luidLow_ = 0;
    bool luidValid_ = false;
    bool collected_ = false;
    GpuReading current_{};
};

} // namespace atrium
