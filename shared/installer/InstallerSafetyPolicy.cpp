#include "installer/InstallerSafetyPolicy.h"

#include <Windows.h>

#include <algorithm>
#include <cwctype>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace aifriends::installer
{
namespace
{
bool IsSeparator(char value) noexcept
{
    return value == '/' || value == '\\';
}

std::wstring DecodeUtf8(std::string_view value)
{
    if (value.empty())
    {
        return {};
    }
    if (value.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
    {
        throw std::invalid_argument("Payload path is too long to decode.");
    }
    const int valueLength = static_cast<int>(value.size());
    const int requiredLength = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        value.data(),
        valueLength,
        nullptr,
        0);
    if (requiredLength <= 0)
    {
        throw std::invalid_argument("Payload path is not valid UTF-8.");
    }
    std::wstring decoded(static_cast<std::size_t>(requiredLength), L'\0');
    if (MultiByteToWideChar(
            CP_UTF8,
            MB_ERR_INVALID_CHARS,
            value.data(),
            valueLength,
            decoded.data(),
            requiredLength) != requiredLength)
    {
        throw std::invalid_argument("Payload path could not be decoded as UTF-8.");
    }
    return decoded;
}

std::string EncodeUtf8(std::wstring_view value)
{
    if (value.empty())
    {
        return {};
    }
    if (value.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
    {
        throw std::invalid_argument("Payload path is too long to encode.");
    }
    const int valueLength = static_cast<int>(value.size());
    const int requiredLength = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        value.data(),
        valueLength,
        nullptr,
        0,
        nullptr,
        nullptr);
    if (requiredLength <= 0)
    {
        throw std::invalid_argument("Payload path contains invalid Unicode.");
    }
    std::string encoded(static_cast<std::size_t>(requiredLength), '\0');
    if (WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            value.data(),
            valueLength,
            encoded.data(),
            requiredLength,
            nullptr,
            nullptr) != requiredLength)
    {
        throw std::invalid_argument("Payload path could not be encoded as UTF-8.");
    }
    return encoded;
}

bool EqualsOrdinalIgnoreCase(
    std::wstring_view left,
    std::wstring_view right) noexcept
{
    if (left.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)())
        || right.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
    {
        return false;
    }
    return CompareStringOrdinal(
               left.data(),
               static_cast<int>(left.size()),
               right.data(),
               static_cast<int>(right.size()),
               TRUE)
        == CSTR_EQUAL;
}

bool IsReservedDeviceName(std::wstring_view component) noexcept
{
    const std::size_t dot = component.find(L'.');
    std::wstring base(component.substr(0, dot));
    std::transform(base.begin(), base.end(), base.begin(), [](wchar_t value) {
        return static_cast<wchar_t>(std::towupper(value));
    });
    if (base == L"CON" || base == L"PRN" || base == L"AUX" || base == L"NUL"
        || base == L"CONIN$" || base == L"CONOUT$" || base == L"CLOCK$")
    {
        return true;
    }
    if (base.size() == 4
        && (base.starts_with(L"COM") || base.starts_with(L"LPT"))
        && base[3] >= L'1' && base[3] <= L'9')
    {
        return true;
    }
    return false;
}

void ValidatePayloadComponent(std::wstring_view component)
{
    if (component.empty())
    {
        throw std::invalid_argument("Payload path contains an empty component.");
    }
    if (component == L"." || component == L"..")
    {
        throw std::invalid_argument("Payload path contains a traversal component.");
    }
    if (component.back() == L'.' || component.back() == L' ')
    {
        throw std::invalid_argument(
            "Payload path component ends with a dot or space.");
    }
    if (IsReservedDeviceName(component))
    {
        throw std::invalid_argument(
            "Payload path contains a reserved Windows device name.");
    }
    constexpr std::wstring_view InvalidCharacters = LR"(<>:"|?*)";
    for (const wchar_t character : component)
    {
        if (character < L' ' || InvalidCharacters.find(character) != std::wstring::npos)
        {
            throw std::invalid_argument(
                "Payload path contains a character Windows cannot safely create.");
        }
    }
}

bool HasDotComponent(const std::filesystem::path& path)
{
    for (const std::filesystem::path& component : path.relative_path())
    {
        if (component == L"." || component == L".." || component.empty())
        {
            return true;
        }
    }
    return false;
}

std::filesystem::path NormalizeLogicalAbsolutePath(
    const std::filesystem::path& path)
{
    if (path.empty() || !path.is_absolute())
    {
        throw std::invalid_argument("Installer path must be canonical and absolute.");
    }

    std::filesystem::path logical = path;
    while (logical.has_relative_path() && logical.filename().empty())
    {
        logical = logical.parent_path();
    }
    if (HasDotComponent(logical) || logical.lexically_normal() != logical)
    {
        throw std::invalid_argument("Installer path must be canonical and absolute.");
    }
    return logical;
}

std::filesystem::path WeaklyCanonicalAbsolute(
    const std::filesystem::path& path)
{
    const std::filesystem::path logical = NormalizeLogicalAbsolutePath(path);
    std::error_code error;
    const std::filesystem::path canonical =
        std::filesystem::weakly_canonical(logical, error);
    if (error || canonical.empty() || !canonical.is_absolute())
    {
        throw std::invalid_argument("Installer path could not be canonicalized.");
    }
    return canonical;
}

bool PathsEqualIgnoreCase(
    const std::filesystem::path& left,
    const std::filesystem::path& right) noexcept
{
    try
    {
        return EqualsOrdinalIgnoreCase(left.native(), right.native());
    }
    catch (...)
    {
        return false;
    }
}

enum class DirectoryInspection
{
    Missing,
    NormalDirectory,
    Unsafe,
};

DirectoryInspection InspectDirectory(const std::filesystem::path& path) noexcept
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
            ? DirectoryInspection::Missing
            : DirectoryInspection::Unsafe;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0
        || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        return DirectoryInspection::Unsafe;
    }
    return DirectoryInspection::NormalDirectory;
}

bool IsDecimalIdentifier(std::wstring_view value) noexcept
{
    if (value.empty())
    {
        return false;
    }
    bool hasNonZeroDigit = false;
    for (const wchar_t character : value)
    {
        if (character < L'0' || character > L'9')
        {
            return false;
        }
        hasNonZeroDigit = hasNonZeroDigit || character != L'0';
    }
    return hasNonZeroDigit;
}

bool HasGeneratedDirectoryName(
    std::wstring_view name,
    std::wstring_view prefix) noexcept
{
    if (!name.starts_with(prefix))
    {
        return false;
    }
    const std::wstring_view suffix = name.substr(prefix.size());
    const std::size_t separator = suffix.find(L'-');
    return separator != std::wstring_view::npos
        && suffix.find(L'-', separator + 1) == std::wstring_view::npos
        && IsDecimalIdentifier(suffix.substr(0, separator))
        && IsDecimalIdentifier(suffix.substr(separator + 1));
}

bool IsLexicallyWithin(
    const std::filesystem::path& root,
    const std::filesystem::path& candidate) noexcept
{
    auto rootIterator = root.begin();
    auto candidateIterator = candidate.begin();
    for (; rootIterator != root.end(); ++rootIterator, ++candidateIterator)
    {
        if (candidateIterator == candidate.end()
            || !EqualsOrdinalIgnoreCase(
                rootIterator->native(),
                candidateIterator->native()))
        {
            return false;
        }
    }
    return candidateIterator != candidate.end();
}
}

std::filesystem::path NormalizePayloadPath(std::string_view relativePathUtf8)
{
    if (relativePathUtf8.empty())
    {
        throw std::invalid_argument("Payload path must not be empty.");
    }
    if (relativePathUtf8.size() > 32 * 1024)
    {
        throw std::invalid_argument("Payload path is too long.");
    }
    if (relativePathUtf8.find('\0') != std::string_view::npos)
    {
        throw std::invalid_argument("Payload path contains an embedded NUL.");
    }
    if (IsSeparator(relativePathUtf8.front()))
    {
        throw std::invalid_argument("Payload path must be relative, not rooted.");
    }
    if (relativePathUtf8.size() >= 2
        && relativePathUtf8[1] == ':'
        && ((relativePathUtf8[0] >= 'A' && relativePathUtf8[0] <= 'Z')
            || (relativePathUtf8[0] >= 'a' && relativePathUtf8[0] <= 'z')))
    {
        throw std::invalid_argument("Payload path must not be drive-qualified.");
    }

    std::filesystem::path result;
    std::size_t componentStart = 0;
    while (componentStart < relativePathUtf8.size())
    {
        std::size_t componentEnd = componentStart;
        while (componentEnd < relativePathUtf8.size()
            && !IsSeparator(relativePathUtf8[componentEnd]))
        {
            ++componentEnd;
        }
        const std::string_view encodedComponent = relativePathUtf8.substr(
            componentStart,
            componentEnd - componentStart);
        const std::wstring component = DecodeUtf8(encodedComponent);
        ValidatePayloadComponent(component);
        result /= component;

        if (componentEnd == relativePathUtf8.size())
        {
            break;
        }
        componentStart = componentEnd + 1;
        if (componentStart == relativePathUtf8.size()
            || IsSeparator(relativePathUtf8[componentStart]))
        {
            throw std::invalid_argument(
                "Payload path contains an empty component.");
        }
    }

    if (result.empty() || result.is_absolute() || result.has_root_path())
    {
        throw std::invalid_argument("Payload path is not a safe relative path.");
    }
    return result.lexically_normal();
}

std::string EncodePayloadPathUtf8(const std::filesystem::path& relativePath)
{
    if (relativePath.empty() || relativePath.is_absolute()
        || relativePath.has_root_path())
    {
        throw std::invalid_argument("Payload path must be relative before encoding.");
    }

    std::string encoded;
    for (const std::filesystem::path& component : relativePath)
    {
        if (!encoded.empty())
        {
            encoded.push_back('/');
        }
        const std::wstring value = component.native();
        ValidatePayloadComponent(value);
        encoded += EncodeUtf8(value);
    }
    static_cast<void>(NormalizePayloadPath(encoded));
    return encoded;
}

std::filesystem::path ResolvePayloadPath(
    const std::filesystem::path& stagingRoot,
    std::string_view relativePathUtf8)
{
    const std::filesystem::path canonicalRoot =
        WeaklyCanonicalAbsolute(stagingRoot);
    const std::filesystem::path relative =
        NormalizePayloadPath(relativePathUtf8);
    const std::filesystem::path resolved =
        (canonicalRoot / relative).lexically_normal();
    if (!IsLexicallyWithin(canonicalRoot, resolved))
    {
        throw std::invalid_argument("Payload path escapes the staging directory.");
    }
    return resolved;
}

std::filesystem::path GetExpectedInstallRoot(
    const std::filesystem::path& localAppData)
{
    const std::filesystem::path canonicalLocalAppData =
        WeaklyCanonicalAbsolute(localAppData);
    return (canonicalLocalAppData / L"Programs" / ProductInstallDirectoryName)
        .lexically_normal();
}

bool IsSafeInstallRoot(
    const std::filesystem::path& candidate,
    const std::filesystem::path& localAppData) noexcept
{
    const std::optional<InstallerOwnedDirectoryKind> kind =
        ClassifyInstallerOwnedDirectory(candidate, localAppData);
    return kind == InstallerOwnedDirectoryKind::InstallRoot;
}

void ValidateInstallRoot(
    const std::filesystem::path& candidate,
    const std::filesystem::path& localAppData)
{
    if (!IsSafeInstallRoot(candidate, localAppData))
    {
        throw std::invalid_argument(
            "Cleanup root is not the current user's AI Friends Next install directory.");
    }
}

std::optional<InstallerOwnedDirectoryKind> ClassifyInstallerOwnedDirectory(
    const std::filesystem::path& candidate,
    const std::filesystem::path& localAppData) noexcept
{
    try
    {
        const std::filesystem::path logicalCandidate =
            NormalizeLogicalAbsolutePath(candidate);
        const std::filesystem::path canonicalLocalAppData =
            WeaklyCanonicalAbsolute(localAppData);
        const std::filesystem::path logicalPrograms =
            canonicalLocalAppData / L"Programs";
        const std::filesystem::path logicalInstallRoot =
            logicalPrograms / ProductInstallDirectoryName;

        if (InspectDirectory(canonicalLocalAppData)
            != DirectoryInspection::NormalDirectory)
        {
            return std::nullopt;
        }

        std::optional<InstallerOwnedDirectoryKind> kind;
        if (PathsEqualIgnoreCase(logicalCandidate, logicalInstallRoot))
        {
            kind = InstallerOwnedDirectoryKind::InstallRoot;
        }
        else if (PathsEqualIgnoreCase(
                     logicalCandidate.parent_path(),
                     logicalPrograms))
        {
            const std::wstring name = logicalCandidate.filename().native();
            if (HasGeneratedDirectoryName(name, L".AIFriendsNext.install-"))
            {
                kind = InstallerOwnedDirectoryKind::InstallStaging;
            }
            else if (HasGeneratedDirectoryName(
                         name,
                         L".AIFriendsNext.backup-"))
            {
                kind = InstallerOwnedDirectoryKind::Backup;
            }
            else if (HasGeneratedDirectoryName(
                         name,
                         L".AIFriendsNext.remove-"))
            {
                kind = InstallerOwnedDirectoryKind::RemovalStaging;
            }
        }
        if (!kind.has_value())
        {
            return std::nullopt;
        }

        // LocalAppData itself is a trusted Known Folder and may be redirected.
        // Once resolved, neither Programs nor the owned target may cross a
        // reparse point. Missing directories remain valid for fresh install.
        if (InspectDirectory(logicalPrograms) == DirectoryInspection::Unsafe
            || InspectDirectory(logicalCandidate) == DirectoryInspection::Unsafe)
        {
            return std::nullopt;
        }

        const std::filesystem::path canonicalPrograms =
            WeaklyCanonicalAbsolute(logicalPrograms);
        const std::filesystem::path canonicalCandidate =
            WeaklyCanonicalAbsolute(logicalCandidate);
        if (!PathsEqualIgnoreCase(canonicalPrograms, logicalPrograms)
            || !PathsEqualIgnoreCase(canonicalCandidate, logicalCandidate)
            || !PathsEqualIgnoreCase(
                canonicalCandidate.parent_path(),
                canonicalPrograms))
        {
            return std::nullopt;
        }
        return kind;
    }
    catch (...)
    {
        return std::nullopt;
    }
}

InstallerOwnedDirectoryKind ValidateInstallerOwnedDirectory(
    const std::filesystem::path& candidate,
    const std::filesystem::path& localAppData)
{
    const std::optional<InstallerOwnedDirectoryKind> kind =
        ClassifyInstallerOwnedDirectory(candidate, localAppData);
    if (!kind.has_value())
    {
        throw std::invalid_argument(
            "Directory is not an installer-owned product directory.");
    }
    return *kind;
}
}
