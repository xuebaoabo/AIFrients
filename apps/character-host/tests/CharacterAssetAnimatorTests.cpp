#include "character/CharacterAssetAnimator.h"
#include "character/CharacterRoamController.h"
#include "character/CharacterWalkingProfile.h"
#include "character/CharacterAppearanceCatalog.h"

#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
using Animator = CharacterAssetAnimator;
using Kind = CharacterAnimationKind;
using Clock = Animator::Clock;
using namespace std::chrono_literals;
const Clock::time_point Start{10s};
const std::filesystem::path CreamRoot =
    L"assets/characters/xiaomian/character_pack_v03/cream_knit_v1";
const std::filesystem::path CreamExpressionRoot =
    L"assets/characters/xiaomian/cream_knit_comfyui_v1";

struct Results
{
    int checks = 0;
    int failures = 0;

    void Expect(bool condition, std::string_view name)
    {
        ++checks;
        if (!condition)
        {
            ++failures;
            std::cerr << "FAILED: " << name << '\n';
        }
    }
};

const CharacterAnimationClip& Clip(const CharacterDefinition& definition, Kind kind)
{
    const auto* clip = definition.FindAnimationClip(kind, CharacterExpression::Idle);
    if (!clip) throw std::runtime_error("Expected cream-knit animation clip is missing");
    return *clip;
}

std::filesystem::path EffectivePath(
    const CharacterDefinition& definition, const CharacterAnimationFrame& frame)
{
    return frame.relativePath.value_or(definition.GetAssetRelativePath(CharacterExpression::Idle));
}

std::filesystem::path YawPath(int yaw)
{
    if (yaw == 0 || yaw == 360) return CreamRoot / L"idle.png";
    auto number = std::to_wstring(yaw);
    number.insert(0, 3 - number.size(), L'0');
    return CreamRoot / L"turn" / (L"turn_yaw_" + number + L".png");
}

bool IsFrame(const std::optional<Animator::Frame>& frame,
    const CharacterAnimationClip& clip, std::size_t index)
{
    return frame && frame->clip == &clip && frame->index == index;
}

void VerifyExpressionFirstDefinition(Results& results)
{
    const auto cream = CharacterDefinition::CreateXiaomian(L"cream_knit_v1");
    results.Expect(cream.GetAnimationClips().empty(),
        "normal cream interaction disables experimental full-frame animations");

    Animator animator;
    for (const auto kind : {Kind::Blink, Kind::WalkLeft, Kind::WalkRight,
        Kind::TurnClockwise, Kind::TurnCounterclockwise, Kind::Speaking})
    {
        animator.StartPreview(kind, Start);
        results.Expect(!animator.SamplePreview(cream, Start + 100ms),
            "an old preview command cannot display an experimental cream frame");
    }
    results.Expect(!animator.SampleSpeech(cream, Start, true, 0.1f),
        "ordinary speech does not replace the expression with a full-body mouth frame");

    const std::array expressions{
        std::pair{CharacterExpression::Smile, L"smile.png"},
        std::pair{CharacterExpression::Happy, L"happy.png"},
        std::pair{CharacterExpression::Shy, L"shy.png"},
        std::pair{CharacterExpression::Thinking, L"thinking.png"},
        std::pair{CharacterExpression::Surprised, L"surprised.png"},
        std::pair{CharacterExpression::Sad, L"sad.png"},
        std::pair{CharacterExpression::Sleepy, L"sleepy.png"},
        std::pair{CharacterExpression::Wink, L"wink.png"},
        std::pair{CharacterExpression::Starry, L"starry.png"},
        std::pair{CharacterExpression::Curious, L"question.png"}};
    for (const auto& [expression, filename] : expressions)
    {
        results.Expect(cream.GetAssetRelativePath(expression) == CreamExpressionRoot / filename,
            "cream emotions resolve to the generated ComfyUI expression set");
    }
    const auto winter = CharacterDefinition::CreateXiaomian(L"winter_v1");
    for (const auto& [expression, filename] : expressions)
    {
        results.Expect(winter.GetAssetRelativePath(expression)
            == std::filesystem::path(L"assets/characters/xiaomian/winter_comfyui_v1") / filename,
            "winter emotions use their own face edits and never borrow cream clothing");
    }
    const auto christmas = CharacterDefinition::CreateXiaomian(L"christmas_v1");
    for (const auto& [expression, filename] : expressions)
    {
        results.Expect(christmas.GetAssetRelativePath(expression)
            == std::filesystem::path(L"assets/characters/xiaomian/christmas_comfyui_v1") / filename,
            "Christmas emotions use their own facial edits");
    }
    for (const auto theme : {L"pajamas_v1", L"academy_v1", L"future_v1"})
    {
        const auto other = CharacterDefinition::CreateXiaomian(theme);
        for (const auto& [expression, filename] : expressions)
        {
            (void)filename;
            results.Expect(other.GetAssetRelativePath(expression)
                == other.GetAssetRelativePath(CharacterExpression::Idle),
                "outfits without new emotion artwork retain their own idle image");
        }
    }
    const auto chibi = CharacterDefinition::CreateXiaomian(L"chibi_v1");
    const std::array fallbackExpressions{
        std::pair{CharacterExpression::Sad, CharacterExpression::Thinking},
        std::pair{CharacterExpression::Sleepy, CharacterExpression::Idle},
        std::pair{CharacterExpression::Wink, CharacterExpression::Smile},
        std::pair{CharacterExpression::Starry, CharacterExpression::Happy},
        std::pair{CharacterExpression::Curious, CharacterExpression::Thinking}};
    for (const auto& [expression, fallback] : fallbackExpressions)
        results.Expect(chibi.GetAssetRelativePath(expression) == chibi.GetAssetRelativePath(fallback),
            "classic artwork uses a suitable same-outfit emotion fallback");

    for (const auto appearance : {L"cream_knit_v1", L"winter_v1", L"christmas_v1",
        L"pajamas_v1", L"academy_v1", L"future_v1", L"chibi_v1", L"walk_3d_trial_v1"})
    {
        const auto definition = CharacterDefinition::CreateXiaomian(appearance);
        results.Expect(definition.GetExpressionAssets().size() == 28,
            "every appearance can resolve all 28 expression states");
        std::set<CharacterExpression> registered;
        for (const auto& asset : definition.GetExpressionAssets())
            results.Expect(registered.insert(asset.expression).second,
                "an appearance registers each expression exactly once");
        for (const auto& info : CharacterExpressions)
        {
            if (info.expression <= CharacterExpression::Curious) continue;
            if (std::wstring_view(appearance) == L"cream_knit_v1"
                || std::wstring_view(appearance) == L"winter_v1"
                || std::wstring_view(appearance) == L"christmas_v1")
            {
                auto name = std::wstring(appearance);
                name.resize(name.size() - 3);
                const auto expected = std::filesystem::path(L"assets/characters/xiaomian")
                    / (name + L"_expressions_v2") / (std::string(info.id) + ".png");
                results.Expect(definition.GetAssetRelativePath(info.expression) == expected,
                    "each new emotion uses its own outfit's expansion artwork");
            }
            else
                results.Expect(definition.GetAssetRelativePath(info.expression)
                    == definition.GetAssetRelativePath(info.fallback),
                    "an unsupported emotion uses only its appearance's own fallback artwork");
        }
    }
}

void VerifyRegistration(const CharacterDefinition& cream, Results& results)
{
    std::set<std::filesystem::path> expected{
        CreamRoot / L"blink/idle_blink_half.png",
        CreamRoot / L"blink/idle_blink_closed.png"};
    for (const auto name : {L"mbp", L"aa", L"e", L"i", L"o", L"u", L"fv", L"sz", L"sh", L"l"})
        expected.insert(CreamRoot / L"mouth" / (std::wstring(L"mouth_") + name + L".png"));
    for (int yaw = 15; yaw < 360; yaw += 15) expected.insert(YawPath(yaw));
    for (const auto direction : {L"left", L"right"})
        for (int frame = 1; frame <= 8; ++frame)
            expected.insert(CreamRoot / L"walk" /
                (std::wstring(L"walk_") + direction + L"_0" + std::to_wstring(frame) + L".png"));

    std::set<std::filesystem::path> actual;
    std::set<Kind> kinds;
    for (const auto& clip : cream.GetAnimationClips())
    {
        results.Expect(kinds.insert(clip.GetKind()).second, "animation kinds are unique");
        results.Expect(clip.GetBaseExpression() == CharacterExpression::Idle,
            "full-frame assets have the matching idle base");
        for (const auto& frame : clip.GetFrames())
            if (frame.relativePath) actual.insert(*frame.relativePath);
    }
    results.Expect(expected.size() == 51 && actual == expected,
        "all 51 user PNG targets are reachable, with no unintended source substitution");
    results.Expect(kinds.size() == 10, "cream exposes blink, two walks, six turns and the mouth bank");

    bool foundHalf = false;
    bool foundClosed = false;
    for (const auto& pose : cream.GetPoseAssets())
    {
        if (pose.pose == CharacterPose::EyesHalf)
            foundHalf = pose.relativePath == CreamRoot / L"eyes_half.png";
        if (pose.pose == CharacterPose::EyesClosed)
            foundClosed = pose.relativePath == CreamRoot / L"happy.png";
    }
    results.Expect(foundHalf && foundClosed, "static eye previews retain the original expression artwork");
    for (const auto theme : {L"winter_v1", L"pajamas_v1", L"academy_v1", L"christmas_v1", L"future_v1"})
    {
        const auto other = CharacterDefinition::CreateXiaomian(theme);
        results.Expect(other.GetAnimationClips().empty(), "single-image outfits do not borrow cream animations");
    }
    const auto chibi = CharacterDefinition::CreateXiaomian(L"chibi_v1");
    results.Expect(chibi.GetAnimationClips().size() == 3, "the original chibi clip set is preserved");
    for (const auto& clip : chibi.GetAnimationClips())
        for (const auto& frame : clip.GetFrames())
            results.Expect(!frame.relativePath || frame.relativePath->parent_path().filename() == L"chibi_v1",
                "the original chibi animation keeps its own artwork");
}

void VerifyDirectionalWalkingRegistration(Results& results)
{
    const auto directional = CharacterDefinition::CreateXiaomian(L"cream_knit_v1", false, true);
    const auto combined = CharacterDefinition::CreateXiaomian(L"cream_knit_v1", true, true);
    const auto experimental = CharacterDefinition::CreateXiaomian(L"cream_knit_v1", true);
    const auto root = CreamRoot / L"walk_8dir_v1";
    constexpr std::array durations{185ms, 175ms, 165ms, 185ms, 185ms, 175ms, 165ms, 185ms};
    constexpr std::array directions{
        std::pair{Kind::WalkFront, L"front"},
        std::pair{Kind::WalkFrontLeft, L"front_left"},
        std::pair{Kind::WalkLeft, L"left"},
        std::pair{Kind::WalkBackLeft, L"back_left"},
        std::pair{Kind::WalkBack, L"back"},
        std::pair{Kind::WalkBackRight, L"back_right"},
        std::pair{Kind::WalkRight, L"right"},
        std::pair{Kind::WalkFrontRight, L"front_right"}};
    std::set<Kind> walkingKinds;
    std::set<std::filesystem::path> paths;
    results.Expect(directional.GetAnimationClips().size() == directions.size(),
        "directional walking alone registers exactly eight clips");
    results.Expect(directional.GetWalkTimingPolicy() == CharacterWalkTimingPolicy::AuthoredFrameDurations
        && combined.GetWalkTimingPolicy() == CharacterWalkTimingPolicy::AuthoredFrameDurations
        && !directional.GetWalkingProfile() && !combined.GetWalkingProfile(),
        "the cream directional pack preserves landing rhythm without claiming a calibrated stride");
    for (const auto& [kind, token] : directions)
    {
        walkingKinds.insert(kind);
        const auto& clip = Clip(directional, kind);
        const auto& combinedClip = Clip(combined, kind);
        results.Expect(clip.GetBaseExpression() == CharacterExpression::Idle
            && clip.GetFrames().size() == 8 && clip.GetTotalDuration() == 1420ms,
            "each directional walk is one complete eight-frame idle-based loop");
        results.Expect(combinedClip.GetFrames().size() == clip.GetFrames().size(),
            "combined mode preserves the complete directional walk");
        if (clip.GetFrames().size() != durations.size()) continue;
        Animator preview;
        preview.StartPreview(kind, Start);
        auto boundary = 0ms;
        for (std::size_t index = 0; index < clip.GetFrames().size(); ++index)
        {
            const auto expected = root / (std::wstring(L"walk_") + token
                + L"_0" + std::to_wstring(index + 1) + L".png");
            const auto& frame = clip.GetFrames()[index];
            results.Expect(frame.relativePath == expected && frame.duration == durations[index],
                "each direction uses only its new pack frames in 01 through 08 order");
            if (frame.relativePath) paths.insert(*frame.relativePath);
            results.Expect(index < combinedClip.GetFrames().size()
                && combinedClip.GetFrames()[index].relativePath == expected
                && combinedClip.GetFrames()[index].duration == durations[index],
                "new directional artwork takes precedence over old experimental walking");
            results.Expect(clip.GetFrameIndex(boundary, CharacterAnimationPlayback::Loop) == index
                && clip.GetFrameIndex(boundary + durations[index] - 1ms,
                    CharacterAnimationPlayback::Loop) == index,
                "each cream phase owns its exact nonuniform time interval");
            results.Expect(IsFrame(preview.SamplePreview(directional, Start + boundary), clip, index)
                && IsFrame(preview.SamplePreview(directional, Start + boundary + durations[index] - 1ms),
                    clip, index),
                "manual preview preserves the landing and passing phase boundaries");
            boundary += durations[index];
        }
        results.Expect(clip.GetFrameIndex(1419ms, CharacterAnimationPlayback::Loop) == 7
            && clip.GetFrameIndex(1420ms, CharacterAnimationPlayback::Loop) == 0
            && clip.GetFrameIndex(1604ms, CharacterAnimationPlayback::Loop) == 0
            && clip.GetFrameIndex(1605ms, CharacterAnimationPlayback::Loop) == 1
            && !clip.GetFrameIndex(1420ms, CharacterAnimationPlayback::Once)
            && IsFrame(preview.SamplePreview(directional, Start + 1420ms), clip, 0),
            "every directional walk loops without repeating or skipping its contact frame");
        for (const auto legacyDuration : {60ms, 120ms, 250ms})
        {
            const auto playback = CreateCharacterRoamPlaybackClip(clip,
                directional.GetWalkingProfile(), legacyDuration, directional.GetWalkTimingPolicy());
            results.Expect(playback.GetTotalDuration() == clip.GetTotalDuration(),
                "automatic cream roaming has the same cycle duration as manual preview");
            auto roamBoundary = 0ms;
            for (std::size_t index = 0; index < durations.size(); ++index)
            {
                results.Expect(playback.GetFrames()[index].duration == durations[index]
                    && playback.GetFrames()[index].relativePath == clip.GetFrames()[index].relativePath
                    && playback.GetFrameIndex(roamBoundary, CharacterAnimationPlayback::Loop) == index
                    && playback.GetFrameIndex(roamBoundary + durations[index] - 1ms,
                        CharacterAnimationPlayback::Loop) == index,
                    "generic frame settings cannot flatten cream landing phases or change frame order");
                roamBoundary += durations[index];
            }
            results.Expect(playback.GetFrameIndex(1419ms, CharacterAnimationPlayback::Loop) == 7
                && playback.GetFrameIndex(1420ms, CharacterAnimationPlayback::Loop) == 0,
                "automatic cream roaming wraps at the same boundary as manual preview");
        }
    }
    results.Expect(paths.size() == 64,
        "eight directional walks reference 64 unique new PNG paths without runtime substitution");
    for (const auto kind : {Kind::Blink, Kind::Speaking, Kind::TurnClockwise,
        Kind::TurnCounterclockwise, Kind::TurnToLeft, Kind::TurnToRight,
        Kind::TurnFromLeft, Kind::TurnFromRight})
    {
        results.Expect(directional.FindAnimationClip(kind, CharacterExpression::Idle) == nullptr,
            "enabling directional walking does not enable experimental blink, mouth or turns");
        const auto& original = Clip(experimental, kind);
        const auto& retained = Clip(combined, kind);
        results.Expect(original.GetFrames().size() == retained.GetFrames().size(),
            "combined mode retains explicitly requested non-walking experimental clips");
        for (std::size_t index = 0; index < original.GetFrames().size(); ++index)
        {
            results.Expect(index < retained.GetFrames().size()
                && original.GetFrames()[index].relativePath == retained.GetFrames()[index].relativePath
                && original.GetFrames()[index].duration == retained.GetFrames()[index].duration,
                "directional registration does not modify non-walking experimental artwork or timing");
        }
    }
    std::set<Kind> combinedKinds;
    for (const auto& clip : combined.GetAnimationClips())
        results.Expect(combinedKinds.insert(clip.GetKind()).second,
            "combined mode never exposes duplicate animation kinds");
    results.Expect(combinedKinds.size() == 16,
        "combined mode has eight directional walks and eight original non-walking clips");
    for (const auto& clip : directional.GetAnimationClips())
        results.Expect(walkingKinds.contains(clip.GetKind()),
            "directional-only mode exposes no unintended animation kinds");

    const auto normal = CharacterDefinition::CreateXiaomian(L"cream_knit_v1");
    results.Expect(normal.GetAnimationClips().empty()
        && experimental.GetAnimationClips().size() == 10,
        "the default and legacy experimental factory options remain independent of the new pack");
    results.Expect(normal.GetWalkTimingPolicy() == CharacterWalkTimingPolicy::UniformFrameDuration
        && experimental.GetWalkTimingPolicy() == CharacterWalkTimingPolicy::UniformFrameDuration,
        "authored cream timing is enabled only with the new directional pack");
    for (const auto theme : {L"pajamas_v1", L"academy_v1", L"future_v1"})
    {
        results.Expect(CharacterDefinition::CreateXiaomian(theme, false, true).GetAnimationClips().empty()
            && CharacterDefinition::CreateXiaomian(theme, true, true).GetAnimationClips().empty()
            && CharacterDefinition::CreateXiaomian(theme, false, true).GetWalkTimingPolicy()
                == CharacterWalkTimingPolicy::UniformFrameDuration,
            "directional walking never borrows cream artwork for another outfit");
    }
    const auto chibi = CharacterDefinition::CreateXiaomian(L"chibi_v1", true, true);
    results.Expect(chibi.GetAnimationClips().size() == 3,
        "the classic character retains its original three clips when new pack options are requested");
    for (const auto* legacyDefinition : {&experimental, &chibi})
    {
        results.Expect(legacyDefinition->GetWalkTimingPolicy() == CharacterWalkTimingPolicy::UniformFrameDuration
            && !legacyDefinition->GetWalkingProfile(),
            "legacy cream and classic walking retain the generic uncalibrated timing policy");
        for (const auto kind : {Kind::WalkLeft, Kind::WalkRight})
        {
            const auto& source = Clip(*legacyDefinition, kind);
            for (const auto duration : {60ms, 90ms, 120ms, 250ms})
            {
                const auto playback = CreateCharacterRoamPlaybackClip(source,
                    legacyDefinition->GetWalkingProfile(), duration, legacyDefinition->GetWalkTimingPolicy());
                results.Expect(playback.GetTotalDuration()
                    == duration * static_cast<std::chrono::milliseconds::rep>(source.GetFrames().size()),
                    "legacy walking still honors the configured uniform frame duration");
                for (std::size_t index = 0; index < source.GetFrames().size(); ++index)
                    results.Expect(playback.GetFrames()[index].duration == duration
                        && playback.GetFrames()[index].relativePath == source.GetFrames()[index].relativePath,
                        "legacy frame timing changes never substitute the original image sequence");
            }
        }
    }
    for (const auto& clip : chibi.GetAnimationClips())
        for (const auto& frame : clip.GetFrames())
            results.Expect(!frame.relativePath || frame.relativePath->parent_path().filename() == L"chibi_v1",
                "the classic character retains only its own animation files");
}

void VerifyBlinkAndWalk(const CharacterDefinition& cream, Results& results)
{
    const auto& blink = Clip(cream, Kind::Blink);
    const auto& blinkFrames = blink.GetFrames();
    results.Expect(blinkFrames.size() == 5 && blink.GetTotalDuration() == 200ms,
        "blink has a short complete close-and-reopen cycle");
    if (blinkFrames.size() != 5) return;
    results.Expect(EffectivePath(cream, blinkFrames[0]) == CreamRoot / L"idle.png"
        && EffectivePath(cream, blinkFrames[4]) == CreamRoot / L"idle.png"
        && blinkFrames[1].relativePath == blinkFrames[3].relativePath
        && blinkFrames[2].relativePath == CreamRoot / L"blink/idle_blink_closed.png",
        "blink opens and closes symmetrically using the new closed-eye image");
    results.Expect(blink.GetFrameIndex(24ms) == 0 && blink.GetFrameIndex(25ms) == 1
        && blink.GetFrameIndex(59ms) == 1 && blink.GetFrameIndex(60ms) == 2
        && blink.GetFrameIndex(139ms) == 2 && blink.GetFrameIndex(140ms) == 3
        && blink.GetFrameIndex(175ms) == 4 && !blink.GetFrameIndex(200ms),
        "blink frame boundaries end exactly without a stuck closed eye");

    for (const auto kind : {Kind::WalkLeft, Kind::WalkRight})
    {
        const auto& walk = Clip(cream, kind);
        const auto prefix = kind == Kind::WalkLeft ? L"walk_left_0" : L"walk_right_0";
        results.Expect(walk.GetFrames().size() == 8 && walk.GetTotalDuration() == 960ms,
            "each direction has one eight-frame walk cycle");
        for (std::size_t index = 0; index < walk.GetFrames().size(); ++index)
        {
            const auto expected = CreamRoot / L"walk" /
                (prefix + std::to_wstring(index + 1) + L".png");
            results.Expect(walk.GetFrames()[index].relativePath == expected
                && walk.GetFrames()[index].duration == 120ms,
                "walk playback uses target 01..08, never B-batch key-pose production order");
            results.Expect(walk.GetFrameIndex(120ms * index) == index,
                "each walk frame starts on its target playback boundary");
        }
        results.Expect(walk.GetFrameIndex(959ms, CharacterAnimationPlayback::Loop) == 7
            && walk.GetFrameIndex(960ms, CharacterAnimationPlayback::Loop) == 0,
            "walk wraps from 08 to 01 without an extra held contact frame");
    }
}

void VerifyTurns(const CharacterDefinition& cream, Results& results)
{
    for (const auto kind : {Kind::TurnClockwise, Kind::TurnCounterclockwise})
    {
        const auto& turn = Clip(cream, kind);
        results.Expect(turn.GetFrames().size() == 24 && turn.GetTotalDuration() == 1320ms,
            "full turn has 24 unique orientations at 55ms");
        for (std::size_t index = 0; index < turn.GetFrames().size(); ++index)
        {
            const int yaw = kind == Kind::TurnClockwise
                ? static_cast<int>(index) * 15 : (24 - static_cast<int>(index)) % 24 * 15;
            results.Expect(EffectivePath(cream, turn.GetFrames()[index]) == YawPath(yaw)
                && turn.GetFrames()[index].duration == 55ms,
                "turn traverses adjacent intended angles in the requested direction");
        }
        results.Expect(turn.GetFrameIndex(1319ms) == 23 && !turn.GetFrameIndex(1320ms)
            && turn.GetFrameIndex(1320ms, CharacterAnimationPlayback::Loop) == 0
            && turn.GetFrameIndex(1375ms, CharacterAnimationPlayback::Loop) == 1,
            "full turn wraps through front idle without duplicate idle delay");
    }

    struct Transition { Kind kind; std::array<int, 7> yaws; };
    const std::array transitions{
        Transition{Kind::TurnToRight, {0, 15, 30, 45, 60, 75, 90}},
        Transition{Kind::TurnToLeft, {0, 345, 330, 315, 300, 285, 270}},
        Transition{Kind::TurnFromRight, {90, 75, 60, 45, 30, 15, 0}},
        Transition{Kind::TurnFromLeft, {270, 285, 300, 315, 330, 345, 0}}};
    for (const auto& transition : transitions)
    {
        const auto& clip = Clip(cream, transition.kind);
        results.Expect(clip.GetFrames().size() == 7 && clip.GetTotalDuration() == 385ms,
            "direction transition has both start and final facing frames");
        if (clip.GetFrames().size() != 7) continue;
        for (std::size_t index = 0; index < transition.yaws.size(); ++index)
            results.Expect(EffectivePath(cream, clip.GetFrames()[index]) == YawPath(transition.yaws[index]),
                "entry and exit turns preserve facing alignment throughout the transition");
        results.Expect(clip.GetFrameIndex(384ms) == 6 && !clip.GetFrameIndex(385ms),
            "transition releases ownership only after the last facing frame");
    }
}

void VerifyPreviewControls(const CharacterDefinition& cream, Results& results)
{
    Animator animator;
    results.Expect(!animator.IsPreviewActive() && !animator.SamplePreview(cream, Start),
        "preview is inactive before a command");
    const std::array actions{
        std::pair{"animation:blink", Kind::Blink},
        std::pair{"animation:walk_left", Kind::WalkLeft},
        std::pair{"animation:walk_right", Kind::WalkRight},
        std::pair{"animation:turn_clockwise", Kind::TurnClockwise},
        std::pair{"animation:turn_counterclockwise", Kind::TurnCounterclockwise},
        std::pair{"animation:speaking", Kind::Speaking}};
    for (const auto& [action, kind] : actions)
        results.Expect(Animator::ParseAnimation(action) == kind, "UI animation command resolves to its clip");
    results.Expect(!Animator::ParseAnimation("") && !Animator::ParseAnimation("animation:unknown")
        && !Animator::ParseAnimation("animation:walk_left_extra"),
        "unrecognized preview commands cannot partially match another action");

    const auto& walk = Clip(cream, Kind::WalkRight);
    animator.StartPreview(Kind::WalkRight, Start);
    results.Expect(animator.IsPreviewActive() && !animator.SamplePreview(cream, Start - 1ms),
        "a future preview never samples negative time");
    results.Expect(IsFrame(animator.SamplePreview(cream, Start + 840ms), walk, 7)
        && IsFrame(animator.SamplePreview(cream, Start + 960ms), walk, 0),
        "manual walking repeats a complete cycle");
    const auto& blink = Clip(cream, Kind::Blink);
    animator.StartPreview(Kind::Blink, Start);
    results.Expect(IsFrame(animator.SamplePreview(cream, Start + 60ms), blink, 2)
        && IsFrame(animator.SamplePreview(cream, Start + 200ms), blink, 0)
        && IsFrame(animator.SamplePreview(cream, Start + 1099ms), blink, 0)
        && IsFrame(animator.SamplePreview(cream, Start + 1160ms), blink, 2),
        "blink preview leaves an open-eye rest interval between cycles");

    const auto& mouth = Clip(cream, Kind::Speaking);
    constexpr std::array<std::string_view, 10> mouthNames{
        "mbp", "aa", "e", "i", "o", "u", "fv", "sz", "sh", "l"};
    results.Expect(mouth.GetFrames().size() == mouthNames.size(), "mouth preview exposes all ten supplied images");
    if (mouth.GetFrames().size() != mouthNames.size()) return;
    for (std::size_t index = 0; index < mouthNames.size(); ++index)
    {
        const auto action = "mouth:" + std::string(mouthNames[index]);
        results.Expect(Animator::ParseMouth(action) == index && mouth.GetFrames()[index].relativePath
            && mouth.GetFrames()[index].relativePath->filename().string()
                == "mouth_" + std::string(mouthNames[index]) + ".png",
            "mouth command index selects the matching filename, including SH and L");
        animator.StartPreview(Kind::Speaking, Start, index);
        results.Expect(IsFrame(animator.SamplePreview(cream, Start), mouth, index)
            && IsFrame(animator.SamplePreview(cream, Start + 1h), mouth, index),
            "individual mouth selection stays held for visual inspection");
    }
    results.Expect(!Animator::ParseMouth("mouth:") && !Animator::ParseMouth("mouth:aa_extra")
        && !Animator::ParseMouth("animation:speaking"), "invalid mouth commands are rejected");
    animator.StartPreview(Kind::Speaking, Start);
    results.Expect(IsFrame(animator.SamplePreview(cream, Start + 1800ms), mouth, 9)
        && IsFrame(animator.SamplePreview(cream, Start + 2s), mouth, 0),
        "mouth animation preview includes the last image before wrapping");
    animator.StartPreview(Kind::Speaking, Start, 10);
    results.Expect(!animator.SamplePreview(cream, Start), "invalid held index cannot access past the mouth bank");

    animator.StartPreview(Kind::WalkRight, Start);
    const auto winter = CharacterDefinition::CreateXiaomian(L"winter_v1");
    results.Expect(!animator.SamplePreview(winter, Start + 400ms), "unsupported appearance cannot display a cream preview");
    const auto chibi = CharacterDefinition::CreateXiaomian(L"chibi_v1");
    results.Expect(IsFrame(animator.SamplePreview(chibi, Start + 120ms), Clip(chibi, Kind::WalkRight), 1),
        "preview resolves against the current appearance instead of retaining an old clip pointer");
    animator.StopPreview();
    results.Expect(!animator.IsPreviewActive() && !animator.SamplePreview(cream, Start + 2s),
        "stop immediately releases preview ownership");
    animator.StartPreview(Kind::Speaking, Start, 9);
    animator.Reset();
    results.Expect(!animator.IsPreviewActive() && !animator.SamplePreview(cream, Start),
        "theme reset clears held frame and active preview together");
}

void VerifyExpandedThemeWalking(Results& results, std::wstring_view appearanceId, float anchorY)
{
    const auto theme = CharacterDefinition::CreateXiaomian(appearanceId, false, true);
    const auto cream = CharacterDefinition::CreateXiaomian(L"cream_knit_v1", false, true);
    const auto experimentalTheme = CharacterDefinition::CreateXiaomian(appearanceId, true, true);
    const auto root = std::filesystem::path(L"assets/characters/xiaomian/character_pack_v03") / appearanceId;
    results.Expect(theme.GetAnimationClips().size() == 8
        && experimentalTheme.GetAnimationClips().size() == 8 && theme.GetPoseAssets().empty(),
        "theme supplies walking and expressions without inventing pose, turn or mouth assets");
    results.Expect(theme.GetWalkTimingPolicy() == CharacterWalkTimingPolicy::AuthoredFrameDurations
        && !theme.GetWalkingProfile(), "theme preserves landing timing without a mannequin stride");
    results.Expect(theme.GetAssetRelativePath(CharacterExpression::Idle) == root / L"idle.png"
        && theme.GetImageGeometry().anchorY == anchorY,
        "theme retains its original idle and ground anchor");
    Animator animator;
    std::set<std::filesystem::path> paths;
    for (const auto& clip : theme.GetAnimationClips())
    {
        const auto& creamClip = Clip(cream, clip.GetKind());
        results.Expect(clip.GetFrames().size() == 8 && clip.GetTotalDuration() == 1420ms,
            "theme has a complete two-step cycle in every direction");
        animator.StartPreview(clip.GetKind(), Start);
        results.Expect(IsFrame(animator.SamplePreview(cream, Start + 185ms), creamClip, 1)
            && IsFrame(animator.SamplePreview(theme, Start + 185ms), clip, 1),
            "switching appearance during preview resolves a theme frame immediately");
        const auto roam = CreateCharacterRoamPlaybackClip(clip, theme.GetWalkingProfile(), 60ms,
            theme.GetWalkTimingPolicy());
        auto elapsed = 0ms;
        for (std::size_t index = 0; index < clip.GetFrames().size(); ++index)
        {
            const auto& frame = clip.GetFrames()[index];
            results.Expect(frame.relativePath && frame.relativePath->parent_path() == root / L"walk_8dir_v1"
                && frame.relativePath->filename() == creamClip.GetFrames()[index].relativePath->filename(),
                "theme phase names match the gait while all paths stay in the theme package");
            if (frame.relativePath) paths.insert(*frame.relativePath);
            results.Expect(frame.duration == creamClip.GetFrames()[index].duration
                && roam.GetFrames()[index].duration == frame.duration
                && IsFrame(animator.SamplePreview(theme, Start + elapsed), clip, index)
                && roam.GetFrameIndex(elapsed + frame.duration - 1ms,
                    CharacterAnimationPlayback::Loop) == index,
                "theme automatic walking and preview preserve the accepted landing phase intervals");
            elapsed += frame.duration;
        }
        results.Expect(IsFrame(animator.SamplePreview(theme, Start + 1420ms), clip, 0),
            "theme wraps to first contact at its authored loop boundary");
    }
    results.Expect(paths.size() == 64, "theme registers 64 distinct walking images");
    results.Expect(!animator.SampleSpeech(theme, Start, true, 0.1f),
        "theme speech retains expressions instead of borrowing a full-body mouth animation");
}

void VerifySpeech(const CharacterDefinition& cream, Results& results)
{
    Animator animator;
    const auto& mouth = Clip(cream, Kind::Speaking);
    results.Expect(!animator.SampleSpeech(cream, Start, false, 0.2f),
        "audio level alone cannot start talking while speech is inactive");
    results.Expect(IsFrame(animator.SampleSpeech(cream, Start, true, 0.0f), mouth, 0),
        "an active silent stream starts with the supplied closed mouth");
    results.Expect(IsFrame(animator.SampleSpeech(cream, Start + 70ms, true, 0.01f), mouth, 3)
        && IsFrame(animator.SampleSpeech(cream, Start + 140ms, true, 0.04f), mouth, 4)
        && IsFrame(animator.SampleSpeech(cream, Start + 210ms, true, 0.1f), mouth, 1),
        "quiet, medium and loud speech use increasing opening samples");
    results.Expect(IsFrame(animator.SampleSpeech(cream, Start + 279ms, true, 0.01f), mouth, 1)
        && IsFrame(animator.SampleSpeech(cream, Start + 280ms, true, 0.01f), mouth, 3),
        "a changed opening is held for 70ms to avoid audio-rate flicker");
    results.Expect(IsFrame(animator.SampleSpeech(cream, Start + 281ms, true, 0.0f), mouth, 0),
        "silence closes immediately even inside the minimum hold interval");
    for (const auto invalid : {-1.0f, std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()})
        results.Expect(IsFrame(animator.SampleSpeech(cream, Start + 282ms, true, invalid), mouth, 0),
            "invalid RMS safely selects a closed mouth");

    results.Expect(!animator.SampleSpeech(cream, Start + 300ms, false, 0.1f),
        "speech end removes the mouth override");
    results.Expect(IsFrame(animator.SampleSpeech(cream, Start + 301ms, true, 0.1f), mouth, 1),
        "a new utterance does not inherit the previous utterance hold timer");
    const auto winter = CharacterDefinition::CreateXiaomian(L"winter_v1");
    results.Expect(!animator.SampleSpeech(winter, Start + 302ms, true, 0.1f),
        "an outfit without a mouth bank cannot borrow cream lips");
    results.Expect(IsFrame(animator.SampleSpeech(cream, Start + 303ms, true, 0.01f), mouth, 3),
        "sampling an unsupported theme clears the old speech hold");
    results.Expect(IsFrame(animator.SampleSpeech(cream, Start - 1s, true, 0.1f), mouth, 1),
        "clock rewind does not retain a stale mouth level");
    animator.Reset();
    results.Expect(IsFrame(animator.SampleSpeech(cream, Start, true, 0.04f), mouth, 4),
        "reset also clears speech sample timing");
}

void VerifyDeferredMovement(const CharacterDefinition& cream, Results& results)
{
    CharacterRoamController roam;
    const auto turnDuration = Clip(cream, Kind::TurnToRight).GetTotalDuration();
    results.Expect(roam.BeginMove({100.0, 300.0}, {300.0, 300.0}, {100.0, 100.0},
        {0.0, 0.0, 1000.0, 800.0}, 100.0, Start + turnDuration),
        "roam accepts a start delayed until the turn completes");
    for (const auto sampleTime : {Start, Start + turnDuration - 1ms, Start + turnDuration})
    {
        const auto frame = roam.Sample(sampleTime);
        results.Expect(frame && !frame->completed && frame->position.xPx == 100.0
            && frame->position.yPx == 300.0, "root position stays fixed while turning into walking direction");
    }
    const auto moving = roam.Sample(Start + turnDuration + 1s);
    results.Expect(moving && !moving->completed && std::abs(moving->position.xPx - 200.0) < 0.00001,
        "root displacement begins from the delayed walk start time");
    const auto completed = roam.Sample(Start + turnDuration + 2s);
    results.Expect(completed && completed->completed && completed->position.xPx == 300.0 && !roam.IsMoving(),
        "walk reaches its target after the delayed two-second movement");
}

void VerifyThreeDimensionalWalking(Results& results)
{
    const std::filesystem::path root = L"assets/characters/xiaomian/walk_3d_trial_v1";
    const auto normal = CharacterDefinition::CreateXiaomian(L"walk_3d_trial_v1");
    const auto walking = CharacterDefinition::CreateXiaomian(L"walk_3d_trial_v1", false, true);
    results.Expect(normal.GetAppearanceId() == L"walk_3d_trial_v1"
        && normal.GetAnimationClips().empty(),
        "the 3D appearance is independent and respects disabled directional walking");
    results.Expect(normal.GetPoseAssets().empty() && normal.GetEffectAssets().empty()
        && normal.GetExpressionAssets().size() == 28,
        "the 3D trial has 28 expression bindings without borrowed poses or effects");
    for (const auto& expression : normal.GetExpressionAssets())
        results.Expect(expression.relativePath == root / L"idle.png",
            "every unsupported 3D emotion stays on its own idle image");
    results.Expect(walking.GetImageGeometry().canvasWidthPx == 1024
        && walking.GetImageGeometry().canvasHeightPx == 1536,
        "the 3D definition uses the original full-size render canvas");
    results.Expect(walking.GetAnimationClips().size() == 8,
        "the 3D trial exposes only its eight walk directions");

    const auto& profile = walking.GetWalkingProfile();
    results.Expect(profile && normal.GetWalkingProfile()
        && std::abs(profile->sourceStridePixels - 935.925739) < 0.000001,
        "the 3D profile preserves the measured projected source stride");
    if (!profile) throw std::runtime_error("The 3D walking profile is missing.");
    std::set<std::filesystem::path> paths;
    constexpr std::array durations{167ms, 166ms, 167ms, 167ms, 166ms, 167ms, 166ms, 167ms};
    for (const auto direction : CharacterWalkDirections)
    {
        const auto kind = GetCharacterWalkAnimationKind(direction);
        const auto token = GetCharacterWalkFileToken(direction);
        results.Expect(Animator::ParseAnimation("animation:walk_" + std::string(token.begin(), token.end())) == kind,
            "each 3D direction preview command selects its own animation kind");
        const auto& clip = Clip(walking, kind);
        results.Expect(clip.GetBaseExpression() == CharacterExpression::Idle
            && clip.GetFrames().size() == 8 && clip.GetTotalDuration() == 1333ms,
            "each 3D direction preserves the complete 1333 ms source cycle");
        if (clip.GetFrames().size() != durations.size()) continue;
        auto boundary = 0ms;
        for (std::size_t index = 0; index < durations.size(); ++index)
        {
            const auto expected = root / L"walk" / (L"walk_"
                + std::wstring(GetCharacterWalkFileToken(direction)) + L"_0"
                + std::to_wstring(index + 1) + L".png");
            const auto& frame = clip.GetFrames()[index];
            results.Expect(frame.relativePath == expected && frame.duration == durations[index],
                "3D frames retain source order and rounded uniform sample boundaries");
            results.Expect(clip.GetFrameIndex(boundary, CharacterAnimationPlayback::Loop) == index
                && clip.GetFrameIndex(boundary + durations[index] - 1ms,
                    CharacterAnimationPlayback::Loop) == index,
                "each 3D frame owns exactly its intended time interval");
            boundary += durations[index];
            if (frame.relativePath) paths.insert(*frame.relativePath);
        }
        results.Expect(clip.GetFrameIndex(1332ms, CharacterAnimationPlayback::Loop) == 7
            && clip.GetFrameIndex(1333ms, CharacterAnimationPlayback::Loop) == 0
            && clip.GetFrameIndex(1500ms, CharacterAnimationPlayback::Loop) == 1,
            "the 3D source cycle wraps once without an extra held contact frame");
        for (const auto legacyDuration : {60ms, 120ms, 250ms})
        {
            const auto playback = CreateCharacterRoamPlaybackClip(clip, profile, legacyDuration,
                walking.GetWalkTimingPolicy());
            results.Expect(playback.GetTotalDuration() == 1333ms,
                "legacy roaming frame settings cannot speed up or slow down a measured 3D cycle");
            for (std::size_t index = 0; index < durations.size(); ++index)
                results.Expect(playback.GetFrames()[index].duration == durations[index]
                    && playback.GetFrames()[index].relativePath == clip.GetFrames()[index].relativePath,
                    "profiled playback keeps every source frame and its duration");
        }
    }
    results.Expect(paths.size() == 64, "3D walking uses 64 distinct direction-specific PNG paths");
    for (const auto kind : {Kind::Blink, Kind::Speaking, Kind::TurnClockwise,
        Kind::TurnCounterclockwise, Kind::TurnToLeft, Kind::TurnToRight})
        results.Expect(!walking.FindAnimationClip(kind, CharacterExpression::Idle),
            "3D walking does not reactivate discarded full-body animation types");

    const auto smallSpeed = profile->CalculatePixelsPerSecond(0.25, 1333ms);
    const auto largeSpeed = profile->CalculatePixelsPerSecond(0.5, 1333ms);
    results.Expect(smallSpeed && largeSpeed
        && std::abs(*largeSpeed - 2.0 * *smallSpeed) < 0.000001,
        "doubling rendered image scale doubles ground displacement per second");
    for (const double scale : {0.125, 0.25, 0.5, 1.0})
    {
        const auto speed = profile->CalculatePixelsPerSecond(scale, 1333ms);
        results.Expect(speed && std::abs(*speed * 1.333 - 935.925739 * scale) < 0.000001,
            "one source animation cycle travels one scaled source stride");
        if (!speed) continue;
        for (const auto direction : CharacterWalkDirections)
        {
            const auto unit = GetCharacterWalkUnitVector(direction);
            const CharacterRootPosition origin{2000.0, 2000.0};
            const CharacterRootPosition destination{
                origin.xPx + unit.x * 1500.0, origin.yPx + unit.y * 1500.0};
            CharacterRoamController roam;
            results.Expect(roam.BeginMove(origin, destination, {100.0, 100.0},
                {0.0, 0.0, 5000.0, 5000.0}, *speed, Start),
                "the measured 3D speed starts movement in every supported direction");
            const auto frame = roam.Sample(Start + 1333ms);
            results.Expect(frame && !frame->completed
                && std::abs(frame->position.xPx - origin.xPx - unit.x * 935.925739 * scale) < 0.00001
                && std::abs(frame->position.yPx - origin.yPx - unit.y * 935.925739 * scale) < 0.00001,
                "cardinal and diagonal movement match one scaled stride at the cycle boundary");
        }
    }
    for (const double invalid : {0.0, -1.0, std::numeric_limits<double>::quiet_NaN(),
        std::numeric_limits<double>::infinity()})
    {
        results.Expect(!profile->CalculatePixelsPerSecond(invalid, 1333ms),
            "invalid image scale cannot produce a walking speed");
        results.Expect(!CharacterWalkingProfile{invalid}.CalculatePixelsPerSecond(0.5, 1333ms),
            "invalid source stride cannot produce a walking speed");
    }
    results.Expect(!profile->CalculatePixelsPerSecond(0.5, 0ms)
        && !profile->CalculatePixelsPerSecond(0.5, -1ms),
        "zero and negative cycle durations cannot produce a walking speed");

    Animator animator;
    animator.StartPreview(Kind::WalkRight, Start);
    results.Expect(IsFrame(animator.SamplePreview(walking, Start + 500ms), Clip(walking, Kind::WalkRight), 3),
        "3D animation preview follows the source cycle timing");
    results.Expect(!animator.SamplePreview(CharacterDefinition::CreateXiaomian(L"cream_knit_v1"), Start + 501ms),
        "switching back to ordinary cream cannot retain a 3D animation frame");
}

void VerifyPixelAtlasDefinition(Results& results)
{
    for (const auto id : {L"cafe_pixel_detailed_v1", L"cafe_pixel_simple_v1"})
    {
        const auto definition = CharacterDefinition::CreateXiaomian(id, false, true);
        const auto root = std::filesystem::path(L"assets/characters/xiaomian") / id;
        results.Expect(IsKnownCharacterAppearance(id) && HasDirectionalPngWalking(id)
            && HasExpandedCharacterExpressions(id), "pixel appearances are independently selectable");
        results.Expect(definition.GetImageInterpolation() == CharacterImageInterpolation::NearestNeighbor,
            "pixel appearances retain crisp bitmap interpolation");
        results.Expect(definition.GetImageGeometry().canvasWidthPx == 1024
            && definition.GetImageGeometry().canvasHeightPx == 1536
            && definition.GetImageGeometry().anchorX == 512.0f
            && definition.GetImageGeometry().anchorY == 1480.0f, "pixel appearances use the authored logical canvas and feet anchor");
        results.Expect(definition.GetPoseAssets().empty() && definition.GetEffectAssets().empty(),
            "pixel appearances cannot show unrelated smooth artwork");
        results.Expect(CharacterDefinition::CreateXiaomian(id).GetAnimationClips().empty(),
            "pixel walking remains an explicit runtime capability");
        std::set<std::filesystem::path> paths;
        for (const auto& asset : definition.GetExpressionAssets())
        {
            paths.insert(asset.relativePath);
            results.Expect(asset.relativePath.parent_path() == root, "all expression fallbacks stay inside the selected pixel appearance");
        }
        results.Expect(paths.size() == 11 && definition.GetAssetRelativePath(CharacterExpression::Curious) == root / L"curious.png",
            "pixel appearances use eleven authored expression files including curious");
        results.Expect(definition.GetAssetRelativePath(CharacterExpression::Worried) == root / L"sad.png"
            && definition.GetAssetRelativePath(CharacterExpression::Mischievous) == root / L"wink.png",
            "expanded internal emotions fall back to matching authored pixel expressions");
        results.Expect(!definition.GetAnimationClips().empty(), "at least one reviewed atlas direction is registered");
        for (const auto& clip : definition.GetAnimationClips())
        {
            results.Expect(clip.GetFrames().size() == 8 && clip.GetTotalDuration() == 1420ms,
                "pixel walking uses an eight-phase authored cycle");
            const auto playback = CreateCharacterRoamPlaybackClip(clip,
                definition.GetWalkingProfile(), 1ms, definition.GetWalkTimingPolicy());
            const auto path = clip.GetFrames().front().relativePath;
            std::set<std::pair<unsigned int, unsigned int>> regions;
            for (std::size_t index = 0; index < clip.GetFrames().size(); ++index)
            {
                const auto& frame = clip.GetFrames()[index];
                results.Expect(frame.relativePath == path && frame.relativePath->parent_path() == root / L"walk"
                    && frame.sourceRegion && frame.destinationRegion, "a direction shares one atlas with per-frame crop and placement");
                if (frame.sourceRegion) regions.emplace(frame.sourceRegion->x, frame.sourceRegion->y);
                results.Expect(playback.GetFrames()[index].sourceRegion.has_value()
                    && playback.GetFrames()[index].destinationRegion.has_value()
                    && playback.GetFrames()[index].duration == frame.duration,
                    "roaming preserves the atlas placement and authored timing");
            }
            results.Expect(regions.size() == 8, "the eight phases select distinct source regions");
        }
    }
    const auto original = CharacterDefinition::CreateXiaomian(L"cream_knit_v1", true, true);
    results.Expect(original.GetImageInterpolation() == CharacterImageInterpolation::Linear,
        "existing artwork preserves linear interpolation");
    for (const auto& clip : original.GetAnimationClips())
        for (const auto& frame : clip.GetFrames())
            results.Expect(!frame.sourceRegion && !frame.destinationRegion,
                "existing animations retain full-canvas rendering");
}

void VerifyAtlasRegionValidation(Results& results)
{
    const auto rejects = [](const CharacterAnimationFrame& frame)
    {
        try { CharacterAnimationClip clip(Kind::WalkRight, CharacterExpression::Idle, {frame}); }
        catch (const std::invalid_argument&) { return true; }
        return false;
    };
    const auto path = std::filesystem::path(L"atlas.png");
    results.Expect(rejects({path, 100ms, CharacterSpriteRegion{0, 0, 0, 543}}), "zero source width is rejected");
    results.Expect(rejects({std::nullopt, 100ms, CharacterSpriteRegion{0, 0, 362, 543}}), "atlas crop requires its own image path");
    results.Expect(rejects({path, 100ms, CharacterSpriteRegion{std::numeric_limits<unsigned int>::max(), 0, 1, 1}}),
        "overflowing source coordinates are rejected");
    results.Expect(rejects({path, 100ms, std::nullopt, CharacterFrameDestination{0, 0, -1, 10}}),
        "negative destination width is rejected");
    results.Expect(rejects({path, 100ms, std::nullopt,
        CharacterFrameDestination{0, std::numeric_limits<float>::quiet_NaN(), 1, 10}}), "nonfinite destination position is rejected");
    results.Expect(!rejects({path, 100ms, CharacterSpriteRegion{0, 0, 362, 543}, CharacterFrameDestination{30, 50, 964, 1446}}),
        "atlas pixels can scale into a different logical destination size");
}
}

int main()
{
    Results results;
    try
    {
        VerifyExpressionFirstDefinition(results);
        const auto cream = CharacterDefinition::CreateXiaomian(L"cream_knit_v1", true);
        VerifyRegistration(cream, results);
        VerifyDirectionalWalkingRegistration(results);
        VerifyExpandedThemeWalking(results, L"winter_v1", 1518.0f);
        VerifyExpandedThemeWalking(results, L"christmas_v1", 1510.0f);
        VerifyBlinkAndWalk(cream, results);
        VerifyTurns(cream, results);
        VerifyPreviewControls(cream, results);
        VerifySpeech(cream, results);
        VerifyDeferredMovement(cream, results);
        VerifyThreeDimensionalWalking(results);
        VerifyPixelAtlasDefinition(results);
        VerifyAtlasRegionValidation(results);
    }
    catch (const std::exception& error)
    {
        ++results.failures;
        std::cerr << "Test stopped: " << error.what() << '\n';
    }
    std::cout << "Character asset animator: " << results.checks << " checks, "
        << results.failures << " failures.\n";
    return results.failures == 0 ? 0 : 1;
}
