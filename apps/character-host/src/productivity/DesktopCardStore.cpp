#include "productivity/DesktopCardStore.h"
#include "memory/MemoryJson.h"
#include <Windows.h>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <algorithm>

namespace
{
std::int64_t Integer(const MemoryJson::Value& row, const char* field, std::int64_t low, std::int64_t high)
{
    const auto* value = row.FindMember(field);
    if (!value || value->type != MemoryJson::ValueType::Integer || value->integerValue < low || value->integerValue > high)
        throw std::runtime_error("Invalid desktop card placement");
    return value->integerValue;
}
}

std::vector<DesktopCardPlacement> DesktopCardStore::Load(const std::filesystem::path& path)
{
    if (path.empty()) throw std::runtime_error("Desktop card path unavailable");
    if (!std::filesystem::exists(path)) return {};
    if (std::filesystem::file_size(path) > 65536) throw std::runtime_error("Desktop card file too large");
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Desktop card file unavailable");
    std::ostringstream content; content << input.rdbuf();
    if (input.bad()) throw std::runtime_error("Desktop card read failed");
    const auto root = MemoryJson::Parse(content.str());
    const auto* rows = root.FindMember("cards");
    const auto version = Integer(root, "version", 1, 2);
    if (!root.HasExactlyMembers({"version", "cards"})
        || !rows || rows->type != MemoryJson::ValueType::Array || rows->values.size() > MaximumCards)
        throw std::runtime_error("Unsupported desktop card document");
    std::vector<DesktopCardPlacement> result;
    for (const auto& row : rows->values)
    {
        const auto* id = row.FindMember("id"); const auto* compact = row.FindMember("compact");
        if (!(version == 1 ? row.HasExactlyMembers({"kind", "id", "x", "y", "dpi", "compact"})
            : row.HasExactlyMembers({"kind", "id", "x", "y", "dpi", "compact", "width", "height", "topmost"})) || !id || id->type != MemoryJson::ValueType::String
            || id->stringValue.empty() || id->stringValue.size() > 64 || !compact || compact->type != MemoryJson::ValueType::Boolean)
            throw std::runtime_error("Invalid desktop card record");
        DesktopCardPlacement placement{{static_cast<ProductivityKind>(Integer(row, "kind", 0, 2)), MemoryJson::Utf8ToWide(id->stringValue)},
            static_cast<int>(Integer(row, "x", -1000000, 1000000)), static_cast<int>(Integer(row, "y", -1000000, 1000000)),
            static_cast<unsigned>(Integer(row, "dpi", 48, 768)), compact->booleanValue};
        if (version == 2)
        {
            placement.width = static_cast<int>(Integer(row, "width", 280, 4096));
            placement.height = static_cast<int>(Integer(row, "height", 248, 4096));
            const auto* topmost = row.FindMember("topmost");
            if (!topmost || topmost->type != MemoryJson::ValueType::Boolean)
                throw std::runtime_error("Invalid desktop topmost choice");
            placement.topmost = topmost->booleanValue;
        }
        for (const auto& previous : result) if (previous.key == placement.key) throw std::runtime_error("Duplicate desktop card");
        result.push_back(std::move(placement));
    }
    return result;
}

bool DesktopCardStore::Save(const std::filesystem::path& path, const std::vector<DesktopCardPlacement>& cards) noexcept
{
    std::filesystem::path temporary;
    try
    {
        if (path.empty() || cards.size() > MaximumCards) return false;
        temporary = path; temporary += L".tmp";
        std::string json = "{\"version\":2,\"cards\":[";
        for (const auto& card : cards)
        {
            for (const auto& previous : cards)
            {
                if (&previous == &card) break;
                if (previous.key == card.key) return false;
            }
            if (card.key.id.empty() || card.key.id.size() > 64 || static_cast<int>(card.key.kind) < 0 || static_cast<int>(card.key.kind) > 2
                || card.x < -1000000 || card.x > 1000000 || card.y < -1000000 || card.y > 1000000 || card.dpi < 48 || card.dpi > 768 || card.width < 280 || card.width > 4096 || card.height < 248 || card.height > 4096) return false;
            if (json.back() != '[') json += ',';
            json += "{\"kind\":" + std::to_string(static_cast<int>(card.key.kind)) + ",\"id\":";
            MemoryJson::AppendEscapedString(json, card.key.id);
            json += ",\"x\":" + std::to_string(card.x) + ",\"y\":" + std::to_string(card.y) + ",\"dpi\":" + std::to_string(card.dpi)
                + ",\"compact\":" + (card.compact ? "true" : "false");
            json += ",\"width\":" + std::to_string(card.width) + ",\"height\":" + std::to_string(card.height)
                + ",\"topmost\":" + (card.topmost ? "true" : "false");
            json += '}';
        }
        json += "]}\n";
        std::filesystem::create_directories(path.parent_path());
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output.write(json.data(), static_cast<std::streamsize>(json.size())); output.flush();
        if (!output) throw std::runtime_error("Desktop card write failed");
        output.close();
        if (!output || !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Desktop card replace failed");
        return true;
    }
    catch (...) { DeleteFileW(temporary.c_str()); return false; }
}
