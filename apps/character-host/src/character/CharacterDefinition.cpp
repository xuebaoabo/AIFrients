#include "character/CharacterDefinition.h"
#include "character/CharacterAppearanceCatalog.h"
#include "character/CharacterWalkDirection.h"
#include "character/CafePixelAtlasLayout.h"
#include "character/PixelThemeAtlasLayout.h"
#include "character/ChibiPixelSceneCatalog.h"
#include "character/ChibiPixelSceneLayoutV2.h"
#include "character/ChibiNativeWalking.h"
#include "character/ChibiEmotionComposition.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <stdexcept>
#include <utility>

namespace
{
    const std::filesystem::path PackRoot = L"assets/characters/xiaomian/character_pack_v03";
    const std::filesystem::path WalkingTrialRoot = L"assets/characters/xiaomian/walk_3d_trial_v1";

    void AddExpandedExpressionAssets(std::vector<CharacterExpressionAsset>& assets,
        const std::filesystem::path& expansionRoot = {})
    {
        for (const auto& info : CharacterExpressions)
        {
            if (std::any_of(assets.begin(), assets.end(), [&](const auto& asset)
                { return asset.expression == info.expression; })) continue;
            if (!expansionRoot.empty())
            {
                assets.push_back({info.expression,
                    expansionRoot / (std::string(info.id) + ".png")});
                continue;
            }
            const auto fallback = std::find_if(assets.begin(), assets.end(), [&](const auto& asset)
                { return asset.expression == info.fallback; });
            if (fallback == assets.end())
                throw std::logic_error("An expression fallback must be registered before its expansion.");
            const auto relativePath = fallback->relativePath;
            assets.push_back({info.expression, relativePath});
        }
    }

    struct AppearanceGeometry final
    {
        float anchorX = 512.0f;
        float anchorY = 1510.0f;
        float faceX = 512.0f;
        float faceY = 274.0f;
    };

    AppearanceGeometry GetAppearanceGeometry(std::wstring_view appearanceId)
    {
        if (appearanceId == L"winter_v1") return {512.0f, 1518.0f, 515.0f, 270.0f};
        if (appearanceId == L"pajamas_v1") return {512.0f, 1510.0f, 514.0f, 267.0f};
        if (appearanceId == L"academy_v1") return {512.0f, 1510.0f, 520.0f, 265.0f};
        if (appearanceId == L"christmas_v1") return {512.0f, 1510.0f, 518.0f, 263.0f};
        if (appearanceId == L"future_v1") return {500.0f, 1520.0f, 512.0f, 245.0f};
        if (appearanceId == L"chibi_v1") return {522.0f, 1510.0f, 515.0f, 275.0f};
        return {};
    }

    std::vector<CharacterEffectAsset> CreateEffectAssets(std::wstring_view appearanceId)
    {
        const auto geometry = GetAppearanceGeometry(appearanceId);
        const float x = geometry.faceX;
        const float y = geometry.faceY;
        const auto root = PackRoot / L"effects";
        // Keep the source stickers intact. Their internal transparent margins are
        // included in these destinations; cheek effects sit on the face, symbols beside it.
        return {
            {CharacterEffect::Blush, root / L"blush.png", x - 125.0f, y - 130.0f, 250.0f, 250.0f},
            {CharacterEffect::Sweat, root / L"sweat.png", x + 85.0f, y - 145.0f, 155.0f, 155.0f},
            {CharacterEffect::Hearts, root / L"hearts.png", x - 405.0f, y - 155.0f, 300.0f, 300.0f},
            {CharacterEffect::Anger, root / L"anger.png", x + 100.0f, y - 205.0f, 140.0f, 140.0f},
            {CharacterEffect::Sleep, root / L"sleep.png", x + 130.0f, y - 230.0f, 245.0f, 245.0f},
            {CharacterEffect::Sparkle, root / L"sparkle.png", x - 400.0f, y - 30.0f, 800.0f, 800.0f},
            {CharacterEffect::Thought, root / L"thought.png", x + 145.0f, y - 180.0f, 265.0f, 265.0f},
            {CharacterEffect::Tears, root / L"tears.png", x - 112.0f, y - 100.0f, 225.0f, 225.0f}
        };
    }

    std::vector<CharacterEffectAsset> CreateChibiEffectAssets(const std::filesystem::path& root)
    {
        const auto symbols = root / L"effects";
        return {
            {CharacterEffect::Blush, symbols / L"blush.png", 381, 330, 360, 360},
            {CharacterEffect::Sweat, symbols / L"sweat.png", 795, 315, 155, 155},
            {CharacterEffect::Hearts, symbols / L"hearts.png", 50, 325, 260, 260},
            {CharacterEffect::Anger, symbols / L"anger.png", 730, 160, 175, 175},
            {CharacterEffect::Sleep, symbols / L"sleep.png", 815, 130, 230, 230},
            // Keep the strongest sparkle beside the hair instead of across the nose and mouth.
            {CharacterEffect::Sparkle, symbols / L"sparkle.png", 100, 140, 260, 260},
            {CharacterEffect::Thought, symbols / L"thought.png", 820, 195, 260, 260},
            {CharacterEffect::Tears, symbols / L"tears.png", 381, 325, 360, 360}
        };
    }

    std::vector<CharacterPoseAsset> CreateCreamPoseAssets()
    {
        const auto root = PackRoot / L"cream_knit_v1";
        return {
            {CharacterPose::Welcome, root / L"welcome.png"},
            {CharacterPose::Listening, root / L"listening.png"},
            {CharacterPose::Speaking, root / L"speaking.png"},
            {CharacterPose::Waiting, root / L"waiting.png"},
            {CharacterPose::Sleep, root / L"sleep.png"},
            {CharacterPose::Sleepy, root / L"sleepy.png"},
            {CharacterPose::Wake, root / L"wake.png"},
            {CharacterPose::Present, root / L"present.png"},
            {CharacterPose::Point, root / L"point.png"},
            {CharacterPose::Remind, root / L"remind.png"},
            {CharacterPose::Heart, root / L"heart.png"},
            {CharacterPose::Ok, root / L"ok.png"},
            {CharacterPose::Cheer, root / L"cheer.png"},
            {CharacterPose::Success, root / L"success.png"},
            {CharacterPose::Read, root / L"read.png"},
            {CharacterPose::Drink, root / L"drink.png"},
            {CharacterPose::Teddy, root / L"teddy.png"},
            {CharacterPose::Hug, root / L"hug.png"},
            {CharacterPose::Reach, root / L"reach.png"},
            {CharacterPose::Note, root / L"note.png"},
            {CharacterPose::Question, root / L"question.png"},
            {CharacterPose::Privacy, root / L"privacy.png"},
            {CharacterPose::Offline, root / L"offline.png"},
            {CharacterPose::Update, root / L"update.png"},
            {CharacterPose::Search, root / L"search.png"},
            {CharacterPose::Gift, root / L"gift.png"},
            {CharacterPose::EyesClosed, root / L"happy.png"},
            {CharacterPose::EyesHalf, root / L"eyes_half.png"},
            {CharacterPose::Wink, root / L"wink.png"},
            {CharacterPose::Starry, root / L"starry.png"},
            {CharacterPose::Sad, root / L"sad.png"}
        };
    }

    CharacterAnimationClip CreateCreamTurnClip(
        CharacterAnimationKind kind, int firstYaw, int lastYaw, int step)
    {
        const auto root = PackRoot / L"cream_knit_v1/turn";
        std::vector<CharacterAnimationFrame> frames;
        for (int yaw = firstYaw; step > 0 ? yaw <= lastYaw : yaw >= lastYaw; yaw += step)
        {
            if (yaw == 0 || yaw == 360)
            {
                frames.push_back({std::nullopt, std::chrono::milliseconds(55)});
            }
            else
            {
                auto number = std::to_wstring(yaw);
                number.insert(0, 3 - number.size(), L'0');
                frames.push_back({root / (L"turn_yaw_" + number + L".png"),
                    std::chrono::milliseconds(55)});
            }
        }
        return {kind, CharacterExpression::Idle, std::move(frames)};
    }

    std::vector<CharacterAnimationClip> CreateCreamAnimationClips()
    {
        const auto root = PackRoot / L"cream_knit_v1";
        std::vector<CharacterAnimationClip> clips;
        clips.emplace_back(CharacterAnimationKind::Blink, CharacterExpression::Idle,
            std::vector<CharacterAnimationFrame>{
                {std::nullopt, std::chrono::milliseconds(25)},
                {root / L"blink/idle_blink_half.png", std::chrono::milliseconds(35)},
                {root / L"blink/idle_blink_closed.png", std::chrono::milliseconds(80)},
                {root / L"blink/idle_blink_half.png", std::chrono::milliseconds(35)},
                {std::nullopt, std::chrono::milliseconds(25)}});

        for (const auto kind : {CharacterAnimationKind::WalkLeft, CharacterAnimationKind::WalkRight})
        {
            const auto prefix = kind == CharacterAnimationKind::WalkLeft
                ? L"walk_left_0" : L"walk_right_0";
            std::vector<CharacterAnimationFrame> frames;
            // Batches were generated in key-pose order; playback is always 01..08.
            for (int frame = 1; frame <= 8; ++frame)
            {
                frames.push_back({root / L"walk" / (prefix + std::to_wstring(frame) + L".png"),
                    std::chrono::milliseconds(120)});
            }
            clips.emplace_back(kind, CharacterExpression::Idle, std::move(frames));
        }

        // Full turns omit a repeated idle endpoint; the playback loop supplies it.
        clips.push_back(CreateCreamTurnClip(CharacterAnimationKind::TurnClockwise, 0, 345, 15));
        clips.push_back(CreateCreamTurnClip(CharacterAnimationKind::TurnCounterclockwise, 360, 15, -15));
        clips.push_back(CreateCreamTurnClip(CharacterAnimationKind::TurnToRight, 0, 90, 15));
        clips.push_back(CreateCreamTurnClip(CharacterAnimationKind::TurnToLeft, 360, 270, -15));
        clips.push_back(CreateCreamTurnClip(CharacterAnimationKind::TurnFromRight, 90, 0, -15));
        clips.push_back(CreateCreamTurnClip(CharacterAnimationKind::TurnFromLeft, 270, 360, 15));

        // Stable mouth-bank indices for speech playback and the manual preview.
        std::vector<CharacterAnimationFrame> mouthFrames;
        for (const auto name : {L"mbp", L"aa", L"e", L"i", L"o", L"u", L"fv", L"sz", L"sh", L"l"})
        {
            mouthFrames.push_back({root / L"mouth" / (std::wstring(L"mouth_") + name + L".png"),
                std::chrono::milliseconds(200)});
        }
        clips.emplace_back(CharacterAnimationKind::Speaking, CharacterExpression::Idle, std::move(mouthFrames));
        return clips;
    }

    void RegisterDirectionalWalkingClips(
        std::vector<CharacterAnimationClip>& clips, const std::filesystem::path& root)
    {
        // Contact, weight acceptance, passing, and pre-contact repeat once for
        // each leg. Give the landing phases a little more time than passing.
        constexpr std::array frameDurationsMs{185, 175, 165, 185, 185, 175, 165, 185};
        for (const auto direction : CharacterWalkDirections)
        {
            const auto kind = GetCharacterWalkAnimationKind(direction);
            const auto prefix = L"walk_" + std::wstring(GetCharacterWalkFileToken(direction)) + L"_0";
            std::vector<CharacterAnimationFrame> frames;
            for (int frame = 1; frame <= 8; ++frame)
            {
                frames.push_back({root / (prefix + std::to_wstring(frame) + L".png"),
                    std::chrono::milliseconds(frameDurationsMs[frame - 1])});
            }
            // The new pack owns each walking direction even when old experimental
            // clips are requested too. Missing frames must not fall back to B01-B06.
            std::erase_if(clips, [kind](const CharacterAnimationClip& clip)
            {
                return clip.GetKind() == kind;
            });
            clips.emplace_back(kind, CharacterExpression::Idle, std::move(frames));
        }
    }

    std::vector<CharacterAnimationClip> CreateTrialWalkingClips()
    {
        // Rounded uniform sample boundaries preserve the 1.333-second cycle
        // using the existing millisecond frame representation.
        constexpr std::array frameDurationsMs{167, 166, 167, 167, 166, 167, 166, 167};
        std::vector<CharacterAnimationClip> clips;
        for (const auto direction : CharacterWalkDirections)
        {
            const auto prefix = L"walk_" + std::wstring(GetCharacterWalkFileToken(direction)) + L"_0";
            std::vector<CharacterAnimationFrame> frames;
            for (std::size_t frame = 0; frame < frameDurationsMs.size(); ++frame)
            {
                frames.push_back({WalkingTrialRoot / L"walk"
                        / (prefix + std::to_wstring(frame + 1) + L".png"),
                    std::chrono::milliseconds(frameDurationsMs[frame])});
            }
            clips.emplace_back(GetCharacterWalkAnimationKind(direction),
                CharacterExpression::Idle, std::move(frames));
        }
        return clips;
    }
}

CharacterDefinition CharacterDefinition::CreateXiaomian(
    std::wstring_view appearanceId,
    bool includeExperimentalAnimations,
    bool includeDirectionalWalking)
{
    if (!IsKnownCharacterAppearance(appearanceId))
    {
        throw std::invalid_argument("Unknown character appearance.");
    }

    if (IsPixelAppearance(appearanceId))
    {
        const auto root = std::filesystem::path(L"assets/characters/xiaomian") / appearanceId;
        std::vector<CharacterExpressionAsset> expressions;
        for (const auto& info : CharacterExpressions)
        {
            if (info.expression > CharacterExpression::Curious) break;
            expressions.push_back({info.expression, root / (std::string(info.id) + ".png")});
        }
        AddExpandedExpressionAssets(expressions);
        const bool detailed = appearanceId.ends_with(L"_detailed_v1");
        const bool creamChibi = appearanceId == L"cream_knit_chibi_pixel_v1";
        if (creamChibi)
        {
            for (auto& asset : expressions)
            {
                const auto base = GetChibiEmotionComposition(asset.expression).base;
                const auto info = std::find_if(CharacterExpressions.begin(), CharacterExpressions.end(),
                    [base](const auto& candidate) { return candidate.expression == base; });
                asset.relativePath = root / (std::string(info->id) + ".png");
            }
        }
        CharacterDefinition definition(
            "xiaomian", CharacterExpression::Idle, 344, 416,
            creamChibi
                ? CharacterImageGeometry{1122, 1402, 561.0f, 1366.0f}
                : CharacterImageGeometry{1024, 1536, 512.0f, 1480.0f},
            creamChibi
                ? CharacterInteractionRegion{250.0f / 1122, 100.0f / 1402, 855.0f / 1122, 640.0f / 1402}
                : detailed
                ? CharacterInteractionRegion{340.0f / 1024, 160.0f / 1536, 680.0f / 1024, 455.0f / 1536}
                : CharacterInteractionRegion{295.0f / 1024, 240.0f / 1536, 735.0f / 1024, 620.0f / 1536},
            std::move(expressions), {});
        definition.appearanceId_ = appearanceId;
        definition.imageInterpolation_ = CharacterImageInterpolation::NearestNeighbor;
        definition.walkTimingPolicy_ = CharacterWalkTimingPolicy::AuthoredFrameDurations;
        if (creamChibi)
        {
            definition.effectAssets_ = CreateChibiEffectAssets(root);
            std::vector<CharacterAnimationFrame> blinkFrames{{std::nullopt, std::chrono::milliseconds(25)}};
            const auto blinkPath = [&root](int phase)
            {
                auto number = std::to_wstring(phase);
                number.insert(0, 2 - number.size(), L'0');
                return root / L"native_blink" / (L"phase_" + number + L".png");
            };
            for (int phase = 1; phase <= 11; ++phase)
                blinkFrames.push_back({blinkPath(phase), std::chrono::milliseconds(10)});
            blinkFrames.push_back({blinkPath(12), std::chrono::milliseconds(70)});
            for (int phase = 11; phase >= 1; --phase)
                blinkFrames.push_back({blinkPath(phase), std::chrono::milliseconds(16)});
            blinkFrames.push_back({std::nullopt, std::chrono::milliseconds(25)});
            definition.animationClips_.emplace_back(CharacterAnimationKind::Blink,
                CharacterExpression::Idle, std::move(blinkFrames));
            const std::filesystem::path sceneRoot = L"assets/scenes/chibi_pixel_daily_v2";
            for (const auto& scene : ChibiPixelScenes)
            {
                const auto layout = GetChibiPixelSceneLayoutV2(scene.id);
                if (layout.empty()) continue;
                std::vector<CharacterAnimationFrame> frames;
                for (const auto& frame : layout)
                    frames.push_back({sceneRoot / frame.atlas, std::chrono::milliseconds(frame.durationMs),
                        frame.source, frame.destination});
                definition.animationClips_.emplace_back(scene.kind, CharacterExpression::Idle, std::move(frames));
            }
        }
        if (includeDirectionalWalking && creamChibi)
        {
            auto walking = CreateChibiNativeWalkingClips();
            for (auto& clip : walking) definition.animationClips_.push_back(std::move(clip));
            constexpr double nativeScale=11.0/3.0;
            definition.walkingProfile_ = CharacterWalkingProfile{16*nativeScale,
                {16*nativeScale,16*nativeScale,16*nativeScale,16*nativeScale,
                 16*nativeScale,16*nativeScale,16*nativeScale,16*nativeScale}};
        }
        else if (includeDirectionalWalking && HasDirectionalPngWalking(appearanceId))
        {
            constexpr std::array durations{185, 175, 165, 185, 185, 175, 165, 185};
            for (const auto direction : CharacterWalkDirections)
            {
                const auto layout = GetPixelThemeAtlasLayout(appearanceId, direction);
                if (std::any_of(layout.begin(), layout.end(), [](const auto& frame)
                    { return frame.source.width == 0 || frame.source.height == 0; })) continue;
                const auto path = root / L"walk"
                    / (L"walk_" + std::wstring(GetCharacterWalkFileToken(direction)) + L".png");
                std::vector<CharacterAnimationFrame> frames;
                for (std::size_t index = 0; index < layout.size(); ++index)
                {
                    frames.push_back({path, std::chrono::milliseconds(durations[index]),
                        layout[index].source, layout[index].destination});
                }
                definition.animationClips_.emplace_back(GetCharacterWalkAnimationKind(direction),
                    CharacterExpression::Idle, std::move(frames));
            }
        }
        return definition;
    }

    if (appearanceId == L"walk_3d_trial_v1")
    {
        std::vector<CharacterExpressionAsset> expressions;
        for (const auto& info : CharacterExpressions)
        {
            expressions.push_back({info.expression, WalkingTrialRoot / L"idle.png"});
        }
        CharacterDefinition definition(
            "xiaomian", CharacterExpression::Idle, 344, 416,
            CharacterImageGeometry{1024, 1536, 512.0f, 1510.0f},
            CharacterInteractionRegion{0.40f, 0.13f, 0.58f, 0.30f},
            std::move(expressions),
            includeDirectionalWalking ? CreateTrialWalkingClips()
                : std::vector<CharacterAnimationClip>{});
        definition.appearanceId_ = appearanceId;
        // Calibrated from the source's 1.3-metre root-motion stride. With the
        // horizontal camera, this is a side-view distance; the other screen
        // directions remain a semantic roaming trial, not a ground projection.
        definition.walkingProfile_ = CharacterWalkingProfile{935.925739};
        return definition;
    }

    if (appearanceId != L"chibi_v1")
    {
        const auto geometry = GetAppearanceGeometry(appearanceId);
        const auto root = PackRoot / appearanceId;
        const bool hasExpressions = HasExpandedCharacterExpressions(appearanceId);
        const auto expressionRoot = hasExpressions
            ? std::filesystem::path(L"assets/characters/xiaomian")
                / (appearanceId == L"christmas_v1" ? L"christmas_comfyui_v1"
                    : appearanceId == L"winter_v1" ? L"winter_comfyui_v1" : L"cream_knit_comfyui_v1")
            : root;
        CharacterDefinition definition(
            "xiaomian", CharacterExpression::Idle, 344, 416,
            CharacterImageGeometry{1024, 1536, geometry.anchorX, geometry.anchorY},
            CharacterInteractionRegion{0.28f, 0.02f, 0.71f, 0.28f},
            {
                {CharacterExpression::Idle, root / L"idle.png"},
                {CharacterExpression::Smile, expressionRoot / (hasExpressions ? L"smile.png" : L"idle.png")},
                {CharacterExpression::Happy, expressionRoot / (hasExpressions ? L"happy.png" : L"idle.png")},
                {CharacterExpression::Shy, expressionRoot / (hasExpressions ? L"shy.png" : L"idle.png")},
                {CharacterExpression::Thinking, expressionRoot / (hasExpressions ? L"thinking.png" : L"idle.png")},
                {CharacterExpression::Surprised, expressionRoot / (hasExpressions ? L"surprised.png" : L"idle.png")},
                {CharacterExpression::Sad, expressionRoot / (hasExpressions ? L"sad.png" : L"idle.png")},
                {CharacterExpression::Sleepy, expressionRoot / (hasExpressions ? L"sleepy.png" : L"idle.png")},
                {CharacterExpression::Wink, expressionRoot / (hasExpressions ? L"wink.png" : L"idle.png")},
                {CharacterExpression::Starry, expressionRoot / (hasExpressions ? L"starry.png" : L"idle.png")},
                {CharacterExpression::Curious, expressionRoot / (hasExpressions ? L"question.png" : L"idle.png")}
            },
            {});
        definition.appearanceId_ = appearanceId;
        AddExpandedExpressionAssets(definition.expressionAssets_, hasExpressions
            ? std::filesystem::path(L"assets/characters/xiaomian")
                / (appearanceId == L"christmas_v1" ? L"christmas_expressions_v2"
                    : appearanceId == L"winter_v1" ? L"winter_expressions_v2" : L"cream_knit_expressions_v2")
            : std::filesystem::path{});
        if (appearanceId == L"cream_knit_v1")
        {
            definition.poseAssets_ = CreateCreamPoseAssets();
            // The supplied full-frame animations remain available for offline
            // asset checks. Everyday interaction uses the existing expressions.
            if (includeExperimentalAnimations)
            {
                definition.animationClips_ = CreateCreamAnimationClips();
            }
        }
        if (includeDirectionalWalking && HasDirectionalPngWalking(appearanceId))
        {
            RegisterDirectionalWalkingClips(definition.animationClips_, root / L"walk_8dir_v1");
            definition.walkTimingPolicy_ = CharacterWalkTimingPolicy::AuthoredFrameDurations;
        }
        definition.effectAssets_ = CreateEffectAssets(appearanceId);
        return definition;
    }

    auto definition = CharacterDefinition(
        "xiaomian",
        CharacterExpression::Idle,
        344,
        416,
        CharacterImageGeometry{1024, 1536, 522.0f, 1510.0f},
        CharacterInteractionRegion{0.20f, 0.015f, 0.80f, 0.38f},
        {
            {
                CharacterExpression::Idle,
                L"assets/characters/xiaomian/chibi_v1/idle.png"},
            {
                CharacterExpression::Smile,
                L"assets/characters/xiaomian/chibi_v1/smile.png"},
            {
                CharacterExpression::Happy,
                L"assets/characters/xiaomian/chibi_v1/happy.png"},
            {
                CharacterExpression::Shy,
                L"assets/characters/xiaomian/chibi_v1/shy.png"},
            {
                CharacterExpression::Thinking,
                L"assets/characters/xiaomian/chibi_v1/thinking.png"},
            {
                CharacterExpression::Surprised,
                L"assets/characters/xiaomian/chibi_v1/surprised.png"},
            {
                CharacterExpression::Sad,
                L"assets/characters/xiaomian/chibi_v1/thinking.png"},
            {
                CharacterExpression::Sleepy,
                L"assets/characters/xiaomian/chibi_v1/idle.png"},
            {
                CharacterExpression::Wink,
                L"assets/characters/xiaomian/chibi_v1/smile.png"},
            {
                CharacterExpression::Starry,
                L"assets/characters/xiaomian/chibi_v1/happy.png"},
            {
                CharacterExpression::Curious,
                L"assets/characters/xiaomian/chibi_v1/thinking.png"}
        },
        {
            CharacterAnimationClip(
                CharacterAnimationKind::Blink,
                CharacterExpression::Idle,
                {
                    {std::nullopt, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_03.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_04.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_06.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_01.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_02.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_05.png"}, std::chrono::milliseconds(32)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_01.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_06.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_04.png"}, std::chrono::milliseconds(16)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/idle_blink_03.png"}, std::chrono::milliseconds(16)},
                    {std::nullopt, std::chrono::milliseconds(18)}
                }),
            CharacterAnimationClip(
                CharacterAnimationKind::WalkRight,
                CharacterExpression::Idle,
                {
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_01.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_02.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_03.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_04.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_05.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_06.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_07.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_right_08.png"}, std::chrono::milliseconds(120)}
                }),
            CharacterAnimationClip(
                CharacterAnimationKind::WalkLeft,
                CharacterExpression::Idle,
                {
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_01.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_02.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_03.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_04.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_05.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_06.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_07.png"}, std::chrono::milliseconds(120)},
                    {std::filesystem::path{L"assets/characters/xiaomian/chibi_v1/xiaomian_walk_left_08.png"}, std::chrono::milliseconds(120)}
                })
        });
    AddExpandedExpressionAssets(definition.expressionAssets_);
    definition.effectAssets_ = CreateEffectAssets(appearanceId);
    return definition;
}

const std::string& CharacterDefinition::GetCharacterId() const noexcept
{
    return characterId_;
}

const std::wstring& CharacterDefinition::GetAppearanceId() const noexcept
{
    return appearanceId_;
}

CharacterExpression CharacterDefinition::GetDefaultExpression() const noexcept
{
    return defaultExpression_;
}

unsigned int CharacterDefinition::GetViewportWidthDip() const noexcept
{
    return viewportWidthDip_;
}

unsigned int CharacterDefinition::GetViewportHeightDip() const noexcept
{
    return viewportHeightDip_;
}

const CharacterImageGeometry& CharacterDefinition::GetImageGeometry() const noexcept
{
    return imageGeometry_;
}

CharacterImageInterpolation CharacterDefinition::GetImageInterpolation() const noexcept
{
    return imageInterpolation_;
}

const CharacterInteractionRegion&
CharacterDefinition::GetHeadInteractionRegion() const noexcept
{
    return headInteractionRegion_;
}

const std::vector<CharacterExpressionAsset>& CharacterDefinition::GetExpressionAssets() const noexcept
{
    return expressionAssets_;
}

const std::vector<CharacterPoseAsset>& CharacterDefinition::GetPoseAssets() const noexcept
{
    return poseAssets_;
}

const std::vector<CharacterEffectAsset>& CharacterDefinition::GetEffectAssets() const noexcept
{
    return effectAssets_;
}

const std::vector<CharacterAnimationClip>& CharacterDefinition::GetAnimationClips() const noexcept
{
    return animationClips_;
}

const std::optional<CharacterWalkingProfile>& CharacterDefinition::GetWalkingProfile() const noexcept
{
    return walkingProfile_;
}

CharacterWalkTimingPolicy CharacterDefinition::GetWalkTimingPolicy() const noexcept
{
    return walkTimingPolicy_;
}

const CharacterAnimationClip* CharacterDefinition::FindAnimationClip(
    CharacterAnimationKind kind,
    CharacterExpression baseExpression) const noexcept
{
    for (const CharacterAnimationClip& clip : animationClips_)
    {
        if (clip.GetKind() == kind
            && clip.GetBaseExpression() == baseExpression)
        {
            return &clip;
        }
    }

    return nullptr;
}

const std::filesystem::path& CharacterDefinition::GetAssetRelativePath(
    CharacterExpression expression) const
{
    for (const CharacterExpressionAsset& asset : expressionAssets_)
    {
        if (asset.expression == expression)
        {
            return asset.relativePath;
        }
    }

    throw std::out_of_range("The character definition does not contain the requested expression.");
}

CharacterDefinition::CharacterDefinition(
    std::string characterId,
    CharacterExpression defaultExpression,
    unsigned int viewportWidthDip,
    unsigned int viewportHeightDip,
    CharacterImageGeometry imageGeometry,
    CharacterInteractionRegion headInteractionRegion,
    std::vector<CharacterExpressionAsset> expressionAssets,
    std::vector<CharacterAnimationClip> animationClips)
    : characterId_(std::move(characterId)),
      defaultExpression_(defaultExpression),
      viewportWidthDip_(viewportWidthDip),
      viewportHeightDip_(viewportHeightDip),
      imageGeometry_(imageGeometry),
      headInteractionRegion_(headInteractionRegion),
      expressionAssets_(std::move(expressionAssets)),
      animationClips_(std::move(animationClips))
{
}
