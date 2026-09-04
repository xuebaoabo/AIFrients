#pragma once

#include <Windows.h>

#include <filesystem>
#include <string_view>

namespace DesktopPresentationDebugLog
{
void Initialize(const std::filesystem::path& logPath) noexcept;
void Shutdown() noexcept;
void Write(std::wstring_view message) noexcept;
void WriteWin32Failure(std::wstring_view apiName, DWORD error) noexcept;
void LogWindowState(std::wstring_view stage, HWND windowHandle) noexcept;
void LogRaisedSiblingZOrder(
    std::wstring_view stage,
    HWND parent,
    HWND defView,
    HWND character,
    HWND workerW) noexcept;
}
