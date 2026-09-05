using System.Collections.ObjectModel;

namespace AIFriendsControlCenter;

/// <summary>Updates the small native result lists without resetting their item containers.</summary>
internal static class CollectionUpdates
{
    public static bool Apply<T>(ObservableCollection<T> target, IReadOnlyList<T> source)
    {
        bool changed = false;
        for (int index = 0; index < source.Count; index++)
        {
            if (index < target.Count && EqualityComparer<T>.Default.Equals(target[index], source[index])) continue;
            int existingIndex = target.IndexOf(source[index]);
            if (existingIndex > index) target.Move(existingIndex, index);
            else if (index == target.Count) target.Add(source[index]);
            else if (source.Skip(index + 1).Contains(target[index])) target.Insert(index, source[index]);
            else target[index] = source[index];
            changed = true;
        }
        while (target.Count > source.Count)
        {
            target.RemoveAt(target.Count - 1);
            changed = true;
        }
        return changed;
    }
}
