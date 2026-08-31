#include "platform/windows/DisplayMonitorInfo.h"

#include <cwchar>

namespace
{
BOOL CALLBACK EnumerateMonitor(
    HMONITOR monitor,
    HDC,
    LPRECT,
    LPARAM parameter) noexcept
{
    auto& monitors = *reinterpret_cast<std::vector<DisplayMonitorInfo>*>(parameter);
    MONITORINFOEXW monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo))
    {
        return TRUE;
    }

    try
    {
        monitors.push_back(DisplayMonitorInfo{
            monitor,
            monitorInfo.szDevice,
            monitorInfo.rcMonitor,
            monitorInfo.rcWork,
            (monitorInfo.dwFlags & MONITORINFOF_PRIMARY) != 0});
    }
    catch (...)
    {
        return FALSE;
    }
    return TRUE;
}
}

std::vector<DisplayMonitorInfo> EnumerateDisplayMonitorInfo() noexcept
{
    std::vector<DisplayMonitorInfo> monitors;
    static_cast<void>(EnumDisplayMonitors(
        nullptr,
        nullptr,
        &EnumerateMonitor,
        reinterpret_cast<LPARAM>(&monitors)));
    return monitors;
}

bool IsPrimaryMonitorDevice(const std::wstring& deviceName) noexcept
{
    return deviceName.empty()
        || _wcsicmp(deviceName.c_str(), L"primary") == 0;
}
