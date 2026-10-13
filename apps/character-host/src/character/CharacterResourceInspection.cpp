#include "character/CharacterResourceInspection.h"
#include "character/CharacterAppearanceCatalog.h"
#include "memory/MemoryJson.h"

#include <Windows.h>
#include <bcrypt.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace
{
constexpr std::uint64_t MaximumImageBytes = 64ull * 1024 * 1024;
constexpr std::uint64_t MaximumManifestBytes = 4ull * 1024 * 1024;
constexpr std::uint64_t MaximumSnapshotBytes = 512ull * 1024 * 1024;
constexpr unsigned int MaximumImageAxis = 16384;
constexpr std::uint64_t MaximumImagePixels = 16ull * 1024 * 1024;
constexpr std::size_t MaximumMappings = 8192;
constexpr std::size_t MaximumImageFiles = 1024;
constexpr std::size_t MaximumManifestClaims = 48;

class FileHandle final
{
public:
    FileHandle() = default;
    explicit FileHandle(HANDLE value) noexcept : value_(value) {}
    ~FileHandle() { if (value_ != INVALID_HANDLE_VALUE) CloseHandle(value_); }
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;
    FileHandle(FileHandle&& other) noexcept : value_(std::exchange(other.value_, INVALID_HANDLE_VALUE)) {}
    FileHandle& operator=(FileHandle&& other) noexcept
    {
        if (this != &other)
        {
            if (value_ != INVALID_HANDLE_VALUE) CloseHandle(value_);
            value_ = std::exchange(other.value_, INVALID_HANDLE_VALUE);
        }
        return *this;
    }
    [[nodiscard]] HANDLE Get() const noexcept { return value_; }
    [[nodiscard]] bool Valid() const noexcept { return value_ != INVALID_HANDLE_VALUE; }
private:
    HANDLE value_ = INVALID_HANDLE_VALUE;
};

std::uint64_t Pair(DWORD high, DWORD low) noexcept
{ return (static_cast<std::uint64_t>(high) << 32) | low; }

std::wstring Hash(std::span<const std::uint8_t> bytes)
{
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        throw std::runtime_error("Resource SHA-256 provider unavailable.");
    struct AlgorithmGuard { BCRYPT_ALG_HANDLE value; ~AlgorithmGuard() { BCryptCloseAlgorithmProvider(value, 0); } } guard{algorithm};
    DWORD objectBytes = 0, returned = 0;
    if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objectBytes),
        sizeof(objectBytes), &returned, 0) < 0 || objectBytes == 0 || objectBytes > 65536)
        throw std::runtime_error("Resource SHA-256 object unavailable.");
    std::vector<std::uint8_t> object(objectBytes);
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(algorithm, &hash, object.data(), objectBytes, nullptr, 0, 0) < 0)
        throw std::runtime_error("Resource SHA-256 initialization failed.");
    struct HashGuard { BCRYPT_HASH_HANDLE value; ~HashGuard() { BCryptDestroyHash(value); } } hashGuard{hash};
    for (std::size_t offset = 0; offset < bytes.size();)
    {
        const auto amount = static_cast<ULONG>(std::min<std::size_t>(bytes.size() - offset, 1024 * 1024));
        if (BCryptHashData(hash, const_cast<PUCHAR>(bytes.data() + offset), amount, 0) < 0)
            throw std::runtime_error("Resource SHA-256 update failed.");
        offset += amount;
    }
    std::array<std::uint8_t, 32> digest{};
    if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0)
        throw std::runtime_error("Resource SHA-256 finish failed.");
    constexpr wchar_t digits[] = L"0123456789ABCDEF";
    std::wstring result;
    result.reserve(digest.size() * 2);
    for (const auto byte : digest) { result.push_back(digits[byte >> 4]); result.push_back(digits[byte & 15]); }
    return result;
}

bool EqualPath(std::wstring_view first, std::wstring_view second)
{
    if (first.size() != second.size() || first.size() > static_cast<std::size_t>(INT_MAX)) return false;
    std::wstring normalizedFirst(first), normalizedSecond(second);
    std::replace(normalizedFirst.begin(), normalizedFirst.end(), L'/', L'\\');
    std::replace(normalizedSecond.begin(), normalizedSecond.end(), L'/', L'\\');
    return CompareStringOrdinal(normalizedFirst.data(), static_cast<int>(normalizedFirst.size()),
        normalizedSecond.data(), static_cast<int>(normalizedSecond.size()), TRUE) == CSTR_EQUAL;
}

std::wstring ExtendedPath(const std::filesystem::path& path)
{
    auto preferred = path;
    preferred.make_preferred();
    return L"\\\\?\\" + preferred.wstring();
}

std::wstring FinalPath(HANDLE file)
{
    const DWORD needed = GetFinalPathNameByHandleW(file, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (needed == 0 || needed > 32768) return {};
    std::wstring result(needed, L'\0');
    const DWORD copied = GetFinalPathNameByHandleW(file, result.data(), needed,
        FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (copied == 0 || copied >= needed) return {};
    result.resize(copied);
    while (result.size() > 7 && result.back() == L'\\') result.pop_back();
    return result;
}

bool SafeRelative(const std::filesystem::path& path)
{
    if (path.empty() || path.has_root_path()) return false;
    const auto text = path.wstring();
    if (text.size() > 2048 || text.find_first_of(L":*?\"<>|") != std::wstring::npos
        || std::any_of(text.begin(), text.end(), [](wchar_t c) { return c < 32; })) return false;
    for (const auto& part : path)
    {
        const auto value = part.wstring();
        if (value.empty() || value == L"." || value == L".." || value.back() == L'.' || value.back() == L' ') return false;
        auto stem = value.substr(0, value.find(L'.'));
        for (auto& c : stem) if (c >= L'a' && c <= L'z') c = static_cast<wchar_t>(c - L'a' + L'A');
        if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL"
            || (stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT"))
                && stem[3] >= L'1' && stem[3] <= L'9')) return false;
    }
    return path == path.lexically_normal();
}

CharacterResourceState OpenFailure(DWORD error) noexcept
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
        ? CharacterResourceState::Missing : CharacterResourceState::Unreadable;
}

struct RootGuard final
{
    explicit RootGuard(const std::filesystem::path& supplied)
    {
        if (!supplied.is_absolute()) { state = CharacterResourceState::UnsafePath; return; }
        root = supplied.lexically_normal();
        const auto text = root.wstring();
        if (text.size() < 3 || text[1] != L':' || text.starts_with(L"\\\\")
            || std::any_of(text.begin(), text.end(), [](wchar_t c) { return c < 32; }))
        { state = CharacterResourceState::UnsafePath; return; }
        handle = FileHandle(CreateFileW(ExtendedPath(root).c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!handle.Valid()) { state = OpenFailure(GetLastError()); return; }
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(handle.Get(), &info)) return;
        if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0
            || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0
            || !EqualPath(FinalPath(handle.Get()), ExtendedPath(root)))
        { state = CharacterResourceState::UnsafePath; return; }
        state = CharacterResourceState::Ready;
    }
    std::filesystem::path root;
    FileHandle handle;
    CharacterResourceState state = CharacterResourceState::Unreadable;
};

struct SourceRead final
{
    CharacterResourceState state = CharacterResourceState::Unreadable;
    std::uint64_t size = 0, identity = 0, writeTime = 0;
    std::uint32_t volume = 0;
    std::vector<std::uint8_t> bytes;
    std::wstring sha256;
    std::wstring diagnostic;
};

SourceRead ReadSource(const RootGuard& guard, const std::filesystem::path& relative,
    std::uint64_t maximum, std::uint64_t remaining)
{
    SourceRead result;
    if (guard.state != CharacterResourceState::Ready) { result.state = guard.state; return result; }
    if (!SafeRelative(relative)) { result.state = CharacterResourceState::UnsafePath; return result; }
    std::vector<FileHandle> parents;
    auto current = guard.root;
    for (const auto& part : relative.parent_path())
    {
        current /= part;
        FileHandle directory(CreateFileW(ExtendedPath(current).c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!directory.Valid()) { result.state = OpenFailure(GetLastError()); return result; }
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(directory.Get(), &info)) return result;
        if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0
            || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0
            || !EqualPath(FinalPath(directory.Get()), ExtendedPath(current)))
        { result.state = CharacterResourceState::UnsafePath; return result; }
        parents.push_back(std::move(directory));
    }
    const auto absolute = guard.root / relative;
    FileHandle file(CreateFileW(ExtendedPath(absolute).c_str(), GENERIC_READ,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file.Valid()) { result.state = OpenFailure(GetLastError()); return result; }
    BY_HANDLE_FILE_INFORMATION before{};
    if (!GetFileInformationByHandle(file.Get(), &before)) return result;
    if ((before.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0
        || before.nNumberOfLinks != 1 || GetFileType(file.Get()) != FILE_TYPE_DISK
        || !EqualPath(FinalPath(file.Get()), ExtendedPath(absolute)))
    { result.state = CharacterResourceState::UnsafePath; return result; }
    result.size = Pair(before.nFileSizeHigh, before.nFileSizeLow);
    result.identity = Pair(before.nFileIndexHigh, before.nFileIndexLow);
    result.volume = before.dwVolumeSerialNumber;
    result.writeTime = Pair(before.ftLastWriteTime.dwHighDateTime, before.ftLastWriteTime.dwLowDateTime);
    if (result.size > maximum || result.size > remaining)
    { result.state = CharacterResourceState::TooLarge; return result; }
    result.bytes.resize(static_cast<std::size_t>(result.size));
    for (std::size_t offset = 0; offset < result.bytes.size();)
    {
        const DWORD amount = static_cast<DWORD>(std::min<std::size_t>(65536, result.bytes.size() - offset));
        DWORD read = 0;
        if (!ReadFile(file.Get(), result.bytes.data() + offset, amount, &read, nullptr) || read == 0)
        { result.bytes.clear(); result.state = CharacterResourceState::Unstable; return result; }
        offset += read;
    }
    BY_HANDLE_FILE_INFORMATION after{};
    std::uint8_t extra = 0;
    DWORD extraRead = 0;
    if (!ReadFile(file.Get(), &extra, 1, &extraRead, nullptr) || extraRead != 0
        || !GetFileInformationByHandle(file.Get(), &after)
        || before.dwVolumeSerialNumber != after.dwVolumeSerialNumber
        || Pair(before.nFileIndexHigh, before.nFileIndexLow) != Pair(after.nFileIndexHigh, after.nFileIndexLow)
        || result.size != Pair(after.nFileSizeHigh, after.nFileSizeLow)
        || result.writeTime != Pair(after.ftLastWriteTime.dwHighDateTime, after.ftLastWriteTime.dwLowDateTime)
        || before.dwFileAttributes != after.dwFileAttributes)
    { result.bytes.clear(); result.state = CharacterResourceState::Unstable; return result; }
    result.sha256 = Hash(result.bytes);
    result.state = CharacterResourceState::Ready;
    return result;
}

class Imaging final
{
public:
    Imaging()
    {
        const auto initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        uninitialize_ = SUCCEEDED(initialized);
        if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE)
            throw std::runtime_error("Resource COM initialization failed.");
        const auto created = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(factory_.GetAddressOf()));
        if (FAILED(created))
        {
            if (uninitialize_) CoUninitialize();
            uninitialize_ = false;
            throw std::runtime_error("Resource PNG decoder unavailable.");
        }
    }
    ~Imaging() { factory_.Reset(); if (uninitialize_) CoUninitialize(); }
    void Decode(const SourceRead& source, CharacterResourceFileFact& fact)
    {
        constexpr std::array<std::uint8_t, 8> png{{137, 80, 78, 71, 13, 10, 26, 10}};
        if (source.bytes.size() < png.size() || !std::equal(png.begin(), png.end(), source.bytes.begin()))
        { fact.state = CharacterResourceState::InvalidImage; fact.diagnostic = L"不是已支持的 PNG 图像。"; return; }
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        if (FAILED(factory_->CreateStream(stream.GetAddressOf()))
            || FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(source.bytes.data()), static_cast<DWORD>(source.bytes.size())))
            || FAILED(factory_->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf())))
        { fact.state = CharacterResourceState::InvalidImage; fact.diagnostic = L"PNG 不能完整解码。"; return; }
        GUID format{};
        if (FAILED(decoder->GetContainerFormat(&format)) || format != GUID_ContainerFormatPng
            || FAILED(decoder->GetFrameCount(&fact.decodedFrames)) || fact.decodedFrames != 1
            || FAILED(decoder->GetFrame(0, frame.GetAddressOf()))
            || FAILED(frame->GetSize(&fact.widthPx, &fact.heightPx)))
        { fact.state = CharacterResourceState::InvalidImage; fact.diagnostic = L"需要单帧 PNG；动画时序由已有代码映射定义。"; return; }
        if (fact.widthPx == 0 || fact.heightPx == 0 || fact.widthPx > MaximumImageAxis
            || fact.heightPx > MaximumImageAxis
            || static_cast<std::uint64_t>(fact.widthPx) * fact.heightPx > MaximumImagePixels)
        { fact.state = CharacterResourceState::TooLarge; fact.diagnostic = L"图像几何超过受支持的检查范围。"; return; }
        if (FAILED(factory_->CreateFormatConverter(converter.GetAddressOf()))
            || FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        { fact.state = CharacterResourceState::InvalidImage; fact.diagnostic = L"PNG 像素不能转换。"; return; }
        const UINT stride = fact.widthPx * 4;
        const UINT rows = std::max<UINT>(1, 65536 / stride);
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(stride) * rows);
        for (UINT y = 0; y < fact.heightPx; y += rows)
        {
            const UINT height = std::min(rows, fact.heightPx - y);
            const WICRect area{0, static_cast<INT>(y), static_cast<INT>(fact.widthPx), static_cast<INT>(height)};
            const UINT count = stride * height;
            if (FAILED(converter->CopyPixels(&area, stride, count, pixels.data())))
            { fact.state = CharacterResourceState::InvalidImage; fact.diagnostic = L"PNG 像素读取不完整。"; return; }
            for (UINT at = 3; at < count; at += 4) if (pixels[at] != 0) { fact.hasVisiblePixels = true; break; }
        }
        fact.state = CharacterResourceState::Ready;
    }
private:
    ComPtr<IWICImagingFactory> factory_;
    bool uninitialize_ = false;
};

std::wstring ExpressionLabel(CharacterExpression expression)
{
    for (const auto& info : CharacterExpressions) if (info.expression == expression) return std::wstring(info.label);
    return L"未知表情";
}

std::wstring PoseLabel(CharacterPose pose)
{
    constexpr std::array labels{L"无姿态",L"欢迎",L"倾听",L"说话",L"等待",L"睡觉",L"困倦",L"醒来",L"展示",L"指向",L"提醒",L"爱心",L"确认",L"鼓励",L"成功",L"阅读",L"喝饮料",L"抱玩偶",L"拥抱",L"伸手",L"记笔记",L"疑问",L"隐私",L"离线",L"更新",L"搜索",L"礼物",L"闭眼",L"半闭眼",L"眨眼",L"星星眼",L"难过"};
    const auto index = static_cast<std::size_t>(pose);
    return index < labels.size() ? labels[index] : L"未知姿态";
}

std::wstring EffectLabel(CharacterEffect effect)
{
    constexpr std::array labels{L"无效果",L"脸红",L"汗滴",L"爱心",L"生气",L"睡眠",L"闪光",L"思考",L"眼泪"};
    const auto index = static_cast<std::size_t>(effect);
    return index < labels.size() ? labels[index] : L"未知效果";
}

std::wstring AnimationLabel(CharacterAnimationKind kind)
{
    constexpr std::array labels{L"眨眼",L"向左移动",L"向右移动",L"顺时针转身",L"逆时针转身",L"转向右",L"转向左",L"从右转回",L"从左转回",L"说话口形",L"向前移动",L"向后移动",L"左前移动",L"右前移动",L"左后移动",L"右后移动",L"前向启动",L"左前启动",L"左向启动",L"左后启动",L"后向启动",L"右后启动",L"右向启动",L"右前启动",L"前向停止",L"左前停止",L"左向停止",L"左后停止",L"后向停止",L"右后停止",L"右向停止",L"右前停止",L"阅读场景",L"饮茶场景",L"休息场景",L"舞蹈场景",L"扇子场景",L"面条场景"};
    const auto index = static_cast<std::size_t>(kind);
    return index < labels.size() ? labels[index] : L"未知动画";
}

std::vector<std::filesystem::path> KnownManifests(std::wstring_view appearance,
    CharacterResourceInspectionOptions options)
{
    const std::filesystem::path base = L"assets/characters/xiaomian";
    std::vector<std::filesystem::path> result;
    if (IsPixelAppearance(appearance) || appearance == L"walk_3d_trial_v1")
        result.push_back(base / appearance / L"manifest.json");
    else if (appearance != L"chibi_v1")
    {
        result.push_back(base / L"character_pack_v03/manifest.json");
        if (HasExpandedCharacterExpressions(appearance))
        {
            const auto stem = appearance == L"christmas_v1" ? L"christmas" : appearance == L"winter_v1" ? L"winter" : L"cream_knit";
            result.push_back(base / (std::wstring(stem) + L"_comfyui_v1") / L"manifest.json");
            result.push_back(base / (std::wstring(stem) + L"_expressions_v2") / L"manifest.json");
        }
        if (appearance == L"cream_knit_v1" && options.includeExperimentalAnimations)
            result.push_back(base / L"character_pack_v03/cream_knit_v1/full51_manifest.json");
        if (options.includeDirectionalWalking && HasDirectionalPngWalking(appearance))
            result.push_back(base / L"character_pack_v03" / appearance / L"walk_8dir_v1/manifest.json");
    }
    if (appearance == L"cream_knit_chibi_pixel_v1")
    {
        result.push_back(base / appearance / L"effects/manifest.json");
        result.push_back(base / appearance / L"native_blink/manifest.json");
        // This fixed historical declaration is metadata, not the current gentle
        // floating implementation's image-file or action source.
        result.push_back(base / appearance / L"walk_image2_v2/manifest.json");
        result.push_back(L"assets/scenes/chibi_pixel_daily_v2/manifest.json");
    }
    return result;
}

bool FullCanvas(const CharacterResourceFileFact& file, const CharacterImageGeometry& geometry) noexcept
{ return file.widthPx == geometry.canvasWidthPx && file.heightPx == geometry.canvasHeightPx; }

bool ValidDestination(const std::optional<CharacterFrameDestination>& value) noexcept
{
    return !value || (std::isfinite(value->left) && std::isfinite(value->top)
        && std::isfinite(value->width) && std::isfinite(value->height)
        && value->width > 0 && value->height > 0
        && std::isfinite(value->left + value->width) && std::isfinite(value->top + value->height));
}

bool HashText(std::string_view text) noexcept
{
    return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char c)
    { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); });
}

std::wstring BoundedClaim(std::string_view text)
{
    auto result = MemoryJson::Utf8ToWide(text);
    if (result.size() > 2048)
    {
        result.resize(2048);
        // Truncate display text after UTF-8 decoding, preserving UTF-16 pairs.
        if (result.back() >= 0xD800 && result.back() <= 0xDBFF) result.pop_back();
    }
    return result;
}

void ParseManifest(const SourceRead& source, CharacterResourceManifestFact& fact,
    const std::vector<CharacterResourceFileFact>& images)
{
    try
    {
        const auto document = MemoryJson::Parse(std::string_view(
            reinterpret_cast<const char*>(source.bytes.data()), source.bytes.size()));
        if (document.type != MemoryJson::ValueType::Object) throw std::runtime_error("Manifest object required.");
        if (const auto* schema = document.FindMember("schema_version"))
        {
            if (schema->type != MemoryJson::ValueType::Integer) throw std::runtime_error("Manifest schema is not an integer.");
            fact.schemaVersion = schema->integerValue;
        }
        fact.state = !fact.schemaVersion || *fact.schemaVersion < 1 || *fact.schemaVersion > 3
            ? CharacterResourceState::UnknownManifestSchema : CharacterResourceState::Ready;
        constexpr std::array keys{"appearance_id","pack","status","import_policy","generation","generator","source","source_author","author","license","source_url","url","source_archive_name","source_archive_sha256","source_project","source_manifest","source_manifest_sha256","source_sha256","source_model_sha256","generation_documentation","native_walking_manifest","requires_static_manifest","visual_review","user_acceptance","projection_note"};
        for (const auto key : keys)
        {
            const auto* value = document.FindMember(key);
            if (value && value->type == MemoryJson::ValueType::String && fact.claims.size() < MaximumManifestClaims)
                fact.claims.push_back({MemoryJson::Utf8ToWide(key), BoundedClaim(value->stringValue)});
        }
        for (const auto key : {"approved_master","source_metadata"})
        {
            const auto* object = document.FindMember(key);
            if (!object || object->type != MemoryJson::ValueType::Object) continue;
            for (const auto& subkey : {"source","sha256","author","license","url"})
            {
                const auto* value = object->FindMember(subkey);
                if (value && value->type == MemoryJson::ValueType::String && fact.claims.size() < MaximumManifestClaims)
                    fact.claims.push_back({MemoryJson::Utf8ToWide(std::string(key) + "." + subkey), BoundedClaim(value->stringValue)});
            }
        }
        // Claim paths are compared to the closed code-derived image list only;
        // no filesystem read, traversal, URL or command is derived from them.
        for (const auto arrayKey : {"assets","files"})
        {
            const auto* assets = document.FindMember(arrayKey);
            if (!assets || assets->type != MemoryJson::ValueType::Array) continue;
            for (const auto& asset : assets->values)
            {
                if (asset.type != MemoryJson::ValueType::Object) continue;
                const auto* hash = asset.FindMember("sha256");
                if (!hash || hash->type != MemoryJson::ValueType::String || !HashText(hash->stringValue)) continue;
                const auto* path = asset.FindMember("path");
                const auto* file = asset.FindMember("file");
                std::filesystem::path claimed;
                if (path && path->type == MemoryJson::ValueType::String) claimed = MemoryJson::Utf8ToWide(path->stringValue);
                else if (file && file->type == MemoryJson::ValueType::String) claimed = fact.relativePath.parent_path() / MemoryJson::Utf8ToWide(file->stringValue);
                else continue;
                if (!SafeRelative(claimed)) continue;
                for (std::size_t index = 0; index < images.size(); ++index)
                {
                    if (!EqualPath(claimed.wstring(), images[index].relativePath.wstring())) continue;
                    auto declared = MemoryJson::Utf8ToWide(hash->stringValue);
                    for (auto& c : declared) if (c >= L'a' && c <= L'f') c = static_cast<wchar_t>(c - L'a' + L'A');
                    if (fact.hashes.size() < MaximumImageFiles)
                        fact.hashes.push_back({index, declared, declared == images[index].sha256});
                    break;
                }
            }
        }
        fact.diagnostic = L"仅本地来源声明；格式版本不代表 Host 兼容或许可核验。";
    }
    catch (const std::bad_alloc&) { throw; }
    catch (const std::runtime_error& error)
    {
        const std::string_view reason = error.what();
        std::wstring_view limitation;
        if (reason == "memory JSON requires integer numbers")
            limitation = L"当前来源解析器仅支持整数，不支持小数或指数形式";
        else if (reason == "memory JSON nesting is too deep")
            limitation = L"来源声明超出当前解析器的 32 层嵌套范围";
        else if (reason == "memory JSON integer is out of range")
            limitation = L"来源整数超出当前解析器的 64 位有符号范围";
        if (!limitation.empty())
        {
            fact.state = CharacterResourceState::UnsupportedManifestFormat;
            fact.diagnostic = std::wstring(limitation)
                + L"；未判定 JSON 损坏，未读取声明中的其他路径。";
        }
        else
        {
            fact.state = CharacterResourceState::InvalidManifest;
            fact.diagnostic = L"来源声明格式不可读取；不采用其中路径或动作。";
        }
    }
    catch (...) { fact.state = CharacterResourceState::InvalidManifest; fact.diagnostic = L"来源声明格式不可读取；不采用其中路径或动作。"; }
}
}

bool IsUsableCharacterResourceState(CharacterResourceState state) noexcept
{ return state == CharacterResourceState::Ready || state == CharacterResourceState::SharedFile || state == CharacterResourceState::BaseExpressionReuse; }

std::wstring_view CharacterResourceStateLabel(CharacterResourceState state) noexcept
{
    switch (state)
    {
    case CharacterResourceState::Ready:return L"已检查";
    case CharacterResourceState::SharedFile:return L"共享已有图像";
    case CharacterResourceState::BaseExpressionReuse:return L"复用基础表情";
    case CharacterResourceState::Missing:return L"缺失";
    case CharacterResourceState::Unreadable:return L"不可读取";
    case CharacterResourceState::UnsafePath:return L"路径不安全";
    case CharacterResourceState::TooLarge:return L"超过检查范围";
    case CharacterResourceState::Unstable:return L"读取期间变化";
    case CharacterResourceState::InvalidImage:return L"图像损坏";
    case CharacterResourceState::InvalidGeometry:return L"映射几何不符";
    case CharacterResourceState::InvalidManifest:return L"来源声明格式损坏";
    case CharacterResourceState::UnknownManifestSchema:return L"来源格式未知";
    case CharacterResourceState::UnsupportedManifestFormat:return L"来源解析不支持";
    }
    return L"未知";
}

CharacterResourceInspectionSnapshot::CharacterResourceInspectionSnapshot(CharacterDefinition definition,
    std::filesystem::path root, CharacterResourceInspectionOptions options)
    : definition_(std::move(definition)), root_(std::move(root)), options_(options) {}

const CharacterDefinition& CharacterResourceInspectionSnapshot::GetDefinition() const noexcept { return definition_; }
const CharacterResourceInspectionOptions& CharacterResourceInspectionSnapshot::GetOptions() const noexcept { return options_; }
const std::filesystem::path& CharacterResourceInspectionSnapshot::GetAssetRoot() const noexcept { return root_; }
const std::vector<CharacterResourceFileFact>& CharacterResourceInspectionSnapshot::GetFiles() const noexcept { return files_; }
const std::vector<CharacterResourceMappingFact>& CharacterResourceInspectionSnapshot::GetMappings() const noexcept { return mappings_; }
const std::vector<CharacterResourceManifestFact>& CharacterResourceInspectionSnapshot::GetManifests() const noexcept { return manifests_; }
const std::wstring& CharacterResourceInspectionSnapshot::GetToken() const noexcept { return token_; }
bool CharacterResourceInspectionSnapshot::IsSafe() const noexcept { return safe_; }
bool CharacterResourceInspectionSnapshot::CanApply() const noexcept { return canApply_; }
bool CharacterResourceInspectionSnapshot::IsComplete() const noexcept { return complete_; }
CharacterResourceCompatibility CharacterResourceInspectionSnapshot::GetCompatibility() const noexcept { return CharacterResourceCompatibility::Unknown; }

std::span<const std::uint8_t> CharacterResourceInspectionSnapshot::GetImageBytes(
    const std::filesystem::path& relativePath) const
{
    if (!safe_ || !SafeRelative(relativePath)) throw std::runtime_error("Unchecked resource path refused.");
    for (std::size_t index = 0; index < files_.size(); ++index)
        if (EqualPath(relativePath.wstring(), files_[index].relativePath.wstring())
            && files_[index].state == CharacterResourceState::Ready)
            return reads_[index].bytes;
    throw std::runtime_error("Unchecked or unavailable resource image refused.");
}

std::shared_ptr<const CharacterResourceInspectionSnapshot> InspectKnownCharacterResources(
    const std::filesystem::path& assetRoot, std::wstring_view appearanceId,
    CharacterResourceInspectionOptions options)
{
    auto definition = CharacterDefinition::CreateXiaomian(appearanceId,
        options.includeExperimentalAnimations, options.includeDirectionalWalking);
    RootGuard guard(assetRoot);
    auto snapshot = std::shared_ptr<CharacterResourceInspectionSnapshot>(
        new CharacterResourceInspectionSnapshot(std::move(definition), assetRoot.lexically_normal(), options));
    snapshot->safe_ = guard.state == CharacterResourceState::Ready;
    const auto& geometry = snapshot->definition_.GetImageGeometry();
    std::map<std::filesystem::path, std::size_t> fileIndices;
    const auto addFile = [&](const std::filesystem::path& path)
    {
        const auto existing = fileIndices.find(path);
        if (existing != fileIndices.end()) return existing->second;
        if (snapshot->files_.size() >= MaximumImageFiles) throw std::runtime_error("Character image-file limit reached.");
        const auto index = snapshot->files_.size();
        CharacterResourceFileFact fact;
        fact.relativePath = path;
        snapshot->files_.push_back(std::move(fact));
        fileIndices.emplace(path, index);
        return index;
    };
    const auto addMapping = [&](CharacterResourceMappingFact mapping)
    {
        if (snapshot->mappings_.size() >= MaximumMappings) throw std::runtime_error("Character mapping limit reached.");
        if (mapping.relativePath) mapping.fileIndex = addFile(*mapping.relativePath);
        snapshot->mappings_.push_back(std::move(mapping));
    };
    for (const auto& asset : snapshot->definition_.GetExpressionAssets())
    {
        CharacterResourceMappingFact mapping;
        mapping.kind = CharacterResourceMappingKind::Expression;
        mapping.expression = asset.expression;
        mapping.label = L"表情 · " + ExpressionLabel(asset.expression);
        mapping.relativePath = asset.relativePath;
        mapping.requiredDefault = asset.expression == snapshot->definition_.GetDefaultExpression();
        addMapping(std::move(mapping));
    }
    for (const auto& asset : snapshot->definition_.GetPoseAssets())
    {
        CharacterResourceMappingFact mapping;
        mapping.kind = CharacterResourceMappingKind::Pose;
        mapping.pose = asset.pose;
        mapping.label = L"姿态 · " + PoseLabel(asset.pose);
        mapping.relativePath = asset.relativePath;
        addMapping(std::move(mapping));
    }
    for (const auto& asset : snapshot->definition_.GetEffectAssets())
    {
        CharacterResourceMappingFact mapping;
        mapping.kind = CharacterResourceMappingKind::Effect;
        mapping.effect = asset.effect;
        mapping.label = L"效果 · " + EffectLabel(asset.effect);
        mapping.relativePath = asset.relativePath;
        mapping.destinationRegion = CharacterFrameDestination{asset.left, asset.top, asset.width, asset.height};
        addMapping(std::move(mapping));
    }
    for (const auto& clip : snapshot->definition_.GetAnimationClips())
    {
        for (std::size_t index = 0; index < clip.GetFrames().size(); ++index)
        {
            const auto& frame = clip.GetFrames()[index];
            CharacterResourceMappingFact mapping;
            mapping.kind = CharacterResourceMappingKind::AnimationFrame;
            mapping.animationKind = clip.GetKind();
            mapping.baseExpression = clip.GetBaseExpression();
            mapping.frameIndex = index;
            mapping.label = L"动作 · " + AnimationLabel(clip.GetKind()) + L" · 第 " + std::to_wstring(index + 1) + L" 帧";
            mapping.relativePath = frame.relativePath;
            mapping.sourceRegion = frame.sourceRegion;
            mapping.destinationRegion = frame.destinationRegion;
            mapping.duration = frame.duration;
            if (!frame.relativePath)
                mapping.fileIndex = addFile(snapshot->definition_.GetAssetRelativePath(clip.GetBaseExpression()));
            addMapping(std::move(mapping));
            if (frame.fixedLayerRelativePath)
            {
                CharacterResourceMappingFact fixed;
                fixed.kind = CharacterResourceMappingKind::FixedLayer;
                fixed.animationKind = clip.GetKind();
                fixed.baseExpression = clip.GetBaseExpression();
                fixed.frameIndex = index;
                fixed.label = L"固定图层 · " + AnimationLabel(clip.GetKind()) + L" · 第 " + std::to_wstring(index + 1) + L" 帧";
                fixed.relativePath = frame.fixedLayerRelativePath;
                addMapping(std::move(fixed));
            }
        }
    }

    Imaging imaging;
    std::uint64_t capturedBytes = 0;
    const auto capture = [&](const std::filesystem::path& path, SourceRead& read, bool manifest)
    {
        CharacterResourceInspectionSnapshot::CheckedRead checked;
        checked.relativePath = path;
        checked.readState = read.state;
        checked.sizeBytes = read.size;
        checked.bytes = std::move(read.bytes);
        checked.sha256 = read.sha256;
        checked.fileIdentity = read.identity;
        checked.writeTime = read.writeTime;
        checked.volumeIdentity = read.volume;
        checked.manifest = manifest;
        capturedBytes += checked.bytes.size();
        if (read.state == CharacterResourceState::UnsafePath) snapshot->safe_ = false;
        snapshot->reads_.push_back(std::move(checked));
    };
    for (auto& file : snapshot->files_)
    {
        auto read = ReadSource(guard, file.relativePath, MaximumImageBytes, MaximumSnapshotBytes - capturedBytes);
        file.state = read.state;
        file.bytes = read.size;
        file.sha256 = read.sha256;
        if (read.state == CharacterResourceState::Ready) imaging.Decode(read, file);
        if (file.diagnostic.empty() && file.state != CharacterResourceState::Ready)
            file.diagnostic = std::wstring(CharacterResourceStateLabel(file.state));
        capture(file.relativePath, read, false);
    }

    std::vector<std::size_t> uses(snapshot->files_.size());
    bool foundDefault = false;
    snapshot->canApply_ = true;
    snapshot->complete_ = true;
    for (auto& mapping : snapshot->mappings_)
    {
        if (!mapping.fileIndex || *mapping.fileIndex >= snapshot->files_.size())
        { mapping.state = CharacterResourceState::InvalidGeometry; mapping.diagnostic = L"没有合法图像映射。"; }
        else
        {
            const auto& file = snapshot->files_[*mapping.fileIndex];
            mapping.state = file.state;
            if (mapping.state == CharacterResourceState::Ready)
            {
                bool geometryValid = ValidDestination(mapping.destinationRegion);
                if (mapping.kind == CharacterResourceMappingKind::Effect)
                    geometryValid = geometryValid && file.widthPx != 0 && file.heightPx != 0;
                else if (mapping.sourceRegion)
                {
                    const auto& region = *mapping.sourceRegion;
                    geometryValid = geometryValid && region.width != 0 && region.height != 0
                        && region.x < file.widthPx && region.y < file.heightPx
                        && region.width <= file.widthPx - region.x && region.height <= file.heightPx - region.y;
                }
                else geometryValid = geometryValid && FullCanvas(file, geometry);
                if (mapping.kind == CharacterResourceMappingKind::AnimationFrame)
                    geometryValid = geometryValid && mapping.duration > std::chrono::milliseconds::zero();
                if (mapping.requiredDefault && !file.hasVisiblePixels) geometryValid = false;
                if (!geometryValid)
                { mapping.state = CharacterResourceState::InvalidGeometry; mapping.diagnostic = L"与已有画布、区域或帧时序映射不符。"; }
                else if (!mapping.relativePath)
                { mapping.state = CharacterResourceState::BaseExpressionReuse; mapping.diagnostic = L"代码明确复用基础表情，不是缺失的新增动作图。"; }
                else if (uses[*mapping.fileIndex] != 0)
                { mapping.state = CharacterResourceState::SharedFile; mapping.diagnostic = L"多个已有映射共享同一文件，不代表独立新美术。"; }
                ++uses[*mapping.fileIndex];
            }
            else mapping.diagnostic = file.diagnostic;
        }
        if (!IsUsableCharacterResourceState(mapping.state)) snapshot->complete_ = false;
        if (mapping.requiredDefault)
        {
            foundDefault = true;
            if (!IsUsableCharacterResourceState(mapping.state)) snapshot->canApply_ = false;
        }
    }
    for (const auto& path : KnownManifests(appearanceId, options))
    {
        auto read = ReadSource(guard, path, MaximumManifestBytes, MaximumSnapshotBytes - capturedBytes);
        CharacterResourceManifestFact fact;
        fact.relativePath = path;
        fact.state = read.state;
        fact.bytes = read.size;
        fact.sha256 = read.sha256;
        if (read.state == CharacterResourceState::Ready) ParseManifest(read, fact, snapshot->files_);
        if (fact.diagnostic.empty()) fact.diagnostic = std::wstring(CharacterResourceStateLabel(fact.state)) + L"；仅来源说明，不改变动作或访问路径。";
        snapshot->manifests_.push_back(std::move(fact));
        capture(path, read, true);
    }
    snapshot->canApply_ = snapshot->canApply_ && foundDefault && snapshot->safe_;
    snapshot->complete_ = snapshot->complete_ && foundDefault && snapshot->safe_;

    std::string material = "[\"xiaomian-resource-inspection-v1\",";
    const auto text = [&](std::wstring_view value) { MemoryJson::AppendEscapedString(material, value); material += ','; };
    const auto number = [&](auto value) { material += std::to_string(value); material += ','; };
    text(snapshot->root_.wstring()); text(snapshot->definition_.GetAppearanceId());
    number(options.includeExperimentalAnimations); number(options.includeDirectionalWalking);
    number(geometry.canvasWidthPx); number(geometry.canvasHeightPx);
    number(std::bit_cast<std::uint32_t>(geometry.anchorX)); number(std::bit_cast<std::uint32_t>(geometry.anchorY));
    for (const auto& mapping : snapshot->mappings_)
    {
        number(static_cast<int>(mapping.kind));
        number(mapping.expression ? static_cast<int>(*mapping.expression) : -1);
        number(mapping.pose ? static_cast<int>(*mapping.pose) : -1);
        number(mapping.effect ? static_cast<int>(*mapping.effect) : -1);
        number(mapping.animationKind ? static_cast<int>(*mapping.animationKind) : -1);
        number(mapping.baseExpression ? static_cast<int>(*mapping.baseExpression) : -1);
        number(mapping.frameIndex ? static_cast<std::int64_t>(*mapping.frameIndex) : -1);
        text(mapping.relativePath ? mapping.relativePath->wstring() : std::wstring{});
        number(mapping.duration.count()); number(mapping.requiredDefault);
        if (mapping.sourceRegion)
        { number(mapping.sourceRegion->x); number(mapping.sourceRegion->y); number(mapping.sourceRegion->width); number(mapping.sourceRegion->height); }
        else number(-1);
        if (mapping.destinationRegion)
        { number(std::bit_cast<std::uint32_t>(mapping.destinationRegion->left)); number(std::bit_cast<std::uint32_t>(mapping.destinationRegion->top)); number(std::bit_cast<std::uint32_t>(mapping.destinationRegion->width)); number(std::bit_cast<std::uint32_t>(mapping.destinationRegion->height)); }
        else number(-1);
    }
    for (const auto& read : snapshot->reads_)
    {
        text(read.relativePath.wstring()); number(read.manifest); number(static_cast<int>(read.readState));
        number(read.sizeBytes); number(read.fileIdentity); number(read.volumeIdentity); number(read.writeTime); text(read.sha256);
    }
    material.back() = ']';
    snapshot->token_ = Hash(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(material.data()), material.size()));
    return snapshot;
}

bool RevalidateCharacterResourceInspection(const CharacterResourceInspectionSnapshot& snapshot) noexcept
{
    try
    {
        if (!snapshot.safe_ || snapshot.token_.empty()) return false;
        RootGuard guard(snapshot.root_);
        if (guard.state != CharacterResourceState::Ready) return false;
        std::uint64_t capturedBytes = 0;
        for (const auto& expected : snapshot.reads_)
        {
            const auto current = ReadSource(guard, expected.relativePath,
                expected.manifest ? MaximumManifestBytes : MaximumImageBytes, MaximumSnapshotBytes - capturedBytes);
            if (current.state != expected.readState || current.size != expected.sizeBytes
                || current.identity != expected.fileIdentity || current.writeTime != expected.writeTime
                || current.volume != expected.volumeIdentity || current.sha256 != expected.sha256
                || current.bytes != expected.bytes) return false;
            capturedBytes += current.bytes.size();
        }
        return true;
    }
    catch (...) { return false; }
}
