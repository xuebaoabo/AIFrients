#include "character/DesktopLifeRequests.h"
#include "character/DesktopLifeCatalog.h"

#include <iostream>
#include <string>
#include <string_view>

namespace
{
struct Case final
{
    std::wstring_view request;
    std::string_view expected;
};

void Expect(bool condition, std::string_view message, int& checks, int& failures)
{
    ++checks;
    if (!condition)
    {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}
}

int main()
{
    int checks = 0;
    int failures = 0;
    constexpr Case Cases[]{
        {L"打招呼", "desktop.greet"},
        {L"挥挥手", "desktop.greet"},
        {L"眨眼", "desktop.blink"},
        {L"眨眨眼", "desktop.blink"},
        {L"眨一下眼", "desktop.blink"},
        {L"喝口茶", "desktop.tea"},
        {L"喝杯茶", "desktop.tea"},
        {L"翻一页", "desktop.pageTurn"},
        {L"翻页", "desktop.pageTurn"},
        {L"笑一笑", "desktop.smile"},
        {L"闭眼休息", "desktop.rest"},
        {L"听我说说", "desktop.listen"},
        {L"站起来", "desktop.sofaStand"},
        {L"坐到沙发上", "desktop.sofaSit"},
        {L"出去一下", "desktop.sofaLeave"},
        {L"回来陪我", "desktop.sofaReturn"},
        {L"换一套衣服", "desktop.sofaChange"},
        {L"换衣服", "desktop.sofaChange"},
        {L"安静看书", "desktop.read"}
    };
    for (const auto& test : Cases)
    {
        for (const auto& message : {std::wstring(test.request),
            L"小棉，请帮我" + std::wstring(test.request) + L"吧！",
            L" \t\u3000请你" + std::wstring(test.request) + L"。\r\n"})
        {
            const auto result = ParseDesktopLifeRequest(message);
            Expect(result == test.expected && result && FindDesktopLifeAction(*result) != nullptr,
                "complete desktop requests preserve their action with common address, courtesy and punctuation",
                checks, failures);
        }
    }
    Expect(ParseDesktopLifeRequest(L"小棉，麻烦你帮我翻一页书吧～") == "desktop.pageTurn"
        && ParseDesktopLifeRequest(L"请喝一口茶吧") == "desktop.tea"
        && ParseDesktopLifeRequest(L"小棉闭眼休息一下") == "desktop.rest"
        && ParseDesktopLifeRequest(L"小棉，听我讲讲") == "desktop.listen"
        && ParseDesktopLifeRequest(L"小棉，喝杯茶吧？") == "desktop.tea",
        "natural short aliases remain intentional full requests", checks, failures);

    for (const std::wstring_view message : {
        L"", L" ！。 ", L"你好", L"小棉你好", L"小棉", L"请", L"帮我", L"吧",
        L"点头", L"点点头", L"点个头", L"请点头", L"小棉，帮我点个头吧",
        L"不要挥挥手", L"请不要眨眼", L"小棉，别喝口茶吧", L"不必闭眼休息", L"不用听我说说",
        L"不要站起来", L"你为什么出去一下", L"她回来陪我", L"“换一套衣服”", L"坐下然后换件衣服",
        L"我刚刚喝杯茶", L"你已经眨眼了", L"昨天她安静看书", L"小棉说要翻页", L"她说笑一笑",
        L"你会挥挥手吗", L"要不要喝杯茶", L"为什么闭眼休息", L"安静看书是什么意思",
        L"如果我让你眨眼", L"你喝口茶了吗",
        L"挥挥手再眨眼", L"请喝口茶，然后翻页吧", L"小棉，笑一笑；闭眼休息", L"听我说说，安静看书",
        L"“挥挥手”", L"\"翻页\"", L"例如：喝口茶", L"听我说说这个故事", L"翻，页", L"帮我帮我眨眼"})
    {
        Expect(!ParseDesktopLifeRequest(message),
            "negation, questions, quoted commands, narration and compound requests do not trigger by substring",
            checks, failures);
    }
    Expect(!ParseDesktopLifeRequest(std::wstring(256, L' ') + L"挥挥手"),
        "only short complete messages enter the local interaction parser", checks, failures);
    for (const auto message : {L"站起来", L"坐下", L"出去一下", L"回来陪我", L"换一套衣服"})
    {
        const auto action = ParseDesktopLifeRequest(message);
        Expect(action && AllowsDesktopLifeChatAction(*action, L"realistic_xiaomian_sofa_v3")
            && AllowsDesktopLifeChatAction(*action, L"cartoon_xiaomian_sofa_v1")
            && AllowsDesktopLifeChatAction(*action, L"realistic_sofa_v1"),
            "explicit physical requests reach both sofa graphs; installed routes are checked by the controller", checks, failures);
        Expect(action && !AllowsDesktopLifeChatAction(*action, L"realistic_sofa_close_v2")
            && !AllowsDesktopLifeChatAction(*action, L"static"),
            "greeting-only and static scenes cannot dispatch unsupported physical requests", checks, failures);
    }
    const auto greeting = ParseDesktopLifeRequest(L"挥挥手");
    Expect(greeting && AllowsDesktopLifeChatAction(*greeting, L"realistic_reading_v1")
        && !AllowsDesktopLifeChatAction(*greeting, L"realistic_sofa_close_v2")
        && !AllowsDesktopLifeChatAction(*greeting, L"realistic_xiaomian_sofa_v3")
        && !AllowsDesktopLifeChatAction(*greeting, L"cartoon_xiaomian_sofa_v1"),
        "a reading wave must not start the close-up's unrelated fixed spoken line", checks, failures);
    Expect(!AllowsDesktopLifeChatAction("desktop.greet", L"unknown-scene")
        && !AllowsDesktopLifeChatAction("desktop.tea", L"realistic_xiaomian_sofa_v3")
        && !AllowsDesktopLifeChatAction("desktop.tea", L"cartoon_xiaomian_sofa_v1"),
        "dispatch remains scoped to the selected scene's actual action catalog", checks, failures);
    std::cout << "Desktop life requests: " << checks << " checks, " << failures << " failures.\n";
    return failures == 0 ? 0 : 1;
}
