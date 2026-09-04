#pragma once

#include "data/UserDataManager.h"

#include <Windows.h>

#include <functional>
#include <optional>

class DataManagementWindow final
{
public:
    using OpenFolderCallback = std::function<bool()>;
    using ExportCallback = std::function<UserDataOperationReport(
        const std::filesystem::path& exportDirectory)>;
    using ClearCallback = std::function<bool()>;
    using ResetCallback =
        std::function<std::optional<UserDataOperationReport>()>;

    DataManagementWindow() = default;
    ~DataManagementWindow();

    DataManagementWindow(const DataManagementWindow&) = delete;
    DataManagementWindow& operator=(const DataManagementWindow&) = delete;

    void Create(HINSTANCE instance);
    void Destroy() noexcept;
    void Show() noexcept;
    void Hide() noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;

    void SetOpenFolderCallback(OpenFolderCallback callback) noexcept;
    void SetExportCallback(ExportCallback callback) noexcept;
    void SetClearConversationCallback(ClearCallback callback) noexcept;
    void SetClearMemoryCallback(ClearCallback callback) noexcept;
    void SetResetCallback(ResetCallback callback) noexcept;

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void LayoutControls(int width, int height) noexcept;
    void Paint(HDC deviceContext) noexcept;
    void RecreateFonts(unsigned int dpi) noexcept;
    void PositionInitialWindow();
    void ExportData();
    void ClearConversationHistory();
    void ClearLongTermMemory();
    void ResetAiFriends();
    void DrawOwnerDrawButton(const DRAWITEMSTRUCT& item) noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    HWND title_ = nullptr;
    HWND description_ = nullptr;
    HWND openFolderButton_ = nullptr;
    HWND exportButton_ = nullptr;
    HWND clearConversationButton_ = nullptr;
    HWND clearMemoryButton_ = nullptr;
    HWND resetButton_ = nullptr;
    HWND credentialNote_ = nullptr;
    HWND closeButton_ = nullptr;
    HBRUSH backgroundBrush_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr;
    HFONT controlFont_ = nullptr;
    HFONT titleFont_ = nullptr;
    HFONT smallFont_ = nullptr;
    HFONT iconFont_ = nullptr;
    RECT cardRectangle_{};
    OpenFolderCallback openFolderCallback_;
    ExportCallback exportCallback_;
    ClearCallback clearConversationCallback_;
    ClearCallback clearMemoryCallback_;
    ResetCallback resetCallback_;
    unsigned int layoutDpi_ = USER_DEFAULT_SCREEN_DPI;
    bool windowClassRegistered_ = false;
};
