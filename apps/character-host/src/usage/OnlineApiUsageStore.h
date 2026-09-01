#pragma once

#include "usage/OnlineApiUsage.h"

#include <filesystem>
#include <functional>

class OnlineApiUsageStore final
{
public:
    using RecordVisitor = std::function<void(const OnlineApiUsageRecord&)>;

    [[nodiscard]] static std::filesystem::path GetStorePath();
    explicit OnlineApiUsageStore(std::filesystem::path path = {});

    [[nodiscard]] bool Append(const OnlineApiUsageRecord& record) const noexcept;
    void VisitRecords(const RecordVisitor& visitor) const noexcept;

private:
    std::filesystem::path path_;
};

