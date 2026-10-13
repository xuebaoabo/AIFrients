#include "productivity/ProductivityDraftStore.h"

#include "memory/MemoryJson.h"
#include "reminder/ReminderSchedule.h"

#include <Windows.h>

#include <algorithm>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace
{
constexpr std::size_t MaximumDrafts = 100;
constexpr std::size_t MaximumSurfaceCharacters = 256;
constexpr std::size_t MaximumIdCharacters = 128;
// Match the native notebook/card editor capacity, including expanded CRLF.
constexpr std::size_t MaximumDraftCharacters = MaximumMemoCharacters * 2 + 1;
constexpr std::size_t MaximumClockCharacters = 128;
constexpr std::uintmax_t MaximumStoreBytes = 8 * 1024 * 1024;
constexpr int MaximumRelativeMinutes = 24 * 60;

bool ValidWideText(std::wstring_view text, std::size_t maximum) noexcept
{
    if (text.size() > maximum) return false;
    for (std::size_t index = 0; index < text.size(); ++index)
    {
        const auto character = static_cast<unsigned int>(text[index]);
        if (character == 0) return false;
        if (character >= 0xD800 && character <= 0xDBFF)
        {
            if (++index == text.size()) return false;
            const auto low = static_cast<unsigned int>(text[index]);
            if (low < 0xDC00 || low > 0xDFFF) return false;
        }
        else if (character >= 0xDC00 && character <= 0xDFFF) return false;
    }
    return true;
}

bool ValidSurface(std::wstring_view surface) noexcept
{
    if (surface.empty() || !ValidWideText(surface, MaximumSurfaceCharacters)) return false;
    if (surface == L"companion" || surface == L"memo-panel"
        || surface == L"todo-panel" || surface == L"reminder-panel") return true;
    return surface.starts_with(L"desktop:") && surface.size() > 10
        && surface[8] >= L'0' && surface[8] <= L'2' && surface[9] == L':'
        && ValidWideText(surface.substr(10), MaximumIdCharacters);
}

bool ValidFileTime(std::uint64_t value) noexcept
{
    if (value == 0) return true; // Absolute time need not be chosen in a draft.
    if (value > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) return false;
    const FILETIME fileTime{static_cast<DWORD>(value), static_cast<DWORD>(value >> 32)};
    SYSTEMTIME time{};
    return FileTimeToSystemTime(&fileTime, &time) != FALSE
        && time.wYear >= 1601 && time.wYear <= 9999;
}

bool ValidCalendarDate(int year, int month, int day) noexcept
{
    if (year == 0 && month == 0 && day == 0) return true;
    if (year < 1601 || year > 9999 || month < 1 || month > 12 || day < 1) return false;
    constexpr int days[]{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return day <= days[month - 1] + (month == 2 && leap ? 1 : 0);
}

bool ValidReminderId(std::wstring_view id) noexcept
{
    // Canonical positive decimal IDs exclude signs, whitespace and leading zeroes.
    if (id.empty() || id.front() < L'1' || id.front() > L'9') return false;
    constexpr auto maximum = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    std::uint64_t value = 0;
    for (const wchar_t character : id)
    {
        if (character < L'0' || character > L'9') return false;
        const auto digit = static_cast<std::uint64_t>(character - L'0');
        if (value > (maximum - digit) / 10) return false;
        value = value * 10 + digit;
    }
    return true;
}

bool ValidDraft(const ProductivityDraft& draft) noexcept
{
    const int kind = static_cast<int>(draft.key.kind);
    if (!ValidSurface(draft.surface) || kind < 0 || kind > 2
        || !ValidWideText(draft.key.id, MaximumIdCharacters)
        || !ValidWideText(draft.text, MaximumDraftCharacters)
        || !ValidWideText(draft.original, MaximumDraftCharacters)
        || !ValidWideText(draft.clockText, MaximumClockCharacters)
        || !ValidLocalAttachments(draft.attachments) || !ValidLocalAttachments(draft.originalAttachments)
        || !ValidCalendarDate(draft.calendarYear, draft.calendarMonth, draft.calendarDay)
        || !ValidFileTime(draft.due) || !ValidFileTime(draft.originalDue)
        || !ValidFileTime(draft.originalCreatedAt)
        || draft.minutes < 0 || draft.minutes > MaximumRelativeMinutes
        || draft.reminderChoice < static_cast<int>(ReminderTimeChoice::None)
        || draft.reminderChoice > static_cast<int>(ReminderTimeChoice::Tomorrow)) return false;
    if (draft.key.kind == ProductivityKind::Reminder && !draft.key.id.empty()
        && (!ValidReminderId(draft.key.id) || draft.originalCreatedAt == 0)) return false;
    if (draft.surface == L"memo-panel") return draft.key.kind == ProductivityKind::Memo;
    if (draft.surface == L"todo-panel") return draft.key.kind == ProductivityKind::Todo;
    if (draft.surface == L"reminder-panel") return draft.key.kind == ProductivityKind::Reminder;
    if (draft.surface.starts_with(L"desktop:"))
        return draft.surface[8] - L'0' == kind && std::wstring_view(draft.surface).substr(10) == draft.key.id;
    return true;
}

bool SameDrafts(const std::vector<ProductivityDraft>& left,
    const std::vector<ProductivityDraft>& right) noexcept
{
    if (left.size() != right.size()) return false;
    for (const auto& a : left)
    {
        const auto match = std::find_if(right.begin(), right.end(), [&a](const auto& draft)
            { return draft.surface == a.surface && draft.key.kind == a.key.kind; });
        if (match == right.end()) return false;
        const auto& b = *match;
        if (!(a.key == b.key) || a.text != b.text
            || a.original != b.original || a.due != b.due || a.originalDue != b.originalDue
            || a.originalCreatedAt != b.originalCreatedAt || a.minutes != b.minutes
            || a.reminderChoice != b.reminderChoice || a.clockText != b.clockText
            || a.calendarYear != b.calendarYear || a.calendarMonth != b.calendarMonth
            || a.calendarDay != b.calendarDay || a.attachments != b.attachments
            || a.originalAttachments != b.originalAttachments) return false;
    }
    return true;
}

bool ValidDrafts(const std::vector<ProductivityDraft>& drafts) noexcept
{
    if (drafts.size() > MaximumDrafts) return false;
    for (std::size_t index = 0; index < drafts.size(); ++index)
    {
        if (!ValidDraft(drafts[index])) return false;
        for (std::size_t previous = 0; previous < index; ++previous)
            if (drafts[previous].surface == drafts[index].surface
                && drafts[previous].key.kind == drafts[index].key.kind) return false;
    }
    return true;
}

std::int64_t Integer(const MemoryJson::Value& value, const char* name,
    std::int64_t minimum, std::int64_t maximum)
{
    const auto* member = value.FindMember(name);
    if (!member || member->type != MemoryJson::ValueType::Integer
        || member->integerValue < minimum || member->integerValue > maximum)
        throw std::runtime_error("Invalid productivity draft number");
    return member->integerValue;
}

std::wstring WideString(const MemoryJson::Value& value, const char* name,
    std::size_t maximum)
{
    const auto* member = value.FindMember(name);
    if (!member || member->type != MemoryJson::ValueType::String
        || member->stringValue.size() > maximum * 4)
        throw std::runtime_error("Invalid productivity draft string");
    auto result = MemoryJson::Utf8ToWide(member->stringValue);
    if (!ValidWideText(result, maximum))
        throw std::runtime_error("Invalid productivity draft Unicode");
    return result;
}

std::string ReadDocument(const std::filesystem::path& path, bool& exists)
{
    exists = false;
    if (path.empty()) throw std::runtime_error("Productivity draft path unavailable");
    std::error_code fileError;
    exists = std::filesystem::exists(path, fileError);
    if (fileError) throw std::system_error(fileError, "Productivity draft lookup failed");
    if (!exists)
    {
        return {};
    }
    const auto size = std::filesystem::file_size(path);
    if (size > MaximumStoreBytes) throw std::runtime_error("Productivity draft file too large");
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Productivity draft file unavailable");
    // Read only the bounded size, and reject files that changed while reading.
    std::string document(static_cast<std::size_t>(size), '\0');
    input.read(document.data(), static_cast<std::streamsize>(document.size()));
    if (input.gcount() != static_cast<std::streamsize>(document.size())
        || input.peek() != std::char_traits<char>::eof() || input.bad())
        throw std::runtime_error("Productivity draft read failed");
    return document;
}

std::vector<ProductivityDraft> LoadDrafts(const std::filesystem::path& path,
    std::string& document, bool& exists)
{
    document = ReadDocument(path, exists);
    if (!exists) return {};
    const auto root = MemoryJson::Parse(document);
    const auto* entries = root.FindMember("drafts");
    const auto version = Integer(root,"version",1,2);
    if (!root.HasExactlyMembers({"version", "drafts"})
        || !entries || entries->type != MemoryJson::ValueType::Array
        || entries->values.size() > MaximumDrafts)
        throw std::runtime_error("Unsupported productivity draft document");

    std::vector<ProductivityDraft> result;
    result.reserve(entries->values.size());
    for (const auto& entry : entries->values)
    {
        if (!(version == 2 ? entry.HasExactlyMembers({"surface","kind","id","text","original",
                "due","originalDue","originalCreatedAt","minutes","reminderChoice","clockText",
                "calendarYear","calendarMonth","calendarDay","attachments","originalAttachments"})
            : entry.HasExactlyMembers({"surface", "kind", "id", "text", "original",
                "due", "originalDue", "originalCreatedAt", "minutes", "reminderChoice",
                "clockText", "calendarYear", "calendarMonth", "calendarDay"})))
            throw std::runtime_error("Invalid productivity draft schema");
        ProductivityDraft draft;
        draft.surface = WideString(entry, "surface", MaximumSurfaceCharacters);
        draft.key.kind = static_cast<ProductivityKind>(Integer(entry, "kind", 0, 2));
        draft.key.id = WideString(entry, "id", MaximumIdCharacters);
        draft.text = WideString(entry, "text", MaximumDraftCharacters);
        draft.original = WideString(entry, "original", MaximumDraftCharacters);
        draft.due = static_cast<std::uint64_t>(Integer(entry, "due", 0, std::numeric_limits<std::int64_t>::max()));
        draft.originalDue = static_cast<std::uint64_t>(Integer(entry, "originalDue", 0, std::numeric_limits<std::int64_t>::max()));
        draft.originalCreatedAt = static_cast<std::uint64_t>(Integer(entry, "originalCreatedAt", 0, std::numeric_limits<std::int64_t>::max()));
        draft.minutes = static_cast<int>(Integer(entry, "minutes", 0, MaximumRelativeMinutes));
        draft.reminderChoice = static_cast<int>(Integer(entry, "reminderChoice",
            static_cast<int>(ReminderTimeChoice::None), static_cast<int>(ReminderTimeChoice::Tomorrow)));
        draft.clockText = WideString(entry, "clockText", MaximumClockCharacters);
        draft.calendarYear = static_cast<int>(Integer(entry, "calendarYear", 0, 9999));
        draft.calendarMonth = static_cast<int>(Integer(entry, "calendarMonth", 0, 12));
        draft.calendarDay = static_cast<int>(Integer(entry, "calendarDay", 0, 31));
        if (version == 2)
        {
            draft.attachments = ParseLocalAttachments(*entry.FindMember("attachments"));
            draft.originalAttachments = ParseLocalAttachments(*entry.FindMember("originalAttachments"));
        }
        result.push_back(std::move(draft));
    }
    if (!ValidDrafts(result)) throw std::runtime_error("Invalid or duplicate productivity draft");
    return result;
}

std::string SerializeDrafts(const std::vector<ProductivityDraft>& drafts)
{
    if (!ValidDrafts(drafts)) throw std::runtime_error("Invalid productivity draft cache");
    const bool withAttachments = std::any_of(drafts.begin(),drafts.end(),[](const auto& draft)
        { return !draft.attachments.empty() || !draft.originalAttachments.empty(); });
    std::string document = withAttachments ? "{\"version\":2,\"drafts\":[" : "{\"version\":1,\"drafts\":[";
    for (const auto& draft : drafts)
    {
        if (document.back() != '[') document += ',';
        document += "{\"surface\":";
        MemoryJson::AppendEscapedString(document, draft.surface);
        document += ",\"kind\":" + std::to_string(static_cast<int>(draft.key.kind)) + ",\"id\":";
        MemoryJson::AppendEscapedString(document, draft.key.id);
        document += ",\"text\":";
        MemoryJson::AppendEscapedString(document, draft.text);
        document += ",\"original\":";
        MemoryJson::AppendEscapedString(document, draft.original);
        document += ",\"due\":" + std::to_string(draft.due)
            + ",\"originalDue\":" + std::to_string(draft.originalDue)
            + ",\"originalCreatedAt\":" + std::to_string(draft.originalCreatedAt)
            + ",\"minutes\":" + std::to_string(draft.minutes)
            + ",\"reminderChoice\":" + std::to_string(draft.reminderChoice)
            + ",\"clockText\":";
        MemoryJson::AppendEscapedString(document, draft.clockText);
        document += ",\"calendarYear\":" + std::to_string(draft.calendarYear)
            + ",\"calendarMonth\":" + std::to_string(draft.calendarMonth)
            + ",\"calendarDay\":" + std::to_string(draft.calendarDay);
        if (withAttachments)
        {
            document += ",\"attachments\":"; AppendLocalAttachments(document,draft.attachments);
            document += ",\"originalAttachments\":"; AppendLocalAttachments(document,draft.originalAttachments);
        }
        document += '}';
    }
    document += "]}\n";
    if (document.size() > MaximumStoreBytes)
        throw std::runtime_error("Productivity draft document too large");
    return document;
}
}

void ProductivityDraftStore::Initialize(const std::filesystem::path& path) noexcept
{
    if (initialized_ || stopped_) return;
    initialized_ = true;
    try
    {
        path_ = path;
        std::string document;
        bool exists = false;
        auto loaded = LoadDrafts(path_, document, exists);
        drafts_.swap(loaded);
        baselineBytes_.swap(document);
        baselineExists_ = exists;
        writable_ = true;
        dirty_ = false;
    }
    catch (...)
    {
        // Missing files are handled by LoadDrafts; every other failure protects
        // the original file for this instance, including unknown format versions.
        writable_ = false;
    }
}

std::vector<ProductivityDraft> ProductivityDraftStore::GetSurface(std::wstring_view surface) const
{
    std::vector<ProductivityDraft> result;
    for (const auto& draft : drafts_)
        if (draft.surface == surface) result.push_back(draft);
    return result;
}

bool ProductivityDraftStore::UpdateSurface(std::wstring_view surface,
    const std::vector<ProductivityDraft>& drafts) noexcept
{
    if (stopped_ || !ValidSurface(surface)) return false;
    try
    {
        auto candidate = drafts_;
        std::erase_if(candidate, [surface](const auto& draft) { return draft.surface == surface; });
        if (drafts.size() > MaximumDrafts || candidate.size() > MaximumDrafts - drafts.size()) return false;
        for (const auto& draft : drafts)
        {
            if (!draft.surface.empty() && draft.surface != surface) return false;
            auto incoming = draft;
            incoming.surface = surface;
            candidate.push_back(std::move(incoming));
        }
        if (!ValidDrafts(candidate)) return false;
        if (SameDrafts(candidate, drafts_)) return Flush();
        // Commit the newest cache before attempting IO. Only Flush clears dirty.
        drafts_.swap(candidate);
        dirty_ = true;
        return Flush();
    }
    catch (...)
    {
        return false;
    }
}

bool ProductivityDraftStore::Flush() noexcept
{
    if (stopped_) return false;
    if (!dirty_) return true;
    if (!IsWritable()) return false;
    std::filesystem::path temporary;
    try
    {
        auto document = SerializeDrafts(drafts_);
        temporary = path_;
        temporary += L".tmp";
        if (!path_.parent_path().empty()) std::filesystem::create_directories(path_.parent_path());
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) throw std::runtime_error("Productivity draft temporary file unavailable");
        output.write(document.data(), static_cast<std::streamsize>(document.size()));
        output.flush();
        if (!output) throw std::runtime_error("Productivity draft write failed");
        output.close();
        if (!output) throw std::runtime_error("Productivity draft close failed");
        // Compare exact content and existence with the last accepted baseline.
        // An external edit is never adopted by this dirty instance.
        bool currentExists = false;
        const auto current = ReadDocument(path_, currentExists);
        if (currentExists != baselineExists_ || current != baselineBytes_)
            throw std::runtime_error("Productivity draft file changed externally");
        if (!MoveFileExW(temporary.c_str(), path_.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Productivity draft replace failed");
        // Do not allocate or invoke callbacks after the durable replacement.
        baselineBytes_.swap(document);
        baselineExists_ = true;
        dirty_ = false;
        return true;
    }
    catch (...)
    {
        if (!temporary.empty()) DeleteFileW(temporary.c_str());
        return false;
    }
}

void ProductivityDraftStore::StopAndClear() noexcept
{
    stopped_ = true;
    writable_ = false;
    drafts_.clear();
    baselineBytes_.clear();
    baselineExists_ = false;
    dirty_ = false;
}
