#pragma once

#include <Windows.h>

#include <cstdint>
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
    void PositionNearRectangle(
        const RECT& anchorRectangle,
        const RECT& workRectangle,
        unsigned int targetDpi) noexcept;
    void SetSending(bool isSending) noexcept;
    void AppendUserMessage(const std::wstring& message);
    void AppendAssistantMessage(const std::wstring& message);
    void AppendSystemMessage(const std::wstring& message);
    void SetSubmitCallback(SubmitCallback callback) noexcept;

    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool ConfirmExit() noexcept;
    [[nodiscard]] std::uint64_t DraftRevision() const noexcept { return draftRevision_; }

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle,
        UINT message,
        WPARAM wParam,
        LPARAM lParam);

    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void LayoutControls(int widthPx, int heightPx) noexcept;
    void UpdateInputViewport() noexcept;
    void PositionInitialWindow();
    void SubmitInput() noexcept;
    void PaintWindow(HDC targetDeviceContext = nullptr) noexcept;
    void DrawSendButton(const DRAWITEMSTRUCT& drawItem) noexcept;
    void RecreateUiResources() noexcept;
    void SetStatusMessage(std::wstring message, bool isError) noexcept;
    [[nodiscard]] bool IsInputMethodComposing() const noexcept;
    static LRESULT CALLBACK InputSubclassProcedure(
        HWND windowHandle,
        UINT message,
        WPARAM wParam,
        LPARAM lParam,
        UINT_PTR subclassId,
        DWORD_PTR referenceData);

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    HWND inputEdit_ = nullptr;
    HWND sendButton_ = nullptr;
    HFONT controlFont_ = nullptr;
    HFONT headingFont_ = nullptr;
    HFONT captionFont_ = nullptr;
    HBRUSH backgroundBrush_ = nullptr;
    HBRUSH inputBrush_ = nullptr;
    SubmitCallback submitCallback_;
    std::wstring statusMessage_;
    bool windowClassRegistered_ = false;
    bool isSending_ = false;
    bool statusIsError_ = false;
    bool imeComposing_ = false;
    bool confirmingExit_ = false;
    std::uint64_t draftRevision_ = 0;
};
