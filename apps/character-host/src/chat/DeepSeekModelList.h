#pragma once

#include "memory/MemoryJson.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Read only data[].id; other response metadata can also contain identifiers.
[[nodiscard]] inline std::vector<std::wstring> ParseDeepSeekModelList(std::string_view json)
{
    const auto root = MemoryJson::Parse(json);
    const auto* data = root.FindMember("data");
    if (!data || data->type != MemoryJson::ValueType::Array)
        throw std::runtime_error("DeepSeek model response does not contain a data array.");

    std::vector<std::wstring> models;
    for (const auto& item : data->values)
    {
        const auto* id = item.FindMember("id");
        if (!id || id->type != MemoryJson::ValueType::String
            || id->stringValue.empty() || id->stringValue.size() > 2048
            || std::any_of(id->stringValue.begin(), id->stringValue.end(),
                [](unsigned char ch) { return ch <= 0x20 || ch == 0x7f; }))
            throw std::runtime_error("DeepSeek model response contains an invalid model id.");
        models.push_back(MemoryJson::Utf8ToWide(id->stringValue));
    }
    std::sort(models.begin(), models.end());
    models.erase(std::unique(models.begin(), models.end()), models.end());
    return models;
}
