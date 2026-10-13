#pragma once
#include <array>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct RestrictedSkillSource final
{
    std::wstring filename, name;
    std::string id, sha256;
    int version = 0;
};
struct RestrictedSkillManifest final
{
    std::string id, program;
    int version = 0, maxItems = 0;
    std::wstring name, description;
    std::vector<std::wstring> labels;
};
struct RestrictedSkillInstalled final
{
    std::string id;
    int current = 0, previous = 0;
    bool operator==(const RestrictedSkillInstalled&) const = default;
};
struct RestrictedSkillInput final
{
    std::string object = "input.currentText", version, language;
    std::size_t characters = 0;
    bool operator==(const RestrictedSkillInput&) const = default;
};

// Two reviewed, data-only packages. Installed version metadata is durable;
// permission and output are deliberately process-local and input-version bound.
// No business-store reader, model, shell or tool writer is exposed to a package.
class RestrictedSkillPackages final
{
public:
    static const std::array<RestrictedSkillSource, 4>& Sources();
    static RestrictedSkillManifest ParseManifest(std::string_view json);
    static std::string InputVersion(std::wstring_view text, std::string_view language);
    void Initialize(const std::filesystem::path& sourceRoot, const std::filesystem::path& statePath) noexcept;
    bool Reload() noexcept;
    bool Preflight(std::wstring_view filename) noexcept;
    bool PreviewRollback(std::string_view id) noexcept;
    bool ConfirmImport() noexcept;
    bool PreviewPermission(std::string_view id, const RestrictedSkillInput& input) noexcept;
    bool ConfirmEnable() noexcept;
    bool Run(std::string_view id, const RestrictedSkillInput& input) noexcept;
    void InputChanged(const RestrictedSkillInput& input) noexcept;
    void Disable(std::string_view id) noexcept;
    void DisableAll() noexcept;
    void Stop() noexcept;
    bool IsEnabled(std::string_view id) const noexcept;
    bool CanWrite() const noexcept { return initialized_ && writable_ && !stopped_; }
    const std::vector<RestrictedSkillInstalled>& Installed() const noexcept { return installed_; }
    const RestrictedSkillInstalled* Find(std::string_view id) const noexcept;
    const std::wstring& Preview() const noexcept { return preview_; }
    const std::wstring& Output() const noexcept { return output_; }
    const std::wstring& Status() const noexcept { return status_; }
    bool HasImportPreview() const noexcept { return import_.has_value(); }
    bool HasPermissionPreview() const noexcept { return permission_.has_value(); }
    // Called only after an enabled package's exact input/version is validated.
    std::function<std::optional<std::wstring>(const RestrictedSkillInput&)> onReadInput;

private:
    struct Import { RestrictedSkillSource source; RestrictedSkillManifest manifest;
        std::string baseline; bool baselineExists = false, rollback = false; };
    struct Grant { std::string id; int packageVersion = 0; RestrictedSkillInput input; };
    RestrictedSkillManifest ReadSource(const RestrictedSkillSource& source) const;
    bool StateCurrent() noexcept;
    bool Publish(std::vector<RestrictedSkillInstalled> next) noexcept;
    const RestrictedSkillSource* Source(std::string_view id, int version) const noexcept;
    void Fail(std::wstring_view message) noexcept;
    std::filesystem::path sourceRoot_, statePath_;
    std::vector<RestrictedSkillInstalled> installed_;
    std::vector<Grant> grants_;
    std::optional<Import> import_;
    std::optional<Grant> permission_;
    std::wstring preview_, output_, status_;
    std::string baseline_;
    RestrictedSkillInput input_;
    bool baselineExists_ = false, initialized_ = false, writable_ = false, stopped_ = false;
};
