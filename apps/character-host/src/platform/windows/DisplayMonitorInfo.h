#pragma once

#include <Windows.h>

#include <string>
#include <vector>

struct DisplayMonitorInfo final
{
    HMONITOR handle = nullptr;
    std::wstring deviceName;
    RECT monitorRectangle{};
    RECT workRectangle{};
    bool isPrimary = false;
};

[[nodiscard]] std::vector<DisplayMonitorInfo> EnumerateDisplayMonitorInfo() noexcept;
[[nodiscard]] bool IsPrimaryMonitorDevice(const std::wstring& deviceName) noexcept;
