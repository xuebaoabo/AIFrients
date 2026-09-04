#include "installer/PackageFormat.h"
#include "installer/PackageWriter.h"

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
};

void PrintUsage()
{
    std::wcerr
        << L"Usage: AIFriendsNextPackager.exe"
        << L" --stub <SetupStub.exe>"
        << L" --payload <staging-directory>"
        << L" --output <Setup.exe>"
        << L" --version <major.minor.patch[.revision]>\n";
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
    return CommandLineOptions{
        *stubPath,
        *payloadRoot,
        *outputPath,
        *productVersion};
}
}

int wmain(int argc, wchar_t* argv[])
{
    try
    {
        const CommandLineOptions options = ParseCommandLine(argc, argv);
        const aifriends::installer::PackageWriteResult result =
            aifriends::installer::WriteSelfExtractingPackage(
                options.stubPath,
                options.payloadRoot,
                options.outputPath,
                options.productVersion);
        std::wcout
            << L"Package created: " << options.outputPath << L'\n'
            << L"Product version: "
            << aifriends::installer::FormatProductVersion(
                result.productVersion,
                true)
            << L'\n'
            << L"Payload files: " << result.entryCount << L'\n'
            << L"Payload bytes: " << result.totalPayloadBytes << L'\n';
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
