#pragma once

#include "character/ChibiEmotionComposition.h"

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

// A session-only selection. The caller continues sampling the live expression
// underneath it, so ending a preview returns to the current companion state.
class ChibiEmotionPreviewController final
{
public:
    using Clock = std::chrono::steady_clock;
    inline static constexpr auto PreviewDuration = std::chrono::seconds(8);

    struct Selection final
    {
        CharacterExpression expression = CharacterExpression::Idle;
        // nullopt follows the expression's symbol; None explicitly hides it.
        std::optional<CharacterEffect> effectOverride;
        bool held = false;

        bool operator==(const Selection&) const = default;
    };

    struct Snapshot final
    {
        std::optional<Selection> applied;
        unsigned remainingSeconds = 0;
        bool ended = false;

        bool operator==(const Snapshot&) const = default;
    };

    [[nodiscard]] bool Apply(CharacterExpression expression,
        std::optional<CharacterEffect> effectOverride, bool hold,
        Clock::time_point now) noexcept
    {
        if (FindCharacterExpression(expression) == nullptr
            || (effectOverride && !IsValidEffect(*effectOverride)))
            return false;

        selection_ = Selection{expression, effectOverride, hold};
        ended_ = false;
        started_ = now;
        // Avoid overflowing time_point near its representable upper limit.
        const auto latestStart = Clock::time_point::max() - PreviewDuration;
        deadline_ = now > latestStart ? Clock::time_point::max() : now + PreviewDuration;
        return true;
    }

    [[nodiscard]] std::optional<Selection> Sample(Clock::time_point now) noexcept
    {
        if (!selection_ || now < started_) return std::nullopt;
        if (!selection_->held && now >= deadline_)
        {
            Restore();
            return std::nullopt;
        }
        return selection_;
    }

    [[nodiscard]] bool IsActive(Clock::time_point now) noexcept
    {
        return Sample(now).has_value();
    }

    [[nodiscard]] Snapshot GetSnapshot(Clock::time_point now) noexcept
    {
        const auto applied = Sample(now);
        unsigned remainingSeconds = 0;
        if (applied && !applied->held)
        {
            // Sample guarantees started_ <= now < deadline_, so subtraction
            // stays within PreviewDuration even near either clock limit.
            remainingSeconds = static_cast<unsigned>(
                std::chrono::ceil<std::chrono::seconds>(deadline_ - now).count());
        }
        return {applied, remainingSeconds, ended_};
    }

    [[nodiscard]] static std::wstring DescribeSnapshot(
        const Snapshot& snapshot, bool effectsEnabled)
    {
        if (!snapshot.applied)
        {
            std::wstring text = snapshot.ended
                ? L"当前小棉：组合已结束，已恢复自动表情与符号。"
                : L"当前小棉：尚未开始，自动表情与符号。";
            if (!effectsEnabled) text += L" 符号被全局关闭。";
            return text;
        }

        const auto& selection = *snapshot.applied;
        std::wstring text = L"当前小棉：";
        text += selection.held ? L"已保持" : L"试用剩余 "
            + std::to_wstring(snapshot.remainingSeconds) + L" 秒";
        text += L" · ";
        const auto* expression = FindCharacterExpression(selection.expression);
        text += expression ? expression->label : L"未知表情";
        text += L"；符号：";
        if (!selection.effectOverride)
        {
            text += L"自动（";
            text += EffectLabel(GetChibiEmotionComposition(selection.expression).effect);
            text += L"）";
        }
        else if (*selection.effectOverride == CharacterEffect::None)
            text += L"隐藏";
        else
            text += EffectLabel(*selection.effectOverride);
        if (!effectsEnabled) text += L"（全局关闭，表情仍有效）";
        return text;
    }

    void Restore() noexcept
    {
        if (selection_) ended_ = true;
        selection_.reset();
        started_ = {};
        deadline_ = {};
    }

    void Reset() noexcept
    {
        Restore();
        ended_ = false;
    }

private:
    [[nodiscard]] static constexpr std::wstring_view EffectLabel(
        CharacterEffect effect) noexcept
    {
        switch (effect)
        {
        case CharacterEffect::None: return L"无符号";
        case CharacterEffect::Blush: return L"脸红";
        case CharacterEffect::Sweat: return L"汗滴";
        case CharacterEffect::Hearts: return L"爱心";
        case CharacterEffect::Anger: return L"生气";
        case CharacterEffect::Sleep: return L"困意";
        case CharacterEffect::Sparkle: return L"闪光";
        case CharacterEffect::Thought: return L"思绪";
        case CharacterEffect::Tears: return L"泪花";
        default: return L"未知符号";
        }
    }

    [[nodiscard]] static constexpr bool IsValidEffect(CharacterEffect effect) noexcept
    {
        switch (effect)
        {
        case CharacterEffect::None:
        case CharacterEffect::Blush:
        case CharacterEffect::Sweat:
        case CharacterEffect::Hearts:
        case CharacterEffect::Anger:
        case CharacterEffect::Sleep:
        case CharacterEffect::Sparkle:
        case CharacterEffect::Thought:
        case CharacterEffect::Tears:
            return true;
        default:
            return false;
        }
    }

    std::optional<Selection> selection_;
    Clock::time_point started_{};
    Clock::time_point deadline_{};
    bool ended_ = false;
};
