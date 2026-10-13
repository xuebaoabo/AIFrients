#pragma once

#include <atomic>

namespace aifriends::platform
{
namespace detail
{
inline std::atomic<bool> processIsolated{false};
}

// Selected once, before constructing application services. This process can
// never opt back into real credentials, system settings or network services.
inline void EnableProcessIsolation() noexcept
{
    detail::processIsolated.store(true, std::memory_order_release);
}

[[nodiscard]] inline bool IsProcessIsolated() noexcept
{
    return detail::processIsolated.load(std::memory_order_acquire);
}
}
