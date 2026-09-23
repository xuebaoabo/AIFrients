#pragma once

#include <Windows.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

class DesktopLifeWindow final
{
public:
    using ActionHandler = std::function<void(std::string_view)>;
    DesktopLifeWindow() = default;
    ~DesktopLifeWindow();
    DesktopLifeWindow(const DesktopLifeWindow&) = delete;
    DesktopLifeWindow& operator=(const DesktopLifeWindow&) = delete;

    void SetActionHandler(ActionHandler handler);
    void Show();
    void Hide() noexcept;
    void Destroy() noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    void SetState(std::wstring status, bool paused, std::vector<std::string> availableActionIds,
        std::wstring_view sceneId = L"realistic_reading_v1");

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void Create();
    void UpdateFont();
    void ResizeToContents() noexcept;
    [[nodiscard]] std::size_t SceneActionCount() const noexcept;
    [[nodiscard]] bool IsActionVisible(std::size_t index) const noexcept;
    void Layout() noexcept;
    void Refresh() noexcept;

    HWND window_ = nullptr;
    HWND introduction_ = nullptr;
    HWND status_ = nullptr;
    std::vector<HWND> buttons_;
    HFONT font_ = nullptr;
    HBRUSH paperBrush_ = nullptr;
    UINT dpi_ = 96;
    bool paused_ = false;
    std::wstring statusText_ = L"选择一个互动，或让她安静陪伴。";
    std::wstring sceneId_ = L"realistic_reading_v1";
    std::vector<std::string> availableActions_;
    ActionHandler onAction_;
};
