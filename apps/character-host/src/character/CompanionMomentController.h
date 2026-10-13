#pragma once
#include "character/CharacterVisualState.h"
#include <array>
#include <chrono>
#include <string_view>

struct CompanionMomentSpec final
{
    std::string_view action;
    std::wstring_view label, text;
    CharacterExpression expression;
    CharacterEffect effect;
    std::chrono::seconds duration;
};
inline constexpr std::array CompanionMoments{
    CompanionMomentSpec{"interaction:encourage", L"给我打气", L"先做一小步就很好。我在这里陪你，一起慢慢来。", CharacterExpression::Happy, CharacterEffect::Hearts, std::chrono::seconds(6)},
    CompanionMomentSpec{"interaction:comfort", L"陪我缓缓", L"先缓一缓，我会安静陪着你。可以暂时不急着做决定。", CharacterExpression::Smile, CharacterEffect::Hearts, std::chrono::seconds(6)},
    CompanionMomentSpec{"interaction:goodnight", L"道声晚安", L"辛苦啦。愿你今晚睡得安稳，明天再继续。", CharacterExpression::Sleepy, CharacterEffect::Sleep, std::chrono::seconds(6)}
};
// Local presentation only. No model, speech, routine or persisted state.
class CompanionMomentController final
{
public:
    using Clock = std::chrono::steady_clock;
    static constexpr const CompanionMomentSpec* Find(std::string_view action) noexcept
    {
        for (const auto& spec : CompanionMoments) if (spec.action == action) return &spec;
        return nullptr;
    }
    bool Start(std::string_view action, Clock::time_point now) noexcept
    {
        const auto* spec = Find(action);
        if (!spec || (active_ && now < started_)
            || now > Clock::time_point::max() - spec->duration) return false;
        active_ = spec; started_ = now; deadline_ = now + spec->duration;
        return true;
    }
    const CompanionMomentSpec* Sample(Clock::time_point now) const noexcept
    { return active_ && now >= started_ && now < deadline_ ? active_ : nullptr; }
    bool Tick(Clock::time_point now, bool permitted = true) noexcept
    { return active_ && (!permitted || now >= deadline_) ? Cancel() : false; }
    bool Cancel() noexcept
    { const bool existed = active_ != nullptr; active_ = nullptr; return existed; }
    std::chrono::milliseconds Remaining(Clock::time_point now) const noexcept
    { return Sample(now) ? std::chrono::duration_cast<std::chrono::milliseconds>(deadline_ - now) : std::chrono::milliseconds::zero(); }
private:
    const CompanionMomentSpec* active_ = nullptr;
    Clock::time_point started_{}, deadline_{};
};
