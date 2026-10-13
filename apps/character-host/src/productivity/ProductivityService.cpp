#include "productivity/ProductivityService.h"
#include "platform/windows/NotebookPageSource.h"
#include "reminder/ReminderSchedule.h"
#include "todo/MemoTodoCopy.h"
#include "diagnostics/LocalProductEvents.h"

#include <algorithm>
#include <cwctype>
#include <limits>

namespace
{
std::wstring_view Trim(std::wstring_view text)
{
    while (!text.empty() && (std::iswspace(text.front()) || text.front() == L'\u3000')) text.remove_prefix(1);
    while (!text.empty() && (std::iswspace(text.back()) || text.back() == L'\u3000')) text.remove_suffix(1);
    return text;
}
std::wstring_view Body(std::wstring_view text)
{
    text = Trim(text);
    if (!text.empty() && (text.front() == L':' || text.front() == L'：')) text.remove_prefix(1);
    return Trim(text);
}
int Number(std::wstring_view text)
{
    if (text.empty()) return -1;
    int value = 0;
    if (std::all_of(text.begin(), text.end(), [](wchar_t ch) { return ch >= L'0' && ch <= L'9'; }))
    {
        if (text.size() > 6) return -1;
        for (const auto ch : text) value = value * 10 + ch - L'0';
        return value;
    }
    const auto digit = [](wchar_t ch)
    {
        const auto position = std::wstring_view(L"零一二三四五六七八九").find(ch);
        return ch == L'两' ? 2 : position == std::wstring_view::npos ? -1 : static_cast<int>(position);
    };
    if (text.size() == 1 && text.front() != L'十') return digit(text.front());
    const auto ten = text.find(L'十');
    if (ten == std::wstring_view::npos || ten > 1 || text.size() > ten + 2) return -1;
    const int tens = ten == 0 ? 1 : digit(text.front());
    const int units = text.size() == ten + 1 ? 0 : digit(text.back());
    return tens < 1 || units < 0 ? -1 : tens * 10 + units;
}
std::wstring Clock(std::wstring_view value)
{
    value = Trim(value);
    bool afternoon = false;
    for (const auto prefix : {L"下午", L"晚上", L"早上", L"上午"})
        if (value.starts_with(prefix)) { afternoon = std::wstring_view(prefix) == L"下午" || std::wstring_view(prefix) == L"晚上"; value.remove_prefix(2); break; }
    const auto point = value.find(L'点');
    if (point == std::wstring_view::npos) return std::wstring(value);
    int hour = Number(value.substr(0, point));
    auto rest = value.substr(point + 1);
    if (rest.ends_with(L'分')) rest.remove_suffix(1);
    const int minute = rest.empty() ? 0 : rest == L"半" ? 30 : Number(rest);
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return {};
    if (afternoon && hour < 12) hour += 12;
    wchar_t clock[8]{}; swprintf_s(clock, L"%02d:%02d", hour, minute);
    return clock;
}
std::uint64_t ReminderId(std::wstring_view value)
{
    if (value.empty() || value.size() > 19) return 0;
    constexpr auto maximum = static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)());
    std::uint64_t id = 0;
    for (const auto ch : value)
    {
        if (ch < L'0' || ch > L'9') return 0;
        const auto digit = static_cast<std::uint64_t>(ch - L'0');
        if (id > (maximum - digit) / 10) return 0;
        id = id * 10 + digit;
    }
    return id;
}
ProductEventSource EventSource(ProductivityKind kind)
{
    return kind == ProductivityKind::Memo ? ProductEventSource::Memo : kind == ProductivityKind::Todo ? ProductEventSource::Todo : ProductEventSource::Reminder;
}
void Record(ProductivityKind kind, ProductEventAction action)
{
    LocalProductEvents::Instance().Record(ProductEventKind::MeaningfulInteraction, EventSource(kind), action);
}

ProductivityCreateResult AdoptCreatedResult(ProductivityKind kind, LocalCreateResult local) noexcept
{
    ProductivityCreateResult result;
    result.outcome = local.outcome; result.key.kind = kind; result.key.id.swap(local.resultId);
    result.createdAtUtc.swap(local.createdAtUtc); result.updatedAtUtc.swap(local.updatedAtUtc);
    result.createdAtFileTime = local.createdAtFileTime;
    result.versionToken.swap(local.versionToken); result.message.swap(local.message);
    return result;
}
}

std::optional<ProductivityIntent> ParseProductivityIntent(std::wstring_view text, std::uint64_t now)
{
    text = Trim(text);
    if (text.starts_with(L"小棉，") || text.starts_with(L"小棉,") || text.starts_with(L"小棉：")) text = Trim(text.substr(3));
    for (const auto prefix : {L"请帮我", L"帮我", L"请"})
        if (text.starts_with(prefix)) { text = Trim(text.substr(std::wstring_view(prefix).size())); break; }
    for (const auto phrase : {L"看看备忘录", L"看看便签", L"看看我的备忘录", L"我记了什么"})
        if (text == phrase) return ProductivityIntent{ProductivityKind::Memo, ProductivityIntentAction::Browse};
    for (const auto phrase : {L"看看待办", L"看看我的待办", L"我还有哪些待办", L"还有什么要做", L"还有哪些待办"})
        if (text == phrase) return ProductivityIntent{ProductivityKind::Todo, ProductivityIntentAction::Browse};
    for (const auto phrase : {L"看看提醒", L"看看我的提醒", L"有哪些提醒"})
        if (text == phrase) return ProductivityIntent{ProductivityKind::Reminder, ProductivityIntentAction::Browse};
    for (const auto prefix : {L"帮我记一下", L"帮我记下", L"记一下", L"记下", L"写个便签", L"添加备忘录", L"添加便签"})
        if (text.starts_with(prefix))
        {
            const auto body = Body(text.substr(std::wstring_view(prefix).size()));
            return ProductivityIntent{ProductivityKind::Memo, body.empty() ? ProductivityIntentAction::Capture : ProductivityIntentAction::Save, std::wstring(body)};
        }
    for (const auto prefix : {L"添加一个待办", L"添加待办", L"加个待办", L"新增待办"})
        if (text.starts_with(prefix))
        {
            const auto body = Body(text.substr(std::wstring_view(prefix).size()));
            return ProductivityIntent{ProductivityKind::Todo, body.empty() ? ProductivityIntentAction::Capture : ProductivityIntentAction::Save, std::wstring(body)};
        }
    if (text.starts_with(L"完成待办"))
        return ProductivityIntent{ProductivityKind::Todo, ProductivityIntentAction::Complete, std::wstring(Body(text.substr(4)))};
    if (text == L"提醒我" || text == L"加个提醒" || text == L"添加提醒")
        return ProductivityIntent{ProductivityKind::Reminder, ProductivityIntentAction::Capture};
    for (const auto marker : {L"分钟后提醒我", L"小时后提醒我", L"分钟后叫我", L"小时后叫我"})
    {
        const auto position = text.find(marker);
        if (position == std::wstring_view::npos) continue;
        const auto number = text.substr(0, position);
        const bool hours = std::wstring_view(marker).starts_with(L"小时");
        int minutes = hours && number == L"半" ? 30 : Number(number);
        if (minutes <= 0) return std::nullopt;
        if (hours && number != L"半") minutes *= 60;
        if (minutes > 525600) return std::nullopt;
        const auto body = Body(text.substr(position + std::wstring_view(marker).size()));
        return ProductivityIntent{ProductivityKind::Reminder, body.empty() ? ProductivityIntentAction::Capture : ProductivityIntentAction::Save,
            std::wstring(body), now + static_cast<std::uint64_t>(minutes) * 600000000ULL};
    }
    const auto marker = text.find(L"提醒我");
    if (marker != std::wstring_view::npos && marker > 2)
    {
        auto date = text.substr(0, marker);
        const auto choice = date.starts_with(L"明天") ? ReminderTimeChoice::Tomorrow : date.starts_with(L"今天") ? ReminderTimeChoice::Today : ReminderTimeChoice::None;
        if (choice != ReminderTimeChoice::None)
        {
            date.remove_prefix(2);
            const auto due = ResolveReminderTime(choice, Clock(date), now);
            if (!due) return std::nullopt;
            const auto body = Body(text.substr(marker + 3));
            return ProductivityIntent{ProductivityKind::Reminder, body.empty() ? ProductivityIntentAction::Capture : ProductivityIntentAction::Save, std::wstring(body), due};
        }
    }
    return std::nullopt;
}

bool ProductivityService::CanWrite(ProductivityKind kind) const
{
    if (kind == ProductivityKind::Memo) return memos_.CanWrite();
    if (kind == ProductivityKind::Todo) return todos_.CanWrite();
    const auto state = reminders_.GetLastLoadStatus();
    return state == StoreLoadStatus::Loaded || state == StoreLoadStatus::Missing;
}

std::vector<ProductivityRecord> ProductivityService::Records(ProductivityKind kind) const
{
    std::vector<ProductivityRecord> result;
    if (kind == ProductivityKind::Reminder)
        for (const auto& item : reminders_.GetPendingSnapshot()) result.push_back({{kind, std::to_wstring(item.id)}, item.text, false, item.dueAtFileTime, item.createdAtFileTime, item.attachments});
    else if (kind == ProductivityKind::Memo)
    {
        std::vector<const MemoItem*> items;
        for (const auto& item : memos_.Items()) items.push_back(&item);
        std::stable_sort(items.begin(), items.end(), [](const auto* a, const auto* b) { return a->updatedAtUtc > b->updatedAtUtc; });
        for (const auto* item : items) result.push_back({{kind, item->id}, item->text, false, 0, 0, item->attachments});
    }
    else for (const auto& item : todos_.Items()) result.push_back({{kind, item.id}, item.text, item.completed, 0, 0, item.attachments});
    return result;
}

std::optional<ProductivityRecord> ProductivityService::Find(const ProductivityKey& key) const
{
    if (key.kind == ProductivityKind::Memo)
    { for (const auto& item : memos_.Items()) if (item.id == key.id) return ProductivityRecord{key, item.text, false, 0, 0, item.attachments}; }
    else if (key.kind == ProductivityKind::Todo)
    { for (const auto& item : todos_.Items()) if (item.id == key.id) return ProductivityRecord{key, item.text, item.completed, 0, 0, item.attachments}; }
    else for (const auto& item : reminders_.GetPendingSnapshot())
        if (item.id == ReminderId(key.id)) return ProductivityRecord{key, item.text, false, item.dueAtFileTime, item.createdAtFileTime, item.attachments};
    return std::nullopt;
}

ProductivityResult ProductivityService::Save(const ProductivityKey& key, std::wstring_view text, std::uint64_t due)
{
    ProductivityResult result{false, key};
    if (key.kind == ProductivityKind::Reminder)
    {
        std::wstring body(text);
        for (auto& ch : body) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
        const auto saved = key.id.empty() ? reminders_.CreateDirect(body, due) : reminders_.UpdateDirect(ReminderId(key.id), body, due);
        result.success = saved.success;
        result.reminderFailure = saved.failure;
        if (saved.success) result.key.id = std::to_wstring(*saved.reminderId);
        result.message = saved.success ? L"好，到时我会叫你。" : saved.failure == ReminderOperationFailure::PastTime ? L"这个时间已经过去了，换个时间吧。"
            : saved.failure == ReminderOperationFailure::ValidationFailed ? L"提醒内容需要 1–120 字，请调整后再交给我。" : L"提醒没能保存，内容还在，可以再试一次。";
    }
    else
    {
        NotebookPageSource source = key.kind == ProductivityKind::Memo ? NotebookPageSource(memos_) : NotebookPageSource(todos_);
        result.success = source.Save(key.id, text, &result.key.id);
        result.message = result.success ? key.kind == ProductivityKind::Memo ? L"记好啦，需要时我们再一起翻。" : L"收到，先做好眼前这一件。"
            : source.Error().empty() ? L"保存未完成，当前内容仍保留，请稍后重试。" : source.Error();
    }
    if (result.success) Record(key.kind, key.id.empty() ? ProductEventAction::Created : ProductEventAction::Saved);
    return result;
}

ProductivityCreateResult ProductivityService::CreateIdempotent(ProductivityKind kind,
    std::wstring_view operationId, std::wstring_view resultId, std::wstring_view text) noexcept
{
    if (kind == ProductivityKind::Memo)
        return AdoptCreatedResult(kind, memos_.CreateIdempotent(operationId, resultId, text));
    if (kind == ProductivityKind::Todo)
        return AdoptCreatedResult(kind, todos_.CreateIdempotent(operationId, resultId, text));
    ProductivityCreateResult result; result.outcome = LocalCreateOutcome::NotCreated; result.key.kind = kind;
    return result;
}

ProductivityCreateResult ProductivityService::QueryIdempotentCreate(ProductivityKind kind,
    std::wstring_view operationId, std::wstring_view resultId, std::wstring_view text) noexcept
{
    if (kind == ProductivityKind::Memo)
        return AdoptCreatedResult(kind, memos_.QueryIdempotentCreate(operationId, resultId, text));
    if (kind == ProductivityKind::Todo)
        return AdoptCreatedResult(kind, todos_.QueryIdempotentCreate(operationId, resultId, text));
    ProductivityCreateResult result; result.outcome = LocalCreateOutcome::NotCreated; result.key.kind = kind;
    return result;
}

ProductivityResult ProductivityService::SaveReminderIfUnchanged(const ProductivityKey& key,
    std::wstring_view expectedText, std::uint64_t expectedDue, std::wstring_view text, std::uint64_t due,
    std::uint64_t expectedCreatedAt)
{
    ProductivityResult result{false, key};
    if (key.kind != ProductivityKind::Reminder || key.id.empty())
    {
        result.reminderFailure = ReminderOperationFailure::TargetUnavailable;
        result.message = L"原提醒已不在了，草稿保留着。请明确另存为新提醒，或放弃草稿。";
        return result;
    }
    if (expectedCreatedAt)
    {
        const auto current = Find(key);
        if (!current || current->createdAt != expectedCreatedAt)
        {
            result.reminderFailure = ReminderOperationFailure::TargetUnavailable;
            result.message = L"原提醒已不在了，草稿和原时间都保留着。请明确另存为新提醒，或放弃草稿。";
            return result;
        }
    }
    std::wstring body(text);
    for (auto& ch : body) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
    const auto saved = reminders_.UpdateDirectIfUnchanged(ReminderId(key.id), body, due, expectedText, expectedDue);
    result.success = saved.success; result.reminderFailure = saved.failure;
    result.message = saved.success ? L"好，到时我会叫你。"
        : saved.failure == ReminderOperationFailure::EditConflict ? L"原提醒已在别处修改，草稿和原时间都保留着。请选择处理编辑冲突。"
        : saved.failure == ReminderOperationFailure::TargetUnavailable ? L"原提醒已送达或取消，草稿和原时间都保留着。请选择处理编辑冲突。"
        : saved.failure == ReminderOperationFailure::PastTime ? L"这个时间已经过去了，改个时间吧。"
        : saved.failure == ReminderOperationFailure::ValidationFailed ? L"提醒内容需要 1–120 字，整理一下再交给我。"
        : L"这次没能保存，草稿和原时间都保留着，可以再试一次。";
    if (result.success) Record(ProductivityKind::Reminder, ProductEventAction::Saved);
    return result;
}

ProductivityResult ProductivityService::CancelReminderIfUnchanged(const ProductivityKey& key,
    std::wstring_view expectedText, std::uint64_t expectedDue)
{
    ProductivityResult result{false, key};
    const auto cancelled = key.kind == ProductivityKind::Reminder
        ? reminders_.CancelDirectIfUnchanged(ReminderId(key.id), expectedText, expectedDue) : ReminderOperationResult{};
    result.success = cancelled.success; result.reminderFailure = cancelled.failure;
    result.message = result.success ? L"好，这件事就不再叫你了。"
        : cancelled.failure == ReminderOperationFailure::EditConflict ? L"原提醒已在别处修改，这次没有取消。重新打开核对后再试。"
        : cancelled.failure == ReminderOperationFailure::TargetUnavailable ? L"原提醒已送达或取消，这次没有更改其他提醒。"
        : L"取消没能保存，原提醒仍然保留着。";
    if (result.success) Record(ProductivityKind::Reminder, ProductEventAction::Cancelled);
    return result;
}

ProductivityResult ProductivityService::Complete(const ProductivityKey& key, bool completed)
{
    const bool success = key.kind == ProductivityKind::Todo && todos_.SetCompleted(key.id, completed);
    if (success) Record(key.kind, completed ? ProductEventAction::Completed : ProductEventAction::Restored);
    return {success, key, success ? completed ? L"又完成一件，做得不错！" : L"放回待办了，我们慢慢来。" : todos_.Error()};
}

ProductivityResult ProductivityService::CopyToTodo(const ProductivityKey& key)
{
    const auto memo = Find(key);
    if (!memo || key.kind != ProductivityKind::Memo) return {false, key, L"这张便签已经变更，请重新打开。"};
    const auto result = CopyMemoToTodo(memos_, todos_, key.id, memo->text);
    if (result.success) Record(ProductivityKind::Todo, ProductEventAction::Copied);
    return {result.success, key, result.message};
}

ProductivityResult ProductivityService::Cancel(const ProductivityKey& key)
{
    const bool success = key.kind == ProductivityKind::Reminder && reminders_.CancelDirect(ReminderId(key.id)).success;
    if (success) Record(key.kind, ProductEventAction::Cancelled);
    return {success, key, success ? L"好，这件事就不再叫你了。" : L"取消没能保存，这条提醒仍然保留。"};
}
