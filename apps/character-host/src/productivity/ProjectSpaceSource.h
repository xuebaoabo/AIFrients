#pragma once

#include "productivity/ProjectSpaceStore.h"

#include <string_view>

// Short-lived current-record projection. Project storage retains references,
// not source bodies. Metadata-only replaced identities have empty text/token.
struct ProjectSpaceSource final
{
    ProjectSourceReference reference;
    std::wstring text;
    bool completed = false;
    std::wstring stateLabel;
};

// Local opaque fingerprint; its existing implementation remains in the
// project window translation unit. No certificate or credential access.
[[nodiscard]] std::wstring ComputeProjectSpaceSourceVersion(
    std::wstring_view created, std::wstring_view updated, std::wstring_view text,
    bool completed, std::uint64_t due = 0) noexcept;
