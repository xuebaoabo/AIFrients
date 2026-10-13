#include "productivity/ProjectFactReview.h"

#include <algorithm>

namespace
{
const wchar_t* Kind(ProductivityKind kind) noexcept
{
    switch (kind)
    {
    case ProductivityKind::Memo: return L"备忘";
    case ProductivityKind::Todo: return L"待办";
    case ProductivityKind::Reminder: return L"提醒";
    }
    return L"未知来源";
}

const wchar_t* State(ProjectFactSourceState state) noexcept
{
    switch (state)
    {
    case ProjectFactSourceState::Current: return L"当前版本与明确关联一致";
    case ProjectFactSourceState::Changed: return L"源版本已变化，显示当前原文；尚未重新确认";
    case ProjectFactSourceState::Missing: return L"源已缺失（已处理或移除，状态未知）";
    case ProjectFactSourceState::Replaced: return L"身份已变化；新记录正文不可访问";
    case ProjectFactSourceState::Unreadable: return L"来源暂不可读或无法唯一核实";
    case ProjectFactSourceState::Unlinked: return L"历史来源已取消关联；仅保留引用信息";
    case ProjectFactSourceState::Handwritten: return L"用户手写，无外部来源";
    case ProjectFactSourceState::HistoricalVersion: return L"保留历史依据版本；能定位的仅是当前原文";
    }
    return L"状态未知";
}

bool ValidReference(const ProjectSourceReference& ref) noexcept
{
    const auto kind = static_cast<int>(ref.key.kind);
    return kind >= 0 && kind <= 2 && !ref.key.id.empty() && ref.createdAt != 0 && !ref.versionToken.empty();
}

struct Resolution final
{
    ProjectFactSourceState state = ProjectFactSourceState::Unreadable;
    const ProjectSpaceSource* live = nullptr;
};

Resolution Resolve(const ProjectSourceReference& linked, std::span<const ProjectSpaceSource> latest,
    bool failed) noexcept
{
    if (failed || !ValidReference(linked)) return {};
    const ProjectSpaceSource* matchingKey = nullptr;
    for (const auto& source : latest)
    {
        // Only metadata is inspected until the explicit key and birth match.
        if (source.reference.key != linked.key) continue;
        if (matchingKey) return {}; // Ambiguous provider data cannot pick a body.
        matchingKey = &source;
    }
    if (!matchingKey) return {ProjectFactSourceState::Missing, nullptr};
    if (matchingKey->reference.createdAt != linked.createdAt)
        return {ProjectFactSourceState::Replaced, nullptr};
    if (!ValidReference(matchingKey->reference)) return {};
    return {matchingKey->reference == linked ? ProjectFactSourceState::Current : ProjectFactSourceState::Changed, matchingKey};
}

const ProjectSourceReference* Associated(const ProjectSpaceRecord& project, const ProjectSourceReference& source) noexcept
{
    const auto found = std::find_if(project.sources.begin(), project.sources.end(), [&](const auto& linked)
    { return linked.key == source.key && linked.createdAt == source.createdAt; });
    return found == project.sources.end() ? nullptr : &*found;
}

std::wstring SourceRowId(const ProjectSourceReference& source)
{
    return L"source:" + std::to_wstring(static_cast<int>(source.key.kind)) + L":" + source.key.id
        + L":" + std::to_wstring(source.createdAt);
}
}

ProjectFactReview BuildProjectFactReview(const ProjectSpaceRecord& project,
    std::span<const ProjectSpaceSource> latestSources, bool sourceReadFailed)
{
    ProjectFactReview review;
    review.project = project; review.sourceReadFailed = sourceReadFailed;
    review.counts.linkedSources = project.sources.size();
    review.rows.reserve(project.sources.size() + project.decisions.size());
    for (const auto& linked : project.sources)
    {
        ProjectFactRow row;
        row.kind = ProjectFactRowKind::Source; row.id = SourceRowId(linked); row.sourceRef = linked;
        const auto resolution = Resolve(linked, latestSources, sourceReadFailed);
        row.sourceState = resolution.state;
        row.label = std::wstring(Kind(linked.key.kind)) + L" · " + State(row.sourceState);
        if (resolution.live)
        {
            // This is the current body of the explicitly associated identity,
            // never a version-history copy or another record sharing its ID.
            row.body = resolution.live->text; row.currentRef = resolution.live->reference;
            row.canOpenSource = true; row.canUseForPlan = resolution.state == ProjectFactSourceState::Current;
            if (row.canUseForPlan) review.planSources.push_back(linked);
            switch (linked.key.kind)
            {
            case ProductivityKind::Memo:
                ++review.counts.memosAvailable; row.label += L" · 资料（没有完成状态）"; break;
            case ProductivityKind::Todo:
                row.todoCompleted = resolution.live->completed;
                if (*row.todoCompleted) { ++review.counts.todosCompleted; row.label += L" · 当前已完成"; }
                else { ++review.counts.todosPending; row.label += L" · 当前未完成"; }
                break;
            case ProductivityKind::Reminder:
                ++review.counts.remindersPending; row.label += L" · 当前待提醒"; break;
            }
        }
        switch (row.sourceState)
        {
        case ProjectFactSourceState::Changed: ++review.counts.sourcesChanged; break;
        case ProjectFactSourceState::Missing: ++review.counts.sourcesMissing; break;
        case ProjectFactSourceState::Replaced: ++review.counts.sourcesReplaced; break;
        case ProjectFactSourceState::Unreadable: ++review.counts.sourcesUnreadable; break;
        default: break;
        }
        review.rows.push_back(std::move(row));
    }
    for (const auto& decision : project.decisions)
    {
        ProjectFactRow row;
        row.kind = ProjectFactRowKind::Decision; row.id = L"decision:" + decision.id;
        row.body = decision.text; row.decisionStatus = decision.status; row.sourceRef = decision.source;
        if (decision.status == ProjectDecisionStatus::Current) ++review.counts.decisionsCurrent;
        else ++review.counts.decisionsSuperseded;
        row.label = decision.status == ProjectDecisionStatus::Current ? L"当前决定" : L"已替代决定";
        if (!decision.source) row.sourceState = ProjectFactSourceState::Handwritten;
        else if (const auto* linked = Associated(project, *decision.source))
        {
            const auto resolution = Resolve(*linked, latestSources, sourceReadFailed);
            row.sourceState = resolution.state;
            if (resolution.live)
            {
                row.currentRef = resolution.live->reference; row.canOpenSource = true;
                if (decision.source->versionToken != resolution.live->reference.versionToken)
                { row.sourceState = ProjectFactSourceState::HistoricalVersion; ++review.counts.decisionsHistorical; }
            }
            else ++review.counts.decisionsUnavailable;
        }
        else
        {
            // Association is the permission gate. Do not resolve historical
            // metadata against a global pool or copy any referenced source body.
            row.sourceState = ProjectFactSourceState::Unlinked; ++review.counts.decisionsUnlinked;
        }
        row.label += L" · "; row.label += State(row.sourceState);
        review.rows.push_back(std::move(row));
    }
    const auto& count = review.counts;
    review.summary = L"关联资料 " + std::to_wstring(count.linkedSources) + L"：可读备忘 " + std::to_wstring(count.memosAvailable)
        + L" · 当前已完成待办 " + std::to_wstring(count.todosCompleted) + L" · 当前未完成待办 " + std::to_wstring(count.todosPending)
        + L" · 当前待提醒 " + std::to_wstring(count.remindersPending);
    review.summary += L"\r\n版本变化 " + std::to_wstring(count.sourcesChanged) + L" · 缺失 " + std::to_wstring(count.sourcesMissing)
        + L" · 身份变化 " + std::to_wstring(count.sourcesReplaced) + L" · 不可核实 " + std::to_wstring(count.sourcesUnreadable);
    review.summary += L"\r\n当前决定 " + std::to_wstring(count.decisionsCurrent) + L" · 已替代决定 " + std::to_wstring(count.decisionsSuperseded)
        + L" · 历史依据版本 " + std::to_wstring(count.decisionsHistorical) + L" · 历史来源取消关联 " + std::to_wstring(count.decisionsUnlinked);
    review.summary += L"\r\n这是原记录的当前事实；备忘没有完成状态，消失的提醒不推断已完成。下一步由你填写并明确选择来源，进入计划预览后仍需确认。";
    return review;
}
