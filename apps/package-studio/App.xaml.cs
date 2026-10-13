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
        string? selfTestOutput = null;
        for (int index = 0; index < e.Args.Length; index++)
        {
            if (e.Args[index] == "--project" && index + 1 < e.Args.Length)
                projectPath = e.Args[++index];
            else if (e.Args[index] == "--self-test-ui")
                selfTest = true;
            else if (e.Args[index] == "--self-test-output" && index + 1 < e.Args.Length)
                selfTestOutput = e.Args[++index];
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
                    try { Shutdown(window.ValidateLayout(selfTestOutput) ? 0 : 2); }
                    catch (Exception exception)
                    {
                        Console.Error.WriteLine(exception);
                        Shutdown(3);
                    }
                }));
            }
        }
        catch (Exception exception)
        {
            if (selfTest && selfTestOutput is not null)
            {
                System.IO.Directory.CreateDirectory(selfTestOutput);
                System.IO.File.WriteAllText(System.IO.Path.Combine(selfTestOutput, "startup-error.txt"), exception.ToString());
            }
            if (!selfTest)
                MessageBox.Show($"打包工坊暂时无法打开。\n\n{exception.Message}", "AI Friends 打包工坊", MessageBoxButton.OK, MessageBoxImage.Error);
            Shutdown(1);
        }
    }
}
