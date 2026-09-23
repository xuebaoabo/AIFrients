#pragma once

#include <array>
#include <filesystem>
#include <string_view>

struct DesktopLifeAction final
{
    std::string_view id;
    std::wstring_view label;
    std::wstring_view file;
    std::wstring_view sceneId = L"realistic_reading_v1";
};

inline constexpr std::array DesktopLifeActions{
    DesktopLifeAction{"desktop.read", L"安静看书", L"reading.mp4"},
    DesktopLifeAction{"desktop.greet", L"打个招呼", L"greet.mp4"},
    DesktopLifeAction{"desktop.blink", L"眨眨眼", L"blink.mp4"},
    DesktopLifeAction{"desktop.tea", L"喝口茶吧", L"tea.mp4"},
    DesktopLifeAction{"desktop.pageTurn", L"翻一页书", L"page_turn.mp4"},
    DesktopLifeAction{"desktop.smile", L"对我笑笑", L"smile.mp4"},
    DesktopLifeAction{"desktop.rest", L"闭眼休息", L"rest.mp4"},
    DesktopLifeAction{"desktop.listen", L"听我说说", L"listen.mp4"},
    DesktopLifeAction{"desktop.sofaSit", L"沙发坐坐", L"", L"realistic_sofa_v1"},
    DesktopLifeAction{"desktop.sofaStand", L"站起来", L"", L"realistic_sofa_v1"},
    DesktopLifeAction{"desktop.sofaLeave", L"出去一下", L"", L"realistic_sofa_v1"},
    DesktopLifeAction{"desktop.sofaReturn", L"回来陪我", L"", L"realistic_sofa_v1"},
    DesktopLifeAction{"desktop.sofaChange", L"换一套衣服", L"", L"realistic_sofa_v1"},
    DesktopLifeAction{"desktop.greet", L"面对面打招呼", L"greet.mp4", L"realistic_sofa_close_v2"},
    DesktopLifeAction{"desktop.greet", L"面对面打招呼", L"greet.mp4", L"realistic_xiaomian_sofa_v3"},
    DesktopLifeAction{"desktop.sofaSit", L"沙发坐坐", L"", L"realistic_xiaomian_sofa_v3"},
    DesktopLifeAction{"desktop.sofaStand", L"站起来", L"", L"realistic_xiaomian_sofa_v3"},
    DesktopLifeAction{"desktop.sofaLeave", L"出去一下", L"", L"realistic_xiaomian_sofa_v3"},
    DesktopLifeAction{"desktop.sofaReturn", L"回来陪我", L"", L"realistic_xiaomian_sofa_v3"},
    DesktopLifeAction{"desktop.sofaChange", L"换一套衣服", L"", L"realistic_xiaomian_sofa_v3"},
    DesktopLifeAction{"desktop.greet", L"面对面打招呼", L"greet.mp4", L"cartoon_xiaomian_sofa_v1"},
    DesktopLifeAction{"desktop.sofaSit", L"沙发坐坐", L"", L"cartoon_xiaomian_sofa_v1"},
    DesktopLifeAction{"desktop.sofaStand", L"站起来", L"", L"cartoon_xiaomian_sofa_v1"},
    DesktopLifeAction{"desktop.sofaLeave", L"出去一下", L"", L"cartoon_xiaomian_sofa_v1"},
    DesktopLifeAction{"desktop.sofaReturn", L"回来陪我", L"", L"cartoon_xiaomian_sofa_v1"},
    DesktopLifeAction{"desktop.sofaChange", L"换一套衣服", L"", L"cartoon_xiaomian_sofa_v1"}
};

[[nodiscard]] inline constexpr bool UsesSeatedSofaGreeting(std::wstring_view sceneId) noexcept
{
    return sceneId == L"realistic_xiaomian_sofa_v3" || sceneId == L"cartoon_xiaomian_sofa_v1";
}

[[nodiscard]] inline constexpr bool IsDesktopSofaGraphScene(std::wstring_view sceneId) noexcept
{
    return sceneId == L"realistic_sofa_v1" || UsesSeatedSofaGreeting(sceneId);
}

[[nodiscard]] inline constexpr bool IsDesktopVideoScene(std::wstring_view sceneId) noexcept
{
    return sceneId == L"realistic_reading_v1" || sceneId == L"realistic_sofa_close_v2"
        || IsDesktopSofaGraphScene(sceneId);
}

[[nodiscard]] inline const DesktopLifeAction* FindDesktopLifeAction(std::string_view id,
    std::wstring_view sceneId = {}) noexcept
{
    for (const auto& action : DesktopLifeActions)
        if (action.id == id && (sceneId.empty() || action.sceneId == sceneId)) return &action;
    return nullptr;
}

[[nodiscard]] inline bool AllowsDesktopLifeChatAction(std::string_view id,
    std::wstring_view sceneId) noexcept
{
    if (!FindDesktopLifeAction(id, sceneId)) return false;
    if (sceneId == L"realistic_sofa_close_v2") return false;
    if (!UsesSeatedSofaGreeting(sceneId)) return true;
    // Physical requests can accompany ordinary chat. A fixed spoken greeting
    // remains an explicit button action, so it cannot conflict with live TTS.
    return id == "desktop.sofaSit" || id == "desktop.sofaStand" || id == "desktop.sofaLeave"
        || id == "desktop.sofaReturn" || id == "desktop.sofaChange";
}

[[nodiscard]] inline std::filesystem::path DesktopLifeFolder(const std::filesystem::path& root,
    std::wstring_view sceneId = L"realistic_reading_v1")
{
    // Only compiled scene names can select a resource directory.
    return root / L"assets/scenes" / (IsDesktopVideoScene(sceneId) ? sceneId : L"realistic_reading_v1");
}

enum class SofaPose { SeatedCream, StandingCream, AwayCream, SeatedBlue, StandingBlue, AwayBlue };

struct SofaSegment final
{
    std::wstring_view file;
    SofaPose from;
    SofaPose to;
};

// Each edge is an authored motion, starting from the preceding edge's endpoint.
// A missing edge is unavailable; the runtime never substitutes an unrelated clip.
inline constexpr std::array SofaSegments{
    SofaSegment{L"stand_cream.mp4", SofaPose::SeatedCream, SofaPose::StandingCream},
    SofaSegment{L"sit_cream.mp4", SofaPose::StandingCream, SofaPose::SeatedCream},
    SofaSegment{L"leave_cream.mp4", SofaPose::StandingCream, SofaPose::AwayCream},
    SofaSegment{L"return_cream.mp4", SofaPose::AwayCream, SofaPose::StandingCream},
    SofaSegment{L"change_blue.mp4", SofaPose::AwayCream, SofaPose::StandingBlue},
    SofaSegment{L"sit_blue.mp4", SofaPose::StandingBlue, SofaPose::SeatedBlue},
    SofaSegment{L"stand_blue.mp4", SofaPose::SeatedBlue, SofaPose::StandingBlue},
    SofaSegment{L"leave_blue.mp4", SofaPose::StandingBlue, SofaPose::AwayBlue},
    SofaSegment{L"return_blue.mp4", SofaPose::AwayBlue, SofaPose::StandingBlue},
    SofaSegment{L"change_cream.mp4", SofaPose::AwayBlue, SofaPose::StandingCream}
};
