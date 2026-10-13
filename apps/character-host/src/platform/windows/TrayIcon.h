#pragma once

#include <Windows.h>

#include <functional>
#include <string_view>

enum class TrayIconCommand
{
    Chat,
    DesktopNotes,
    Settings,
    OnlineApiUsage,
    Floating,
    Desktop,
    DesktopLife,
    Exit
};

class TrayIcon final
{
public:
    using CommandCallback = std::function<void(TrayIconCommand command)>;

    TrayIcon() = default;
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    void Create(HINSTANCE instance, CommandCallback commandCallback);
    void Destroy() noexcept;
    void NotifyFocusCompleted() noexcept;
    void NotifyCompanionActionUnavailable(std::wstring_view text) noexcept;

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle,
        UINT message,
        WPARAM wParam,
        LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void AddIcon(bool throwOnFailure);
    void ShowContextMenu() noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    CommandCallback commandCallback_;
    UINT taskbarCreatedMessage_ = 0;
    bool windowClassRegistered_ = false;
    bool iconAdded_ = false;
};
