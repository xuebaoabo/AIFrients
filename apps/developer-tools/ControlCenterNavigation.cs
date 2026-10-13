namespace AIFriendsControlCenter;

/// <summary>Restricts the developer application to tuning and diagnostics pages.</summary>
internal static class ControlCenterNavigation
{
    public static string NormalizePage(string? page) => page switch
    {
        "ai" or "voice" or "character" or "usage" or "diagnostics" => page,
        _ => ControlCenterApplication.DefaultPage
    };
}
