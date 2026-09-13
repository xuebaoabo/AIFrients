#include "tts/TtsModelRegistry.h"
#include "memory/MemoryJson.h"

#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>

namespace
{
constexpr std::uintmax_t MaximumConfigBytes = 4U * 1024U * 1024U;
constexpr std::uintmax_t MaximumWeightHeaderBytes = 16U * 1024U * 1024U;

void InvalidFile(const std::filesystem::path& path)
{
    throw std::runtime_error("模型文件缺失、不可读取、下载不完整或格式不支持，请重新下载完整目录："
        + MemoryJson::WideToUtf8(path.wstring()));
}

std::string ReadMetadata(const std::filesystem::path& path, bool json = true)
{
    if (!std::filesystem::is_regular_file(path)) InvalidFile(path);
    const auto size = std::filesystem::file_size(path);
    // vocab.json is larger than configuration files, but still bounded metadata.
    if (size == 0 || size > MaximumWeightHeaderBytes) InvalidFile(path);
    std::ifstream input(path, std::ios::binary);
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!input.read(text.data(), static_cast<std::streamsize>(size))) InvalidFile(path);
    const auto first = text.find_first_not_of(" \r\n\t");
    if (text.find("version https://git-lfs.github.com/spec/") != std::string::npos
        || (json && (first == std::string::npos || text[first] != '{'))
        || text.find("\"auto_map\"") != std::string::npos) InvalidFile(path);
    return text;
}

void CheckWeight(const std::filesystem::path& path)
{
    if (!std::filesystem::is_regular_file(path)) InvalidFile(path);
    const auto fileSize = std::filesystem::file_size(path);
    std::ifstream input(path, std::ios::binary);
    unsigned char prefix[8]{};
    if (!input.read(reinterpret_cast<char*>(prefix), 8)) InvalidFile(path);
    std::uint64_t headerSize = 0;
    for (int index = 0; index < 8; ++index)
        headerSize |= static_cast<std::uint64_t>(prefix[index]) << (8 * index);
    if (headerSize < 2 || headerSize > MaximumWeightHeaderBytes
        || fileSize <= 8 + headerSize) InvalidFile(path);
    std::string header(static_cast<std::size_t>(headerSize), '\0');
    if (!input.read(header.data(), static_cast<std::streamsize>(headerSize))) InvalidFile(path);
    const auto metadata = MemoryJson::Parse(header);
    if (metadata.type != MemoryJson::ValueType::Object) InvalidFile(path);
    std::uint64_t lastOffset = 0;
    for (std::size_t index = 0; index < metadata.memberNames.size(); ++index)
    {
        if (metadata.memberNames[index] == "__metadata__") continue;
        const auto* offsets = metadata.values[index].FindMember("data_offsets");
        if (!offsets || offsets->type != MemoryJson::ValueType::Array || offsets->values.size() != 2)
            InvalidFile(path);
        const auto& begin = offsets->values[0];
        const auto& end = offsets->values[1];
        if (begin.type != MemoryJson::ValueType::Integer || end.type != MemoryJson::ValueType::Integer
            || begin.integerValue < 0 || end.integerValue < begin.integerValue
            || static_cast<std::uint64_t>(end.integerValue) > fileSize - 8 - headerSize) InvalidFile(path);
        lastOffset = std::max(lastOffset, static_cast<std::uint64_t>(end.integerValue));
    }
    if (lastOffset == 0 || lastOffset != fileSize - 8 - headerSize) InvalidFile(path);
}

void CheckWeights(const std::filesystem::path& directory)
{
    const auto indexPath = directory / L"model.safetensors.index.json";
    if (!std::filesystem::exists(indexPath))
    {
        CheckWeight(directory / L"model.safetensors");
        return;
    }
    const auto index = MemoryJson::Parse(ReadMetadata(indexPath));
    const auto* map = index.FindMember("weight_map");
    if (!map || map->type != MemoryJson::ValueType::Object || map->values.empty()) InvalidFile(indexPath);
    std::set<std::wstring> shards;
    for (const auto& value : map->values)
    {
        if (value.type != MemoryJson::ValueType::String) InvalidFile(indexPath);
        const auto name = MemoryJson::Utf8ToWide(value.stringValue);
        const std::filesystem::path shard(name);
        // HF shard names are direct children; reject traversal, ADS and remote paths.
        if (name.empty() || name.find_first_of(L"\\/:\0", 0, 4) != std::wstring::npos
            || shard.has_parent_path() || shard.extension() != L".safetensors") InvalidFile(indexPath);
        shards.insert(name);
        if (shards.size() > 1024) InvalidFile(indexPath);
    }
    for (const auto& shard : shards) CheckWeight(directory / shard);
}

std::optional<std::string> ReadTopLevelJsonStringMember(
    std::string_view json,
    std::string_view memberName)
{
    int depth = 0;
    std::size_t position = 0;
    while (position < json.size())
    {
        if (json[position] == '{')
        {
            ++depth;
            ++position;
            continue;
        }
        if (json[position] == '}')
        {
            --depth;
            ++position;
            continue;
        }
        if (json[position] != '"')
        {
            ++position;
            continue;
        }

        const std::size_t keyStart = ++position;
        while (position < json.size() && json[position] != '"')
        {
            if (json[position] == '\\')
            {
                position += 2;
            }
            else
            {
                ++position;
            }
        }
        if (position >= json.size())
        {
            return std::nullopt;
        }
        const std::string_view key = json.substr(keyStart, position - keyStart);
        ++position;
        if (depth != 1 || key != memberName)
        {
            continue;
        }
        while (position < json.size()
            && (json[position] == ' ' || json[position] == '\t'
                || json[position] == '\r' || json[position] == '\n'))
        {
            ++position;
        }
        if (position >= json.size() || json[position] != ':')
        {
            continue;
        }
        ++position;
        while (position < json.size()
            && (json[position] == ' ' || json[position] == '\t'
                || json[position] == '\r' || json[position] == '\n'))
        {
            ++position;
        }
        if (position >= json.size() || json[position] != '"')
        {
            return std::nullopt;
        }
        const std::size_t valueStart = ++position;
        while (position < json.size() && json[position] != '"')
        {
            if (json[position] == '\\')
            {
                return std::nullopt;
            }
            ++position;
        }
        if (position >= json.size())
        {
            return std::nullopt;
        }
        return std::string(json.substr(valueStart, position - valueStart));
    }
    return std::nullopt;
}

TtsModelKind ReadConfiguredModelKind(
    const std::filesystem::path& modelDir, bool* supportsInstruction = nullptr)
{
    const std::filesystem::path configPath = modelDir / L"config.json";
    if (!std::filesystem::is_regular_file(configPath)
        || std::filesystem::file_size(configPath) > MaximumConfigBytes)
    {
        return TtsModelKind::Unsupported;
    }

    std::ifstream input(configPath, std::ios::binary);
    if (!input)
    {
        return TtsModelKind::Unsupported;
    }
    const std::string json{
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()};
    const std::optional<std::string> modelType =
        ReadTopLevelJsonStringMember(json, "model_type");
    const std::optional<std::string> ttsModelType =
        ReadTopLevelJsonStringMember(json, "tts_model_type");
    if (modelType != "qwen3_tts" || !ttsModelType)
    {
        return TtsModelKind::Unsupported;
    }
    if (*ttsModelType == "base")
    {
        return TtsModelKind::BaseVoiceClone;
    }
    if (*ttsModelType == "custom_voice")
    {
        if (supportsInstruction)
            *supportsInstruction = ReadTopLevelJsonStringMember(json, "tts_model_size") == "1b7";
        return TtsModelKind::CustomVoice;
    }
    return TtsModelKind::Unsupported;
}
}

bool TtsModelRegistry::IsSupported(
    const std::filesystem::path& modelDir) noexcept
{
    return GetModelKind(modelDir) != TtsModelKind::Unsupported;
}

TtsModelKind TtsModelRegistry::GetModelKind(
    const std::filesystem::path& modelDir) noexcept
{
    try
    {
        if (!std::filesystem::is_directory(modelDir))
        {
            return TtsModelKind::Unsupported;
        }
        if (std::filesystem::is_regular_file(modelDir / L"config.json"))
        {
            return ReadConfiguredModelKind(modelDir);
        }
        return TtsModelKind::Unsupported;
    }
    catch (...)
    {
        return TtsModelKind::Unsupported;
    }
}

bool TtsModelRegistry::SupportsCustomVoiceInstruction(
    const std::filesystem::path& modelDir) noexcept
{
    try
    {
        bool supportsInstruction = false;
        return ReadConfiguredModelKind(modelDir, &supportsInstruction) == TtsModelKind::CustomVoice
            && supportsInstruction;
    }
    catch (...)
    {
        return false;
    }
}

std::vector<SupportedTtsModel> TtsModelRegistry::Discover(
    const std::filesystem::path& modelsRoot)
{
    std::vector<SupportedTtsModel> models;
    if (!std::filesystem::is_directory(modelsRoot))
    {
        return models;
    }
    for (const std::filesystem::directory_entry& entry
         : std::filesystem::directory_iterator(modelsRoot))
    {
        if (!entry.is_directory())
        {
            continue;
        }
        const TtsModelKind kind = GetModelKind(entry.path());
        if (kind == TtsModelKind::Unsupported)
        {
            continue;
        }
        models.push_back(SupportedTtsModel{
            entry.path().filename().wstring(),
            entry.path().lexically_normal(),
            kind});
    }
    std::sort(
        models.begin(), models.end(),
        [](const SupportedTtsModel& left, const SupportedTtsModel& right)
        {
            return left.displayName < right.displayName;
        });
    return models;
}

TtsModelValidation TtsModelRegistry::ValidateDirectory(
    const std::filesystem::path& modelDir,
    const std::vector<std::filesystem::path>& ownedRoots) noexcept
{
    TtsModelValidation result;
    try
    {
        if (modelDir.empty() || !std::filesystem::is_directory(modelDir))
            throw std::runtime_error("请选择存在且可读取的完整模型文件夹。");
        auto actualModel = std::filesystem::canonical(modelDir).wstring();
        std::transform(actualModel.begin(), actualModel.end(), actualModel.begin(),
            [](wchar_t character) { return static_cast<wchar_t>(std::towlower(character)); });
        for (const auto& root : ownedRoots)
        {
            if (root.empty()) continue;
            auto actualRoot = std::filesystem::weakly_canonical(root).wstring();
            std::transform(actualRoot.begin(), actualRoot.end(), actualRoot.begin(),
                [](wchar_t character) { return static_cast<wchar_t>(std::towlower(character)); });
            if (actualModel == actualRoot || actualModel.starts_with(actualRoot + L"\\"))
                throw std::runtime_error("请将外置模型保存在安装目录和应用数据目录之外，以免更新、卸载或重置影响用户文件。");
        }
        const auto config = ReadMetadata(modelDir / L"config.json");
        result.kind = GetModelKind(modelDir);
        result.isRecommendedBase = result.kind == TtsModelKind::BaseVoiceClone
            && ReadTopLevelJsonStringMember(config, "tts_model_size") == "1b7"
            && ReadTopLevelJsonStringMember(config, "tokenizer_type") == "qwen3_tts_tokenizer_12hz";
        if (result.kind == TtsModelKind::Unsupported)
            throw std::runtime_error("请选择 Qwen3-TTS Base 或 CustomVoice 模型本身的文件夹，不要选择父目录或 speech_tokenizer 子目录。");
        for (const auto* file : {L"generation_config.json", L"tokenizer_config.json", L"vocab.json",
            L"preprocessor_config.json", L"speech_tokenizer/config.json", L"speech_tokenizer/preprocessor_config.json"})
            (void)ReadMetadata(modelDir / file);
        (void)ReadMetadata(modelDir / L"merges.txt", false);
        for (const auto* file : {L"processor_config.json", L"speech_tokenizer/processor_config.json",
            L"speech_tokenizer/tokenizer_config.json"})
            if (std::filesystem::exists(modelDir / file)) (void)ReadMetadata(modelDir / file);
        CheckWeights(modelDir);
        CheckWeights(modelDir / L"speech_tokenizer");
        result.valid = true;
        result.diagnostic = L"文件结构检查通过；尚未验证来源、硬件兼容性或实际发声。";
    }
    catch (const std::exception& exception)
    {
        try { result.diagnostic = MemoryJson::Utf8ToWide(exception.what()); }
        catch (...) { result.diagnostic = L"模型文件不可读取，请重新选择完整下载的文件夹。"; }
    }
    catch (...) { result.diagnostic = L"模型目录检查失败，请重新选择。"; }
    return result;
}
