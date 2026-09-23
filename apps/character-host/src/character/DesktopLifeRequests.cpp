#include "character/DesktopLifeRequests.h"

namespace
{
struct Request final
{
    std::wstring_view text;
    std::string_view action;
};

constexpr Request Requests[]{
    {L"站起来", "desktop.sofaStand"},
    {L"起身", "desktop.sofaStand"},
    {L"坐下", "desktop.sofaSit"},
    {L"坐到沙发上", "desktop.sofaSit"},
    {L"坐回沙发", "desktop.sofaSit"},
    {L"沙发坐坐", "desktop.sofaSit"},
    {L"出去一下", "desktop.sofaLeave"},
    {L"走出屏幕", "desktop.sofaLeave"},
    {L"离开一下", "desktop.sofaLeave"},
    {L"回来陪我", "desktop.sofaReturn"},
    {L"回来吧", "desktop.sofaReturn"},
    {L"回来", "desktop.sofaReturn"},
    {L"走回来", "desktop.sofaReturn"},
    {L"换一套衣服", "desktop.sofaChange"},
    {L"去换衣服", "desktop.sofaChange"},
    {L"换件衣服", "desktop.sofaChange"},
    {L"换衣服", "desktop.sofaChange"},
    {L"打招呼", "desktop.greet"},
    {L"打个招呼", "desktop.greet"},
    {L"挥挥手", "desktop.greet"},
    {L"挥手", "desktop.greet"},
    {L"挥一下手", "desktop.greet"},
    {L"眨眼", "desktop.blink"},
    {L"眨眨眼", "desktop.blink"},
    {L"眨一下眼", "desktop.blink"},
    {L"喝口茶", "desktop.tea"},
    {L"喝杯茶", "desktop.tea"},
    {L"喝一口茶", "desktop.tea"},
    {L"喝茶", "desktop.tea"},
    {L"翻一页", "desktop.pageTurn"},
    {L"翻页", "desktop.pageTurn"},
    {L"翻一页书", "desktop.pageTurn"},
    {L"翻到下一页", "desktop.pageTurn"},
    {L"笑一笑", "desktop.smile"},
    {L"笑一下", "desktop.smile"},
    {L"笑一个", "desktop.smile"},
    {L"微笑一下", "desktop.smile"},
    {L"对我笑笑", "desktop.smile"},
    {L"闭眼休息", "desktop.rest"},
    {L"闭眼休息一下", "desktop.rest"},
    {L"休息一下", "desktop.rest"},
    {L"听我说说", "desktop.listen"},
    {L"听我说", "desktop.listen"},
    {L"听我讲讲", "desktop.listen"},
    {L"安静看书", "desktop.read"},
    {L"安静读书", "desktop.read"},
    {L"看会儿书", "desktop.read"},
    {L"读会儿书", "desktop.read"}
};

std::wstring_view Trim(std::wstring_view message) noexcept
{
    // Quotation marks are deliberately absent: quoting a command is not
    // necessarily asking the companion to perform it.
    constexpr std::wstring_view delimiters = L" \t\r\n\v\f\u3000.,!?;:，。！？；：、~～…";
    while (!message.empty() && delimiters.find(message.front()) != std::wstring_view::npos)
        message.remove_prefix(1);
    while (!message.empty() && delimiters.find(message.back()) != std::wstring_view::npos)
        message.remove_suffix(1);
    return message;
}

bool RemovePrefix(std::wstring_view& message, std::wstring_view prefix) noexcept
{
    if (!message.starts_with(prefix)) return false;
    message = Trim(message.substr(prefix.size()));
    return true;
}
}

std::optional<std::string_view> ParseDesktopLifeRequest(std::wstring_view message) noexcept
{
    if (message.size() > 128) return std::nullopt;
    message = Trim(message);
    RemovePrefix(message, L"小棉");
    if (!RemovePrefix(message, L"请你") && !RemovePrefix(message, L"请"))
        RemovePrefix(message, L"麻烦你");
    RemovePrefix(message, L"帮我");
    if (message.ends_with(L"吧")) message = Trim(message.substr(0, message.size() - 1));
    for (const auto& request : Requests)
    {
        if (message == request.text) return request.action;
    }
    return std::nullopt;
}
