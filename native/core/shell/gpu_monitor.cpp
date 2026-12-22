#include "shell/gpu_monitor.h"

#include "log.h"

#include <dxgi1_4.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <winrt/base.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cwchar>
#include <cwctype>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace atrium {

namespace {

void EraseAllInsensitive(std::wstring& s, std::wstring_view needle)
{
    if (needle.empty())
        return;
    for (;;) {
        const auto match = std::ranges::search(s, needle, [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); });
        if (match.empty())
            break;
        s.erase(match.begin(), match.end());
    }
}

bool QueryMonitorScanoutLuid(HMONITOR monitor, LUID& outLuid)
{
    if (!monitor)
        return false;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi))
        return false;
    UINT32 pathCount = 0;
    UINT32 modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS || pathCount == 0)
        return false;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS)
        return false;
    for (UINT32 i = 0; i < pathCount; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = paths[i].sourceInfo.adapterId;
        source.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS && std::wcscmp(source.viewGdiDeviceName, mi.szDevice) == 0) {
            outLuid = paths[i].sourceInfo.adapterId;
            return true;
        }
    }
    return false;
}

bool ResolveByLuid(IDXGIFactory1& factory1, const LUID& luid, std::wstring& outShortName)
{
    winrt::com_ptr<IDXGIFactory4> factory4;
    if (FAILED(factory1.QueryInterface(IID_PPV_ARGS(factory4.put()))))
        return false;
    winrt::com_ptr<IDXGIAdapter1> adapter;
    if (FAILED(factory4->EnumAdapterByLuid(luid, IID_PPV_ARGS(adapter.put()))))
        return false;
    DXGI_ADAPTER_DESC1 desc{};
    if (FAILED(adapter->GetDesc1(&desc)))
        return false;
    outShortName = ShortenGpuDescription(desc.Description);
    return true;
}

bool ResolveTargetGpuAdapter(HMONITOR monitor, LUID& ioLuid, bool hasScanoutLuid, std::wstring& outShortName)
{
    winrt::com_ptr<IDXGIFactory1> factory1;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory1.put()))))
        return false;
    if (hasScanoutLuid && ResolveByLuid(*factory1, ioLuid, outShortName))
        return true;

    bool haveHw = false;
    LUID hwLuid{};
    std::wstring hwName;
    winrt::com_ptr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory1->EnumAdapters1(a, adapter.put()) == S_OK; ++a, adapter = nullptr) {
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)))
            continue;
        if (!haveHw && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
            haveHw = true;
            hwLuid = desc.AdapterLuid;
            hwName = ShortenGpuDescription(desc.Description);
        }
        if (!monitor)
            continue;
        winrt::com_ptr<IDXGIOutput> output;
        for (UINT o = 0; adapter->EnumOutputs(o, output.put()) == S_OK; ++o, output = nullptr) {
            DXGI_OUTPUT_DESC od{};
            if (SUCCEEDED(output->GetDesc(&od)) && od.Monitor == monitor) {
                ioLuid = desc.AdapterLuid;
                outShortName = ShortenGpuDescription(desc.Description);
                return true;
            }
        }
    }
    if (!haveHw)
        return false;
    ioLuid = hwLuid;
    outShortName = std::move(hwName);
    return true;
}

} // namespace

std::wstring ShortenGpuDescription(std::wstring description)
{
    EraseAllInsensitive(description, L"(R)");
    EraseAllInsensitive(description, L"(TM)");
    EraseAllInsensitive(description, L"(C)");
    if (const size_t paren = description.find(L" ("); paren != std::wstring::npos && !description.empty() && description.back() == L')')
        description.erase(paren);
    constexpr std::array<std::wstring_view, 8> kTokens = {
        L"NVIDIA GeForce ", L"NVIDIA ", L"AMD Radeon ", L"AMD ", L"Intel ", L"Laptop GPU", L"Graphics", L"GPU",
    };
    for (std::wstring_view token : kTokens)
        EraseAllInsensitive(description, token);

    std::wstring compact;
    compact.reserve(description.size());
    bool prevSpace = true;
    for (wchar_t ch : description) {
        if (std::iswspace(ch)) {
            if (!prevSpace) {
                compact.push_back(L' ');
                prevSpace = true;
            }
        } else {
            compact.push_back(ch);
            prevSpace = false;
        }
    }
    while (!compact.empty() && compact.back() == L' ')
        compact.pop_back();
    return compact.empty() ? std::wstring(L"GPU") : compact;
}

float AggregateGpuEngineUtilization(std::span<const GpuCounterSample> samples, long luidHigh, unsigned long luidLow)
{
    wchar_t luidTag[48]{};
    swprintf_s(luidTag, L"luid_0x%08lx_0x%08lx_", static_cast<unsigned long>(luidHigh), luidLow);
    const std::wstring_view tagView(luidTag);
    std::unordered_map<std::wstring_view, double> engineSums;
    for (const GpuCounterSample& sample : samples) {
        if ((sample.status != PDH_CSTATUS_VALID_DATA && sample.status != PDH_CSTATUS_NEW_DATA) || !(sample.value > 0.0) || !sample.instanceName)
            continue;
        const std::wstring_view inst(sample.instanceName);
        const auto match = std::ranges::search(inst, tagView, [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); });
        if (match.empty())
            continue;
        const size_t engOffset = static_cast<size_t>(match.end() - inst.begin());
        engineSums[inst.substr(engOffset)] += sample.value;
    }
    double maxUtil = 0.0;
    for (const auto& [engine, util] : engineSums) {
        (void)engine;
        maxUtil = std::max(maxUtil, util);
    }
    return std::clamp(static_cast<float>(maxUtil / 100.0), 0.f, 1.f);
}

GpuMonitor::~GpuMonitor() { CloseQuery(); }

void GpuMonitor::CloseQuery()
{
    if (query_) {
        PdhCloseQuery(static_cast<PDH_HQUERY>(query_));
        query_ = nullptr;
        counter_ = nullptr;
    }
    collected_ = false;
}

void GpuMonitor::Reset()
{
    CloseQuery();
    luidHigh_ = 0;
    luidLow_ = 0;
    luidValid_ = false;
    current_ = {};
}

bool GpuMonitor::EnsureAdapter(HMONITOR monitor)
{
    LUID targetLuid{};
    const bool hasScanout = QueryMonitorScanoutLuid(monitor, targetLuid);
    if (luidValid_ && (!hasScanout || (targetLuid.HighPart == luidHigh_ && targetLuid.LowPart == luidLow_)))
        return true;

    std::wstring shortName;
    if (!ResolveTargetGpuAdapter(monitor, targetLuid, hasScanout, shortName))
        return luidValid_;

    const bool changed = !luidValid_ || targetLuid.HighPart != luidHigh_ || targetLuid.LowPart != luidLow_;
    luidHigh_ = targetLuid.HighPart;
    luidLow_ = targetLuid.LowPart;
    luidValid_ = true;
    current_.shortName = std::move(shortName);
    if (changed) {
        current_.utilization = 0.f;
        CloseQuery();
        Log(L"widgets: system GPU bound to %s (luid 0x%08lX_0x%08lX)", current_.shortName.c_str(), static_cast<unsigned long>(luidHigh_), luidLow_);
    }
    return true;
}

GpuReading GpuMonitor::Sample(HMONITOR monitor)
{
    if (!EnsureAdapter(monitor))
        return current_;

    if (!query_) {
        PDH_HQUERY q = nullptr;
        PDH_HCOUNTER ctr = nullptr;
        if (PdhOpenQueryW(nullptr, 0, &q) != ERROR_SUCCESS)
            return current_;
        if (PdhAddEnglishCounterW(q, L"\\GPU Engine(*)\\Utilization Percentage", 0, &ctr) != ERROR_SUCCESS) {
            PdhCloseQuery(q);
            return current_;
        }
        query_ = q;
        counter_ = ctr;
        collected_ = PdhCollectQueryData(q) == ERROR_SUCCESS;
        return current_;
    }

    auto* const q = static_cast<PDH_HQUERY>(query_);
    auto* const ctr = static_cast<PDH_HCOUNTER>(counter_);
    if (PdhCollectQueryData(q) != ERROR_SUCCESS) {
        CloseQuery();
        return current_;
    }
    if (!collected_) {
        collected_ = true;
        return current_;
    }

    DWORD bufBytes = 0;
    DWORD itemCount = 0;
    PDH_STATUS st = PdhGetFormattedCounterArrayW(ctr, PDH_FMT_DOUBLE, &bufBytes, &itemCount, nullptr);
    if ((st != static_cast<PDH_STATUS>(PDH_MORE_DATA) && st != ERROR_SUCCESS) || bufBytes == 0)
        return current_;

    std::vector<std::byte> buf(bufBytes);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
    st = PdhGetFormattedCounterArrayW(ctr, PDH_FMT_DOUBLE, &bufBytes, &itemCount, items);
    if (st != ERROR_SUCCESS)
        return current_;

    std::vector<GpuCounterSample> samples;
    samples.reserve(itemCount);
    for (DWORD i = 0; i < itemCount; ++i)
        samples.push_back({items[i].szName, items[i].FmtValue.CStatus, items[i].FmtValue.doubleValue});
    current_.utilization = AggregateGpuEngineUtilization(samples, luidHigh_, luidLow_);
    return current_;
}

} // namespace atrium
