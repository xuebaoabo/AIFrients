#pragma once

#include "platform/windows/ProjectSpaceSourceReader.h"
#include "productivity/LocalCreateOperation.h"

#include <functional>
#include <optional>
#include <set>

inline constexpr std::size_t MaximumLocalPlanGoalCharacters = 1600;
inline constexpr std::size_t MaximumLocalPlanStepCharacters = 2000;
enum class LocalPlanTemplate { Meeting, Decision, Review };
enum class LocalPlanStatus { Draft, Confirmed, Paused, Failed, Completed, Cancelled, NeedsReview };
enum class LocalPlanStepStatus { Pending, Executing, Succeeded, Failed, Unknown, Skipped };

struct LocalPlanStep final
{
    std::wstring id;
    bool selected = true;
    ProductivityKind action = ProductivityKind::Todo;
    std::wstring text;
    LocalPlanStepStatus status = LocalPlanStepStatus::Pending;
    std::wstring operationId;
    std::wstring resultId;
    std::optional<ProjectSourceReference> result;
    std::wstring receiptApprovalToken;
    std::vector<ProjectSourceReference> receiptSources;
    std::wstring receiptGoal;
    std::wstring message;
    bool operator==(const LocalPlanStep&) const = default;
};

struct LocalPlanRecord final
{
    std::wstring id;
    std::uint64_t revision = 1;
    LocalPlanTemplate templateId = LocalPlanTemplate::Meeting;
    std::wstring userGoal;
    std::wstring projectId;
    std::uint64_t projectRevision = 0;
    std::wstring projectGoal;
    std::vector<ProjectSourceReference> sources;
    std::vector<LocalPlanStep> steps;
    std::wstring approvalToken;
    LocalPlanStatus status = LocalPlanStatus::Draft;
    bool operator==(const LocalPlanRecord&) const = default;
};

struct LocalPlanContext final
{
    ProjectSpaceRecord project;
    // Current live sources only. ReadContext filters these to exact current
    // project associations; their bodies are not copied into plan provenance.
    std::vector<ProjectSpaceSource> sources;
};

class LocalPlanService final
{
public:
    void Initialize(const std::filesystem::path& path) noexcept;
    [[nodiscard]] const std::vector<LocalPlanRecord>& Plans() const noexcept { return plans_; }
    [[nodiscard]] const LocalPlanRecord* Find(std::wstring_view id) const noexcept;
    [[nodiscard]] bool CanWrite() const noexcept { return initialized_ && writable_ && !stopped_; }
    [[nodiscard]] bool IsBusy() const noexcept { return busy_; }
    [[nodiscard]] const std::wstring& Error() const noexcept { return error_; }
    [[nodiscard]] const std::filesystem::path& Path() const noexcept { return path_; }
    [[nodiscard]] std::optional<LocalPlanContext> ReadContext(std::wstring_view projectId) noexcept;
    [[nodiscard]] std::optional<std::wstring> Create(LocalPlanTemplate templateId,
        std::wstring_view projectId, const std::vector<ProjectSourceReference>& sources,
        std::wstring_view userGoal) noexcept;
    // Only goal and editable steps' text/selection can change here. IDs,
    // actions, context, and all existing receipts are service-owned.
    [[nodiscard]] bool Save(const LocalPlanRecord& candidate, const LocalPlanRecord& expected) noexcept;
    [[nodiscard]] bool Rebind(std::wstring_view id, const LocalPlanRecord& expected,
        const std::vector<ProjectSourceReference>& sources, std::wstring_view userGoal) noexcept;
    [[nodiscard]] bool Confirm(std::wstring_view id, const LocalPlanRecord& expected) noexcept;
    [[nodiscard]] bool ExecuteNext(std::wstring_view id, const LocalPlanRecord& expected) noexcept;
    [[nodiscard]] bool Pause(std::wstring_view id, const LocalPlanRecord& expected) noexcept;
    [[nodiscard]] bool Resume(std::wstring_view id, const LocalPlanRecord& expected) noexcept;
    [[nodiscard]] bool Cancel(std::wstring_view id, const LocalPlanRecord& expected) noexcept;
    // Query facts only. Even a definitely absent operation is never created
    // by reconciliation. Absence cannot disprove a previous commit, so an
    // unknown operation remains locked when its business store is missing.
    [[nodiscard]] bool Reconcile(std::wstring_view id, const LocalPlanRecord& expected) noexcept;
    [[nodiscard]] bool CanExecute(std::wstring_view id) noexcept;
    [[nodiscard]] bool Reload() noexcept;
    void Stop() noexcept;
    [[nodiscard]] static bool CanEditStep(const LocalPlanStep& step) noexcept
    { return step.status == LocalPlanStepStatus::Pending || step.status == LocalPlanStepStatus::Failed; }

    std::function<std::optional<LocalPlanContext>(std::wstring_view)> onReadContext;
    std::function<ProductivityCreateResult(ProductivityKind, std::wstring_view,
        std::wstring_view, std::wstring_view)> onQueryCreate;
    std::function<ProductivityCreateResult(ProductivityKind, std::wstring_view,
        std::wstring_view, std::wstring_view)> onCreate;

private:
    [[nodiscard]] bool Publish(std::vector<LocalPlanRecord> candidate) noexcept;
    [[nodiscard]] bool Replace(LocalPlanRecord candidate, const LocalPlanRecord& expected) noexcept;
    [[nodiscard]] bool CheckExpected(std::wstring_view id, const LocalPlanRecord& expected) noexcept;
    [[nodiscard]] bool InputsCurrent(const LocalPlanRecord& plan) noexcept;
    [[nodiscard]] bool ReceiptsCurrent(const LocalPlanRecord& plan) noexcept;
    [[nodiscard]] bool Invalidate(LocalPlanRecord plan, std::wstring_view message) noexcept;
    void SetError(std::wstring_view text) noexcept;
    std::filesystem::path path_;
    std::vector<LocalPlanRecord> plans_;
    std::string baseline_;
    std::set<std::wstring> armed_;
    std::wstring error_;
    bool baselineExists_ = false;
    bool initialized_ = false;
    bool writable_ = false;
    bool stopped_ = false;
    bool busy_ = false;
    int failedReceipt_ = -1;
};
