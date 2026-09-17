#include "installer/PackageFormat.h"
#include "installer/PackageReader.h"
#include "installer/PackageWriter.h"
#include "installer/DeltaPackage.h"

#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
struct CommandLineOptions final
{
    std::filesystem::path stubPath;
    std::filesystem::path payloadRoot;
    std::filesystem::path outputPath;
    aifriends::installer::ProductVersion productVersion;
    std::optional<std::filesystem::path> releaseManifest;
    std::optional<std::filesystem::path> baseManifest;
};

void PrintUsage()
{
    std::wcerr
        << L"Usage: AIFriendsNextPackager.exe"
        << L" --stub <SetupStub.exe>"
        << L" --payload <staging-directory>"
        << L" --output <Setup.exe>"
        << L" --version <major.minor.patch[.revision]>"
        << L" [--release-manifest <release.aifrelease>] [--base-manifest <base.aifrelease>]\n"
        << L"       AIFriendsNextPackager.exe --verify <Setup.exe>\n"
        << L"       AIFriendsNextPackager.exe --manifest-version <release.aifrelease>\n";
}

std::wstring_view RequireValue(
    int argc,
    wchar_t* argv[],
    int& index,
    std::wstring_view option)
{
    if (index + 1 >= argc)
    {
        throw std::invalid_argument(
            "A Native Packager option is missing its value.");
    }
    ++index;
    const std::wstring_view value(argv[index]);
    if (value.empty() || value.starts_with(L"--"))
    {
        throw std::invalid_argument(
            "A Native Packager option has an invalid value.");
    }
    static_cast<void>(option);
    return value;
}

CommandLineOptions ParseCommandLine(int argc, wchar_t* argv[])
{
    std::optional<std::filesystem::path> stubPath;
    std::optional<std::filesystem::path> payloadRoot;
    std::optional<std::filesystem::path> outputPath;
    std::optional<aifriends::installer::ProductVersion> productVersion;
    std::optional<std::filesystem::path> releaseManifest;
    std::optional<std::filesystem::path> baseManifest;

    for (int index = 1; index < argc; ++index)
    {
        const std::wstring_view option(argv[index]);
        if (option == L"--stub" && !stubPath.has_value())
        {
            stubPath = RequireValue(argc, argv, index, option);
        }
        else if (option == L"--payload" && !payloadRoot.has_value())
        {
            payloadRoot = RequireValue(argc, argv, index, option);
        }
        else if (option == L"--output" && !outputPath.has_value())
        {
            outputPath = RequireValue(argc, argv, index, option);
        }
        else if (option == L"--version" && !productVersion.has_value())
        {
            productVersion = aifriends::installer::ParseProductVersion(
                RequireValue(argc, argv, index, option));
        }
        else if (option == L"--release-manifest" && !releaseManifest.has_value())
        {
            releaseManifest = RequireValue(argc, argv, index, option);
        }
        else if (option == L"--base-manifest" && !baseManifest.has_value())
        {
            baseManifest = RequireValue(argc, argv, index, option);
        }
        else
        {
            throw std::invalid_argument(
                "Native Packager received an unknown or duplicate option.");
        }
    }

    if (!stubPath.has_value() || !payloadRoot.has_value()
        || !outputPath.has_value() || !productVersion.has_value())
    {
        throw std::invalid_argument(
            "Native Packager requires --stub, --payload, --output, and --version.");
    }
    if (baseManifest && !releaseManifest)
        throw std::invalid_argument("Delta packaging requires --release-manifest for the next release baseline.");
    return CommandLineOptions{
        *stubPath,
        *payloadRoot,
        *outputPath,
        *productVersion,
        releaseManifest,
        baseManifest};
}
}

int wmain(int argc, wchar_t* argv[])
{
    try
    {
        if (argc == 3 && std::wstring_view(argv[1]) == L"--manifest-version")
        {
            const auto manifest = aifriends::installer::ReadReleaseManifest(argv[2]);
            std::wcout << aifriends::installer::FormatProductVersion(
                manifest.version, manifest.version.revision != 0) << L'\n';
            return 0;
        }
        if (argc == 3 && std::wstring_view(argv[1]) == L"--verify")
        {
            const auto reader = aifriends::installer::PackageReader::Open(argv[2]);
            reader.VerifyPayload();
            const auto release = aifriends::installer::InspectReleasePackage(reader);
            std::wcout << L"Package verified: " << argv[2] << L'\n'
                << L"Product version: "
                << aifriends::installer::FormatProductVersion(reader.Version()) << L'\n'
                << L"Payload files: " << reader.Entries().size() << L'\n'
                << L"Payload bytes: " << reader.TotalPayloadBytes() << L'\n';
            if (release)
            {
                std::wcout << L"Package kind: " << (release->base ? L"delta" : L"full") << L'\n';
                if (release->base)
                    std::wcout << L"Required base version: " << aifriends::installer::FormatProductVersion(
                        release->base->version, release->base->version.revision != 0) << L'\n';
            }
            return 0;
        }
        const CommandLineOptions options = ParseCommandLine(argc, argv);
        aifriends::installer::PackageWriteResult result;
        if (options.releaseManifest)
        {
            const auto release = aifriends::installer::WriteReleasePackage(
                options.stubPath, options.payloadRoot, options.outputPath,
                options.productVersion, *options.releaseManifest, options.baseManifest);
            result = release.package;
            std::wcout << L"Package kind: " << (options.baseManifest ? L"delta" : L"full") << L'\n'
                << L"Release manifest: " << *options.releaseManifest << L'\n'
                << L"Added or changed files: " << release.addedOrChangedFiles << L'\n'
                << L"Removed files: " << release.removedFiles << L'\n'
                << L"Unchanged files omitted: " << release.unchangedFiles << L'\n';
        }
        else
        {
            result = aifriends::installer::WriteSelfExtractingPackage(
                options.stubPath,
                options.payloadRoot,
                options.outputPath,
                options.productVersion);
        }
        std::wcout
            << L"Package created: " << options.outputPath << L'\n'
            << L"Product version: "
            << aifriends::installer::FormatProductVersion(
                result.productVersion,
                true)
            << L'\n'
            << L"Payload files: " << result.entryCount << L'\n'
            << L"Payload bytes: " << result.totalPayloadBytes << L'\n'
            << L"Setup bytes: " << result.outputBytes << L'\n'
            << L"Package format: " << aifriends::installer::PackageFormatVersion << L'\n'
            << L"Completed package and payload hashes verified before publication.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << "AIFriendsNextPackager failed: "
                  << exception.what() << '\n';
        PrintUsage();
        return 1;
    }
}
