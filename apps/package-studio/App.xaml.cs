using System.Windows;
using System.Windows.Threading;

namespace AIFriendsPackageStudio;

public partial class App : Application
{
    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        string? projectPath = null;
        bool selfTest = false;
        for (int index = 0; index < e.Args.Length; index++)
        {
            if (e.Args[index] == "--project" && index + 1 < e.Args.Length)
                projectPath = e.Args[++index];
            else if (e.Args[index] == "--self-test-ui")
                selfTest = true;
        }

        try
        {
            var window = new MainWindow(projectPath, selfTest);
            MainWindow = window;
            window.Show();
            if (selfTest)
            {
                window.Dispatcher.BeginInvoke(DispatcherPriority.ApplicationIdle, new Action(() =>
                {
                    window.UpdateLayout();
                    Shutdown(window.ValidateLayout() ? 0 : 2);
                }));
            }
        }
        catch (Exception exception)
        {
            if (!selfTest)
                MessageBox.Show($"打包工坊暂时无法打开。\n\n{exception.Message}", "AI Friends 打包工坊", MessageBoxButton.OK, MessageBoxImage.Error);
            Shutdown(1);
        }
    }
}
