namespace AIFriendsControlCenter;

/// <summary>Accepts only pages that ship in the user settings application.</summary>
internal static class ControlCenterNavigation
{
    public static string NormalizePage(string? page) => page switch
    {
        "ai" or "voice" or "character" or "data" or "privacy" or "usage" => page,
        _ => "general"
    };
}
