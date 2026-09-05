using System.Windows;
using System.Windows.Controls;

namespace AIFriendsControlCenter;

/// <summary>Shows service summaries and the window's shared desktop/startup draft.</summary>
public partial class GeneralPage : UserControl
{
    private readonly MainWindow _shell;

    internal GeneralPage(SettingsSession settings, MainWindow shell)
    {
        InitializeComponent();
        _shell = shell;
        DataContext = settings;
    }

    private void OnOpenPage(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { Tag: string page }) _shell.ActivatePage(page);
    }
}

