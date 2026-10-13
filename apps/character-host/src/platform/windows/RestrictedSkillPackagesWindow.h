#pragma once
#include "skills/RestrictedSkillPackages.h"
#include "platform/windows/FloatingToolVisuals.h"
#include <Windows.h>

namespace RestrictedSkillControl
{
inline constexpr int Source = 9200, Package = 9201, Input = 9202, Language = 9203;
inline constexpr int Detail = 9204, State = 9205, Status = 9206;
inline constexpr int Preflight = 9210, ConfirmImport = 9211, Rollback = 9212;
inline constexpr int Plan = 9213, Enable = 9214, Run = 9215, Disable = 9216;
inline constexpr int Revoke = 9217, Clear = 9218, Reload = 9219, Close = 9220;
}
class RestrictedSkillPackagesWindow final
{
public:
    explicit RestrictedSkillPackagesWindow(RestrictedSkillPackages& packages) : packages_(packages) {}
    ~RestrictedSkillPackagesWindow();
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost,
        const std::filesystem::path& sourceRoot, const std::filesystem::path& statePath);
    void Hide() noexcept;
    void Destroy() noexcept;
    void RevokeAll() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    bool IsVisible() const noexcept;
    bool IsBusy() const noexcept { return busy_; }
    bool PreTranslateMessage(const MSG& message) noexcept;

private:
    static LRESULT CALLBACK Procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(UINT, WPARAM, LPARAM);
    void CreateControls();
    void Layout() noexcept;
    void Refresh() noexcept;
    void Action(int id) noexcept;
    RestrictedSkillInput InputDescriptor() const;
    std::wstring InputText() const;
    std::string PackageId() const;
    RestrictedSkillPackages& packages_;
    HWND window_ = nullptr;
    HFONT font_ = nullptr, titleFont_ = nullptr;
    FloatingToolVisuals::Shadow shadow_;
    UINT dpi_ = 96;
    bool initialized_ = false, busy_ = false, updating_ = false;
};
