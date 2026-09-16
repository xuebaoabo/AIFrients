using System.Windows;
using System.Windows.Controls;

namespace AIFriendsControlCenter;

/// <summary>Places a label beside its editor, or above it when the row becomes narrow.</summary>
public sealed class SettingRow : Panel
{
    private const double StackedWidth = 560;
    private const double ColumnGap = 24;
    private const double RowGap = 12;

    protected override Size MeasureOverride(Size availableSize)
    {
        if (InternalChildren.Count != 2) return base.MeasureOverride(availableSize);
        double width = double.IsFinite(availableSize.Width) ? availableSize.Width : StackedWidth;
        bool stacked = width < StackedWidth;
        double editorWidth = GetEditorWidth(width);
        InternalChildren[0].Measure(new Size(stacked ? width : width - editorWidth - ColumnGap, double.PositiveInfinity));
        InternalChildren[1].Measure(new Size(stacked ? width : editorWidth, double.PositiveInfinity));
        double height = stacked ? InternalChildren[0].DesiredSize.Height + RowGap + InternalChildren[1].DesiredSize.Height
            : Math.Max(InternalChildren[0].DesiredSize.Height, InternalChildren[1].DesiredSize.Height);
        return new Size(width, height);
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        if (InternalChildren.Count != 2) return finalSize;
        if (finalSize.Width < StackedWidth)
        {
            double labelHeight = InternalChildren[0].DesiredSize.Height;
            InternalChildren[0].Arrange(new Rect(0, 0, finalSize.Width, labelHeight));
            InternalChildren[1].Arrange(new Rect(0, labelHeight + RowGap, finalSize.Width, InternalChildren[1].DesiredSize.Height));
        }
        else
        {
            double editorWidth = GetEditorWidth(finalSize.Width);
            InternalChildren[0].Arrange(new Rect(0, 0, finalSize.Width - editorWidth - ColumnGap, finalSize.Height));
            InternalChildren[1].Arrange(new Rect(finalSize.Width - editorWidth, 0, editorWidth, finalSize.Height));
        }
        return finalSize;
    }

    private static double GetEditorWidth(double width) => Math.Clamp(width * 0.48, 320, 560);
}

/// <summary>Keeps summary cards equal in width and wraps them without scaling their text.</summary>
public sealed class AdaptiveColumns : Panel
{
    public static readonly DependencyProperty ColumnsProperty = DependencyProperty.Register(nameof(Columns), typeof(int), typeof(AdaptiveColumns),
        new FrameworkPropertyMetadata(2, FrameworkPropertyMetadataOptions.AffectsMeasure));
    public static readonly DependencyProperty MinimumColumnWidthProperty = DependencyProperty.Register(nameof(MinimumColumnWidth), typeof(double), typeof(AdaptiveColumns),
        new FrameworkPropertyMetadata(260d, FrameworkPropertyMetadataOptions.AffectsMeasure));
    public int Columns { get => (int)GetValue(ColumnsProperty); set => SetValue(ColumnsProperty, value); }
    public double MinimumColumnWidth { get => (double)GetValue(MinimumColumnWidthProperty); set => SetValue(MinimumColumnWidthProperty, value); }
    private const double Gap = 16;

    protected override Size MeasureOverride(Size availableSize)
    {
        double width = double.IsFinite(availableSize.Width) ? availableSize.Width : MinimumColumnWidth;
        int columns = GetColumnCount(width);
        double childWidth = Math.Max(0, (width - Gap * (columns - 1)) / columns);
        double height = 0;
        for (int index = 0; index < InternalChildren.Count; index += columns)
        {
            double rowHeight = 0;
            for (int column = 0; column < columns && index + column < InternalChildren.Count; column++)
            {
                UIElement child = InternalChildren[index + column];
                child.Measure(new Size(childWidth, double.PositiveInfinity));
                rowHeight = Math.Max(rowHeight, child.DesiredSize.Height);
            }
            height += rowHeight + (index == 0 ? 0 : Gap);
        }
        return new Size(width, height);
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        int columns = GetColumnCount(finalSize.Width);
        double childWidth = Math.Max(0, (finalSize.Width - Gap * (columns - 1)) / columns);
        double top = 0;
        for (int index = 0; index < InternalChildren.Count; index += columns)
        {
            double rowHeight = 0;
            for (int column = 0; column < columns && index + column < InternalChildren.Count; column++)
                rowHeight = Math.Max(rowHeight, InternalChildren[index + column].DesiredSize.Height);
            for (int column = 0; column < columns && index + column < InternalChildren.Count; column++)
                InternalChildren[index + column].Arrange(new Rect(column * (childWidth + Gap), top, childWidth, rowHeight));
            top += rowHeight + Gap;
        }
        return finalSize;
    }

    private int GetColumnCount(double width) => Math.Clamp((int)((width + Gap) / (MinimumColumnWidth + Gap)), 1,
        Math.Max(1, Math.Min(Columns, InternalChildren.Count)));
}
