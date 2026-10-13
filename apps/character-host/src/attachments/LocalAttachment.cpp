#include "attachments/LocalAttachment.h"
#include <algorithm>
#include <cwctype>
#include <stdexcept>

bool LocalAttachmentFormat(std::wstring_view extension, LocalAttachmentKind& kind,
    std::uint64_t& limit) noexcept
{
    const auto oneOf = [extension](std::initializer_list<std::wstring_view> values)
    { return std::find(values.begin(), values.end(), extension) != values.end(); };
    if (oneOf({L".png",L".jpg",L".jpeg",L".bmp",L".gif",L".tif",L".tiff",L".webp"}))
    { kind = LocalAttachmentKind::Image; limit = 20ULL * 1024 * 1024; }
    else if (oneOf({L".pdf",L".txt",L".md",L".csv",L".rtf",L".docx",L".xlsx",L".pptx"}))
    { kind = LocalAttachmentKind::Document; limit = 20ULL * 1024 * 1024; }
    else if (oneOf({L".wav",L".mp3",L".m4a",L".aac",L".flac",L".ogg",L".wma"}))
    { kind = LocalAttachmentKind::Audio; limit = 100ULL * 1024 * 1024; }
    else if (oneOf({L".mp4",L".mov",L".avi",L".wmv",L".mkv",L".webm"}))
    { kind = LocalAttachmentKind::Video; limit = 256ULL * 1024 * 1024; }
    else return false;
    return true;
}

bool ValidLocalAttachment(const LocalAttachment& value) noexcept
{
    if (value.sha256.size() != 64 || value.name.empty() || value.name.size() > 255
        || !std::all_of(value.sha256.begin(), value.sha256.end(), [](char ch)
            { return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'); })) return false;
    for (const auto ch : value.name)
        if (ch < 32 || std::wstring_view(L"\\/:*?\"<>|").find(ch) != std::wstring_view::npos) return false;
    LocalAttachmentKind kind{}; std::uint64_t limit = 0;
    if (!LocalAttachmentFormat(value.extension, kind, limit) || value.kind != kind
        || !value.bytes || value.bytes > limit || value.name.size() <= value.extension.size()) return false;
    const auto suffix = std::wstring_view(value.name).substr(value.name.size() - value.extension.size());
    for (std::size_t i = 0; i < suffix.size(); ++i)
        if (std::towlower(suffix[i]) != value.extension[i]) return false;
    try { static_cast<void>(MemoryJson::WideToUtf8(value.name)); } catch (...) { return false; }
    return true;
}

bool ValidLocalAttachments(const std::vector<LocalAttachment>& values, std::size_t limit) noexcept
{
    if (values.size() > limit) return false;
    for (std::size_t i = 0; i < values.size(); ++i)
    {
        if (!ValidLocalAttachment(values[i])) return false;
        for (std::size_t j = 0; j < i; ++j)
            if (values[j].sha256 == values[i].sha256 && values[j].extension == values[i].extension) return false;
    }
    return true;
}

std::wstring LocalAttachmentKey(const LocalAttachment& value)
{ return MemoryJson::Utf8ToWide(value.sha256) + value.extension; }

const wchar_t* LocalAttachmentKindLabel(LocalAttachmentKind kind) noexcept
{
    switch (kind)
    {
    case LocalAttachmentKind::Image: return L"图片";
    case LocalAttachmentKind::Audio: return L"音频";
    case LocalAttachmentKind::Video: return L"视频";
    default: return L"文档";
    }
}

std::wstring LocalAttachmentDescription(const LocalAttachment& value)
{
    const auto unit = value.bytes >= 1024 * 1024 ? 1024 * 1024ULL : 1024ULL;
    const auto tenths = (value.bytes * 10 + unit / 2) / unit;
    return value.name + L" · " + LocalAttachmentKindLabel(value.kind) + L" · "
        + std::to_wstring(tenths / 10) + L"." + std::to_wstring(tenths % 10)
        + (unit == 1024 ? L" KiB" : L" MiB");
}

std::vector<LocalAttachment> ParseLocalAttachments(const MemoryJson::Value& value, std::size_t limit)
{
    if (value.type != MemoryJson::ValueType::Array || value.values.size() > limit)
        throw std::runtime_error("Invalid attachment list");
    std::vector<LocalAttachment> result;
    for (const auto& row : value.values)
    {
        const auto* sha = row.FindMember("sha256"); const auto* name = row.FindMember("name");
        const auto* extension = row.FindMember("extension"); const auto* bytes = row.FindMember("bytes");
        const auto* kind = row.FindMember("kind");
        if (!row.HasExactlyMembers({"sha256","name","extension","bytes","kind"})
            || !sha || sha->type != MemoryJson::ValueType::String
            || !name || name->type != MemoryJson::ValueType::String
            || !extension || extension->type != MemoryJson::ValueType::String
            || !bytes || bytes->type != MemoryJson::ValueType::Integer || bytes->integerValue <= 0
            || !kind || kind->type != MemoryJson::ValueType::Integer || kind->integerValue < 0 || kind->integerValue > 3)
            throw std::runtime_error("Invalid attachment metadata");
        result.push_back({sha->stringValue, MemoryJson::Utf8ToWide(name->stringValue),
            MemoryJson::Utf8ToWide(extension->stringValue), static_cast<std::uint64_t>(bytes->integerValue),
            static_cast<LocalAttachmentKind>(kind->integerValue)});
    }
    if (!ValidLocalAttachments(result, limit)) throw std::runtime_error("Invalid attachment references");
    return result;
}

void AppendLocalAttachments(std::string& document, const std::vector<LocalAttachment>& values, std::size_t limit)
{
    if (!ValidLocalAttachments(values, limit)) throw std::runtime_error("Invalid attachment references");
    document += '[';
    for (const auto& value : values)
    {
        if (document.back() != '[') document += ',';
        document += "{\"sha256\":"; MemoryJson::AppendEscapedString(document, value.sha256);
        document += ",\"name\":"; MemoryJson::AppendEscapedString(document, value.name);
        document += ",\"extension\":"; MemoryJson::AppendEscapedString(document, value.extension);
        document += ",\"bytes\":" + std::to_string(value.bytes);
        document += ",\"kind\":" + std::to_string(static_cast<int>(value.kind)) + '}';
    }
    document += ']';
}
