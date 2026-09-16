#pragma once

#include <filesystem>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

struct RuntimeDiagnosticsContext;

// UI-thread capture of existing diagnostic results; bounded ZIP writing occurs
// on a worker holding only an immutable whitelist payload, never runtime refs.
class DiagnosticSupportBundle final
{
public:
    static constexpr std::size_t MaximumBundleBytes = 2 * 1024 * 1024;
    ~DiagnosticSupportBundle();
    [[nodiscard]] std::string Begin(const std::filesystem::path& parent, const RuntimeDiagnosticsContext& context);
    [[nodiscard]] std::string Status(std::string_view jobId) const;
private:
    struct Job;
    std::shared_ptr<Job> job_;
};
