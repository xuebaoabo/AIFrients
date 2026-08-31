#include "reminder/ReminderService.h"

#include "memory/MemoryJson.h"
#include "platform/windows/DesktopPresentationDebugLog.h"
#include "reminder/ReminderStore.h"

#include <Windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace
{
constexpr int MaximumExtractorTokens = 128;
constexpr std::int64_t MaximumRelativeMinutes = 10080;
constexpr std::uint64_t FileTimeTicksPerMinute = 60ULL * 10000000ULL;
constexpr std::uint64_t FileTimeTicksPerDay = 24ULL * 60ULL * FileTimeTicksPerMinute;
constexpr std::uint64_t LateReminderGraceTicks = FileTimeTicksPerDay;
constexpr std::uint64_t MaximumStoredId =
    static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());

constexpr wchar_t ExtractorInstruction[] = LR"([One-shot reminder intent extractor]
Return exactly one JSON object and no other text. Every field is required and no unknown field is allowed:
{"action":"create|cancel_latest|cancel_all|none","text":"","timeKind":"relative_minutes|today_clock|tomorrow_clock|tomorrow_daypart|none","minutes":0,"hour":-1,"minute":-1,"daypart":"morning|afternoon|evening|none"}

Supported create times only:
- explicit relative minutes, including 半小时 as 30 minutes;
- explicit relative hours, converted to relative_minutes;
- today with an explicit clock time;
- tomorrow with an explicit clock time;
- tomorrow morning/afternoon/evening without an explicit clock, as tomorrow_daypart.
If a daypart also has an explicit hour, use today_clock or tomorrow_clock to match
the day the user actually specified, and normalize the hour to 24-hour time.
Do not calculate UTC or calendar dates.

For create, text is only the thing the user wants to be reminded about. Remove reminder wording and the time phrase. Never include passwords, API keys, access tokens, private keys, OTP codes, full bank-card numbers, or other credentials.
For relative_minutes: minutes > 0, hour=-1, minute=-1, daypart=none.
For today_clock or tomorrow_clock: minutes=0, hour=0..23, minute=0..59, daypart=none.
For tomorrow_daypart: minutes=0, hour=-1, minute=-1, daypart is morning/afternoon/evening.
For cancel_latest, cancel_all, or none: text="", timeKind=none, minutes=0, hour=-1, minute=-1, daypart=none.
Use cancel_latest only for cancelling the latest/just-created reminder. Use cancel_all only for cancelling all reminders.
Recurring, vague times such as 过会/以后/有空, next week/month-end, snooze, edit, list, and cancellation by reminder content are unsupported and must return action=none.)";

enum class ReminderAction
{
    Create,
    CancelLatest,
    CancelAll,
    None
};

enum class ReminderTimeKind
{
    RelativeMinutes,
    TodayClock,
    TomorrowClock,
    TomorrowDaypart,
    None
};

enum class ReminderDaypart
{
    Morning,
    Afternoon,
    Evening,
    None
};

struct ReminderIntent final
{
    ReminderAction action = ReminderAction::None;
    std::wstring text;
    ReminderTimeKind timeKind = ReminderTimeKind::None;
    std::int64_t minutes = 0;
    std::int64_t hour = -1;
    std::int64_t minute = -1;
    ReminderDaypart daypart = ReminderDaypart::None;
};

void LogId(std::wstring_view operation, std::uint64_t id) noexcept
{
    std::wostringstream message;
    message << L"Reminder " << operation << L": id=" << id << L".";
    DesktopPresentationDebugLog::Write(message.str());
}

std::string ReadStringMember(
    const MemoryJson::Value& root,
    std::string_view name)
{
    const MemoryJson::Value* value = root.FindMember(name);
    if (value == nullptr || value->type != MemoryJson::ValueType::String)
    {
        throw std::runtime_error("reminder intent string field is invalid");
    }
    return value->stringValue;
}

std::int64_t ReadIntegerMember(
    const MemoryJson::Value& root,
    std::string_view name)
{
    const MemoryJson::Value* value = root.FindMember(name);
    if (value == nullptr || value->type != MemoryJson::ValueType::Integer)
    {
        throw std::runtime_error("reminder intent integer field is invalid");
    }
    return value->integerValue;
}

ReminderAction ParseAction(std::string_view value)
{
    if (value == "create") return ReminderAction::Create;
    if (value == "cancel_latest") return ReminderAction::CancelLatest;
    if (value == "cancel_all") return ReminderAction::CancelAll;
    if (value == "none") return ReminderAction::None;
    throw std::runtime_error("reminder intent action is invalid");
}

ReminderTimeKind ParseTimeKind(std::string_view value)
{
    if (value == "relative_minutes") return ReminderTimeKind::RelativeMinutes;
    if (value == "today_clock") return ReminderTimeKind::TodayClock;
    if (value == "tomorrow_clock") return ReminderTimeKind::TomorrowClock;
    if (value == "tomorrow_daypart") return ReminderTimeKind::TomorrowDaypart;
    if (value == "none") return ReminderTimeKind::None;
    throw std::runtime_error("reminder intent time kind is invalid");
}

ReminderDaypart ParseDaypart(std::string_view value)
{
    if (value == "morning") return ReminderDaypart::Morning;
    if (value == "afternoon") return ReminderDaypart::Afternoon;
    if (value == "evening") return ReminderDaypart::Evening;
    if (value == "none") return ReminderDaypart::None;
    throw std::runtime_error("reminder intent daypart is invalid");
}

ReminderIntent ParseIntent(std::wstring_view response)
{
    const MemoryJson::Value root = MemoryJson::Parse(
        MemoryJson::WideToUtf8(response));
    if (!root.HasExactlyMembers(
            {"action", "text", "timeKind", "minutes", "hour", "minute", "daypart"}))
    {
        throw std::runtime_error("reminder intent schema is invalid");
    }

    ReminderIntent intent;
    intent.action = ParseAction(ReadStringMember(root, "action"));
    intent.text = TrimReminderText(
        MemoryJson::Utf8ToWide(ReadStringMember(root, "text")));
    intent.timeKind = ParseTimeKind(ReadStringMember(root, "timeKind"));
    intent.minutes = ReadIntegerMember(root, "minutes");
    intent.hour = ReadIntegerMember(root, "hour");
    intent.minute = ReadIntegerMember(root, "minute");
    intent.daypart = ParseDaypart(ReadStringMember(root, "daypart"));

    if (intent.action != ReminderAction::Create)
    {
        if (!intent.text.empty()
            || intent.timeKind != ReminderTimeKind::None
            || intent.minutes != 0 || intent.hour != -1 || intent.minute != -1
            || intent.daypart != ReminderDaypart::None)
        {
            throw std::runtime_error("non-create reminder intent fields are inconsistent");
        }
        return intent;
    }
    if (!IsSafeReminderText(intent.text))
    {
        throw std::runtime_error("reminder text is unsafe or invalid");
    }
    switch (intent.timeKind)
    {
    case ReminderTimeKind::RelativeMinutes:
        if (intent.minutes < 1 || intent.minutes > MaximumRelativeMinutes
            || intent.hour != -1 || intent.minute != -1
            || intent.daypart != ReminderDaypart::None)
        {
            throw std::runtime_error("relative reminder fields are invalid");
        }
        break;
    case ReminderTimeKind::TodayClock:
    case ReminderTimeKind::TomorrowClock:
        if (intent.minutes != 0 || intent.hour < 0 || intent.hour > 23
            || intent.minute < 0 || intent.minute > 59
            || intent.daypart != ReminderDaypart::None)
        {
            throw std::runtime_error("clock reminder fields are invalid");
        }
        break;
    case ReminderTimeKind::TomorrowDaypart:
        if (intent.minutes != 0 || intent.hour != -1 || intent.minute != -1
            || intent.daypart == ReminderDaypart::None)
        {
            throw std::runtime_error("daypart reminder fields are invalid");
        }
        break;
    case ReminderTimeKind::None:
        throw std::runtime_error("create reminder requires a supported time");
    }
    return intent;
}

std::uint64_t FileTimeValue(const FILETIME& fileTime) noexcept
{
    ULARGE_INTEGER value{};
    value.LowPart = fileTime.dwLowDateTime;
    value.HighPart = fileTime.dwHighDateTime;
    return value.QuadPart;
}

FILETIME ToFileTime(std::uint64_t value) noexcept
{
    ULARGE_INTEGER integer{};
    integer.QuadPart = value;
    return FILETIME{integer.LowPart, integer.HighPart};
}

bool AddOneCalendarDay(SYSTEMTIME& localTime) noexcept
{
    SYSTEMTIME calendar = localTime;
    calendar.wHour = 12;
    calendar.wMinute = 0;
    calendar.wSecond = 0;
    calendar.wMilliseconds = 0;
    FILETIME fileTime{};
    if (!SystemTimeToFileTime(&calendar, &fileTime))
    {
        return false;
    }
    const std::uint64_t value = FileTimeValue(fileTime);
    if (value > std::numeric_limits<std::uint64_t>::max() - FileTimeTicksPerDay)
    {
        return false;
    }
    const FILETIME tomorrow = ToFileTime(value + FileTimeTicksPerDay);
    SYSTEMTIME tomorrowCalendar{};
    if (!FileTimeToSystemTime(&tomorrow, &tomorrowCalendar))
    {
        return false;
    }
    localTime.wYear = tomorrowCalendar.wYear;
    localTime.wMonth = tomorrowCalendar.wMonth;
    localTime.wDay = tomorrowCalendar.wDay;
    localTime.wDayOfWeek = tomorrowCalendar.wDayOfWeek;
    return true;
}

bool LocalSystemTimeToUtcFileTime(
    const SYSTEMTIME& localTime,
    std::uint64_t& dueAtFileTime) noexcept
{
    DYNAMIC_TIME_ZONE_INFORMATION timeZone{};
    if (GetDynamicTimeZoneInformation(&timeZone) == TIME_ZONE_ID_INVALID)
    {
        return false;
    }
    SYSTEMTIME utcTime{};
    if (!TzSpecificLocalTimeToSystemTimeEx(&timeZone, &localTime, &utcTime))
    {
        return false;
    }
    FILETIME utcFileTime{};
    if (!SystemTimeToFileTime(&utcTime, &utcFileTime))
    {
        return false;
    }
    dueAtFileTime = FileTimeValue(utcFileTime);
    return dueAtFileTime != 0;
}

std::wstring FormatLocalTime(std::uint64_t utcFileTimeValue)
{
    const FILETIME utcFileTime = ToFileTime(utcFileTimeValue);
    SYSTEMTIME utcTime{};
    if (!FileTimeToSystemTime(&utcFileTime, &utcTime))
    {
        throw std::runtime_error("reminder UTC time could not be formatted locally");
    }
    DYNAMIC_TIME_ZONE_INFORMATION timeZone{};
    if (GetDynamicTimeZoneInformation(&timeZone) == TIME_ZONE_ID_INVALID)
    {
        throw std::runtime_error("Windows time zone is unavailable");
    }
    SYSTEMTIME localTime{};
    if (!SystemTimeToTzSpecificLocalTimeEx(&timeZone, &utcTime, &localTime))
    {
        throw std::runtime_error("reminder UTC to local conversion failed");
    }
    wchar_t result[17]{};
    const int length = swprintf_s(
        result,
        L"%04u-%02u-%02u %02u:%02u",
        static_cast<unsigned int>(localTime.wYear),
        static_cast<unsigned int>(localTime.wMonth),
        static_cast<unsigned int>(localTime.wDay),
        static_cast<unsigned int>(localTime.wHour),
        static_cast<unsigned int>(localTime.wMinute));
    if (length != 16)
    {
        throw std::runtime_error("reminder local time formatting failed");
    }
    return std::wstring(result, 16);
}

bool CalculateDueAt(
    const ReminderIntent& intent,
    std::uint64_t nowFileTime,
    std::uint64_t& dueAtFileTime) noexcept
{
    if (intent.timeKind == ReminderTimeKind::RelativeMinutes)
    {
        const std::uint64_t minutes = static_cast<std::uint64_t>(intent.minutes);
        if (minutes > (std::numeric_limits<std::uint64_t>::max() - nowFileTime)
                / FileTimeTicksPerMinute)
        {
            return false;
        }
        dueAtFileTime = nowFileTime + minutes * FileTimeTicksPerMinute;
        return dueAtFileTime > nowFileTime;
    }

    SYSTEMTIME localTarget{};
    GetLocalTime(&localTarget);
    if ((intent.timeKind == ReminderTimeKind::TomorrowClock
         || intent.timeKind == ReminderTimeKind::TomorrowDaypart)
        && !AddOneCalendarDay(localTarget))
    {
        return false;
    }
    if (intent.timeKind == ReminderTimeKind::TomorrowDaypart)
    {
        localTarget.wHour = intent.daypart == ReminderDaypart::Morning
            ? 9
            : (intent.daypart == ReminderDaypart::Afternoon ? 15 : 19);
        localTarget.wMinute = 0;
    }
    else
    {
        localTarget.wHour = static_cast<WORD>(intent.hour);
        localTarget.wMinute = static_cast<WORD>(intent.minute);
    }
    localTarget.wSecond = 0;
    localTarget.wMilliseconds = 0;
    return LocalSystemTimeToUtcFileTime(localTarget, dueAtFileTime)
        && dueAtFileTime > nowFileTime;
}

std::wstring ExtractionFailureContext()
{
    return LR"([本地提醒操作结果]
没有创建或取消提醒。
原因：提醒意图解析失败或本地提醒服务不可用。
请明确告诉用户提醒没有成功，并请用户提供明确的分钟/小时或今天/明天时间；不要承诺已经创建提醒。)";
}

std::wstring UnsupportedContext()
{
    return LR"([本地提醒操作结果]
没有创建或取消提醒。
原因：时间不明确、表达暂不支持，或不是受支持的一次性提醒操作。
请自然说明第一版需要明确的分钟/小时、今天/明天具体时间，或明天早上/下午/晚上；不要承诺已经创建提醒。)";
}
}

void ReminderService::SetStorePath(std::filesystem::path path)
{
    const std::scoped_lock mutationLock(mutationMutex_);
    const std::scoped_lock remindersLock(remindersMutex_);
    storePath_ = std::move(path);
}

void ReminderService::Load() noexcept
{
    try
    {
        const std::scoped_lock mutationLock(mutationMutex_);
        const std::vector<ReminderItem> loaded = ReminderStore::Load(storePath_);
        std::uint64_t maximumId = 0;
        for (const ReminderItem& item : loaded)
        {
            maximumId = std::max(maximumId, item.id);
        }
        const std::scoped_lock remindersLock(remindersMutex_);
        reminders_ = loaded;
        nextId_ = maximumId < MaximumStoredId ? maximumId + 1 : 0;

        std::wostringstream message;
        message << L"Reminder store loaded: " << reminders_.size() << L" pending.";
        DesktopPresentationDebugLog::Write(message.str());
    }
    catch (...)
    {
        const std::scoped_lock remindersLock(remindersMutex_);
        reminders_.clear();
        nextId_ = 1;
        DesktopPresentationDebugLog::Write(
            L"Reminder service load failed; using an empty pending list.");
    }
}

bool ReminderService::IsCandidate(std::wstring_view userMessage) noexcept
{
    return userMessage.find(L"提醒") != std::wstring_view::npos
        || userMessage.find(L"到时候叫我") != std::wstring_view::npos;
}

std::wstring ReminderService::ProcessCandidate(
    const std::wstring& userMessage,
    const ChatRequestOptions& requestOptions) noexcept
{
    try
    {
        const ChatClient chatClient(requestOptions);
        const ChatResponse response = chatClient.CompleteAuxiliary(
            ExtractorInstruction,
            std::wstring(L"用户原话：\n") + userMessage,
            AuxiliaryCompletionOptions{true, MaximumExtractorTokens});
        const ReminderIntent intent = ParseIntent(response.content);
        if (intent.action == ReminderAction::None)
        {
            return UnsupportedContext();
        }

        const std::scoped_lock mutationLock(mutationMutex_);
        std::vector<ReminderItem> updated;
        std::uint64_t candidateNextId = 0;
        {
            const std::scoped_lock remindersLock(remindersMutex_);
            updated = reminders_;
            candidateNextId = nextId_;
        }

        if (intent.action == ReminderAction::CancelLatest)
        {
            if (updated.empty())
            {
                return LR"([本地提醒操作结果]
没有可取消的待处理提醒。
请自然告诉用户目前没有可取消的提醒。)";
            }
            const auto latest = std::max_element(
                updated.begin(),
                updated.end(),
                [](const ReminderItem& left, const ReminderItem& right)
                {
                    return left.id < right.id;
                });
            const std::uint64_t cancelledId = latest->id;
            updated.erase(latest);
            if (!ReminderStore::Save(storePath_, updated))
            {
                return ExtractionFailureContext();
            }
            {
                const std::scoped_lock remindersLock(remindersMutex_);
                reminders_ = std::move(updated);
            }
            LogId(L"cancelled", cancelledId);
            return LR"([本地提醒操作结果]
已取消最近一个待处理提醒。
请自然确认取消成功，不要声称取消了其他提醒。)";
        }

        if (intent.action == ReminderAction::CancelAll)
        {
            const std::size_t cancelledCount = updated.size();
            if (!ReminderStore::Save(storePath_, {}))
            {
                return ExtractionFailureContext();
            }
            {
                const std::scoped_lock remindersLock(remindersMutex_);
                reminders_.clear();
            }
            std::wostringstream log;
            log << L"All reminders cancelled: count=" << cancelledCount << L".";
            DesktopPresentationDebugLog::Write(log.str());
            std::wostringstream context;
            context << L"[本地提醒操作结果]\n已取消全部 " << cancelledCount
                    << L" 个待处理提醒。\n请自然确认实际取消数量。";
            return context.str();
        }

        if (updated.size() >= MaximumPendingReminders)
        {
            return LR"([本地提醒操作结果]
提醒未创建：待处理提醒数量已达到上限（32 条）。
请自然告诉用户需要先取消一些提醒，不要承诺已经创建。)";
        }
        if (candidateNextId == 0 || candidateNextId > MaximumStoredId)
        {
            return LR"([本地提醒操作结果]
提醒未创建：提醒 ID 已达到安全上限。
请明确告诉用户创建失败。)";
        }

        const std::uint64_t createdAt = GetCurrentReminderUtcFileTime();
        std::uint64_t dueAt = 0;
        if (createdAt == 0 || !CalculateDueAt(intent, createdAt, dueAt))
        {
            return LR"([本地提醒操作结果]
提醒未创建：指定时间无效或已经过去。
请让用户重新提供一个未来的明确时间，不要把今天的过去时间滚到明天。)";
        }
        const std::wstring localDueAt = FormatLocalTime(dueAt);
        updated.push_back(ReminderItem{
            candidateNextId,
            intent.text,
            dueAt,
            createdAt});
        if (!ReminderStore::Save(storePath_, updated))
        {
            return ExtractionFailureContext();
        }
        {
            const std::scoped_lock remindersLock(remindersMutex_);
            reminders_ = std::move(updated);
            nextId_ = candidateNextId < MaximumStoredId
                ? candidateNextId + 1
                : 0;
        }
        LogId(L"created", candidateNextId);

        std::wostringstream context;
        context << L"[本地提醒操作结果]\n已成功创建一次性提醒。\n内容："
                << intent.text << L"\n本地触发时间：" << localDueAt
                << L"\n请自然确认这条提醒已真实创建，不要声称创建了其他提醒。";
        return context.str();
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(L"Reminder extraction invalid.");
        return ExtractionFailureContext();
    }
}

std::optional<ReminderItem> ReminderService::GetDueCandidate(
    std::uint64_t nowFileTime) noexcept
{
    try
    {
        if (nowFileTime == 0)
        {
            return std::nullopt;
        }
        const std::scoped_lock mutationLock(mutationMutex_);
        std::vector<ReminderItem> updated;
        {
            const std::scoped_lock remindersLock(remindersMutex_);
            updated = reminders_;
        }

        bool removedExpired = false;
        for (auto iterator = updated.begin(); iterator != updated.end();)
        {
            if (nowFileTime > iterator->dueAtFileTime
                && nowFileTime - iterator->dueAtFileTime > LateReminderGraceTicks)
            {
                LogId(L"expired", iterator->id);
                iterator = updated.erase(iterator);
                removedExpired = true;
            }
            else
            {
                ++iterator;
            }
        }
        if (removedExpired)
        {
            static_cast<void>(ReminderStore::Save(storePath_, updated));
            const std::scoped_lock remindersLock(remindersMutex_);
            reminders_ = updated;
        }

        const auto due = std::min_element(
            updated.begin(),
            updated.end(),
            [](const ReminderItem& left, const ReminderItem& right)
            {
                if (left.dueAtFileTime != right.dueAtFileTime)
                {
                    return left.dueAtFileTime < right.dueAtFileTime;
                }
                return left.id < right.id;
            });
        if (due == updated.end() || due->dueAtFileTime > nowFileTime)
        {
            return std::nullopt;
        }
        return *due;
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(L"Reminder due check failed.");
        return std::nullopt;
    }
}

bool ReminderService::MarkDelivered(std::uint64_t id) noexcept
{
    try
    {
        const std::scoped_lock mutationLock(mutationMutex_);
        std::vector<ReminderItem> updated;
        {
            const std::scoped_lock remindersLock(remindersMutex_);
            updated = reminders_;
        }
        const auto delivered = std::find_if(
            updated.begin(),
            updated.end(),
            [id](const ReminderItem& item)
            {
                return item.id == id;
            });
        if (delivered == updated.end())
        {
            return false;
        }
        updated.erase(delivered);
        static_cast<void>(ReminderStore::Save(storePath_, updated));
        {
            const std::scoped_lock remindersLock(remindersMutex_);
            reminders_ = std::move(updated);
        }
        LogId(L"delivered", id);
        return true;
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(L"Reminder delivery state update failed.");
        return false;
    }
}
