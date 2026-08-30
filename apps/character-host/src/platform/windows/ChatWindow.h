#pragma once

#include <Windows.h>

#include <functional>
#include <string>

class ChatWindow final
{
public:
    using SubmitCallback = std::function<bool(std::wstring message)>;

    ChatWindow() = default;
    ~ChatWindow();

    ChatWindow(const ChatWindow&) = delete;
    ChatWindow& operator=(const ChatWindow&) = delete;

    void Create(HINSTANCE instance);
    void Destroy() noexcept;
    void Toggle() noexcept;
    void Show() noexcept;
    void Hide() noexcept;
    void SetSending(bool isSending) noexcept;
    void AppendUserMessage(const std::wstring& message);
    void AppendAssistantMessage(const std::wstring& message);
    void AppendSystemMessage(const std::wstring& message);
    void SetSubmitCallback(SubmitCallback callback) noexcept;

    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle,
        UINT message,
        WPARAM wParam,
        LPARAM lParam);

    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void LayoutControls(int widthPx, int heightPx) noexcept;
    void PositionInitialWindow();
    void SubmitInput() noexcept;
    void AppendHistoryLine(const std::wstring& speaker, const std::wstring& message);
    [[nodiscard]] bool IsInputMethodComposing() const noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    HWND historyEdit_ = nullptr;
    HWND inputEdit_ = nullptr;
    HWND sendButton_ = nullptr;
    HFONT controlFont_ = nullptr;
    SubmitCallback submitCallback_;
    bool windowClassRegistered_ = false;
    bool isSending_ = false;
};
