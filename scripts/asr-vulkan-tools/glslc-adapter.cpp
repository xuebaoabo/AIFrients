// Build-time CLI adapter for Khronos glslang; no effect on the shipped runtime.
#include <Windows.h>
#include <process.h>
#include <filesystem>
#include <string>
#include <vector>

int wmain(int argc, wchar_t** argv)
{
    wchar_t executable[32768]{};
    if (!GetModuleFileNameW(nullptr, executable, 32768)) return 1;
    const auto compiler = std::filesystem::path(executable).parent_path().parent_path()
        / L"glslang/bin/glslang.exe";
    std::vector<std::wstring> arguments{compiler.wstring(), L"--quiet", L"--preamble-text",
        L"\"#extension GL_GOOGLE_include_directive : enable\""};
    for (int i = 1; i < argc; ++i)
    {
        const std::wstring argument = argv[i];
        if (argument == L"-fshader-stage=compute")
        { arguments.push_back(L"-S"); arguments.push_back(L"comp"); }
        else if (argument.rfind(L"--target-env=", 0) == 0)
        { arguments.push_back(L"--target-env"); arguments.push_back(argument.substr(13)); }
        else if (argument == L"-MD") continue;
        else if (argument == L"-MF" && i + 1 < argc)
        { arguments.push_back(L"--depfile"); arguments.push_back(argv[++i]); }
        else arguments.push_back(argument);
    }
    std::vector<const wchar_t*> pointers;
    for (const auto& argument : arguments) pointers.push_back(argument.c_str());
    pointers.push_back(nullptr);
    const auto code = _wspawnv(_P_WAIT, compiler.c_str(), pointers.data());
    return code < 0 ? 1 : static_cast<int>(code);
}
