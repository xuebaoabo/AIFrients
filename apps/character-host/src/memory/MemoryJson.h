#pragma once

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace MemoryJson
{
enum class ValueType
{
    Null,
    Boolean,
    Integer,
    String,
    Array,
    Object
};

struct Value final
{
    ValueType type = ValueType::Null;
    bool booleanValue = false;
    std::int64_t integerValue = 0;
    std::string stringValue;
    std::vector<Value> values;
    std::vector<std::string> memberNames;

    [[nodiscard]] const Value* FindMember(std::string_view name) const noexcept;
    [[nodiscard]] bool HasExactlyMembers(
        std::initializer_list<std::string_view> names) const noexcept;
};

[[nodiscard]] Value Parse(std::string_view json);
[[nodiscard]] std::wstring Utf8ToWide(std::string_view text);
[[nodiscard]] std::string WideToUtf8(std::wstring_view text);
void AppendEscapedString(std::string& json, std::string_view utf8Text);
void AppendEscapedString(std::string& json, std::wstring_view wideText);
}
