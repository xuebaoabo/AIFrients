namespace AIFriendsControlCenter;

internal sealed partial class TuningViewModel
{
    /// <summary>Shares the pending credential with the developer editor without exposing stored secrets.</summary>
    public TuningFieldViewModel? ConsumerCredentialField =>
        _fieldDictionary.GetValueOrDefault("dialogue.deepSeek.apiKey");

    private void NotifyConsumerAiChanged() =>
        NotifyStateValue(ConsumerCredentialField, nameof(ConsumerCredentialField));
}
