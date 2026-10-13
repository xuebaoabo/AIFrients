using System;
using System.Diagnostics;
using System.Globalization;
using System.Security.Principal;
using System.Threading;
using System.Windows;
using System.Windows.Media;
using Microsoft.Win32;
using Wpf.Ui.Appearance;

namespace AIFriendsControlCenter;

/// <summary>Owns the on-demand process and the current user/session instance guard.</summary>
public partial class App : Application
{
    private Mutex? _instanceMutex;
    private bool _ownsMutex;
    private Mutex? _editorMutex;
    private bool _ownsEditorMutex;
    private Mutex? _runningMarker;
    private ControlCenterActivation? _activation;

    protected override async void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);

        try
        {
            ApplySystemTheme();
            SystemEvents.UserPreferenceChanged += OnUserPreferenceChanged;
            using WindowsIdentity identity = WindowsIdentity.GetCurrent();
            string userSid = identity.User?.Value
                ?? throw new InvalidOperationException("The Windows user SID is unavailable.");
            using Process currentProcess = Process.GetCurrentProcess();
            string sessionId = currentProcess.SessionId.ToString(CultureInfo.InvariantCulture);
            string instanceKey = $"{userSid}.{sessionId}";
            string page = ControlCenterApplication.DefaultPage;
            for (int index = 0; index + 1 < e.Args.Length; index++)
                if (e.Args[index] == "--page") page = ControlCenterActivation.NormalizePage(e.Args[index + 1]);
            _activation = new ControlCenterActivation(instanceKey);
            // Coordinate startup with the native installer's per-user transaction.
            // Release before any await; Windows mutex ownership is thread-bound.
            using (Mutex maintenance = new(false, $"Global\\AIFriendsNext.Maintenance.{userSid}"))
            {
                if (!TryAcquire(maintenance))
                {
                    MessageBox.Show($"AI Friends Next 正在安装、更新或卸载，请完成后再打开{ControlCenterApplication.DisplayName}。",
                        ControlCenterApplication.DisplayName, MessageBoxButton.OK, MessageBoxImage.Information);
                    Shutdown();
                    return;
                }
                try
                {
                    _instanceMutex = new Mutex(false, $"Local\\AIFriendsNext.{ControlCenterApplication.InstanceName}.v1.{instanceKey}");
                    _ownsMutex = TryAcquire(_instanceMutex);
                    if (_ownsMutex)
                    {
                        // Native previews and Undo share one live configuration. Two editors
                        // must not reload or persist each other's unfinished preview transaction.
                        _editorMutex = new Mutex(false, $"Local\\AIFriendsNext.SettingsEditor.v1.{instanceKey}");
                        _ownsEditorMutex = TryAcquire(_editorMutex);
                        if (_ownsEditorMutex)
                            _runningMarker = new Mutex(false, $"Global\\AIFriendsNext.ControlCenter.Active.{userSid}");
                    }
                }
                finally
                {
                    maintenance.ReleaseMutex();
                }
            }

            if (!_ownsMutex)
            {
                await _activation.ForwardAsync(page);
                Shutdown();
                return;
            }

            if (!_ownsEditorMutex)
            {
                MessageBox.Show($"另一个设置程序正在使用当前小棉配置。请先保存并关闭它，再打开{ControlCenterApplication.DisplayName}。",
                    ControlCenterApplication.DisplayName, MessageBoxButton.OK, MessageBoxImage.Information);
                Shutdown(2);
                return;
            }

            MainWindow = new MainWindow(new ControlCenterClient(instanceKey), page);
            MainWindow.Show();
            _activation.Start((MainWindow)MainWindow);
        }
        catch (Exception exception)
        {
            Trace.TraceError("Control Center startup failed: {0}", exception.GetType().Name);
            MessageBox.Show(
                $"{ControlCenterApplication.DisplayName}暂时无法打开。请关闭后重试，并确认小棉正在运行。",
                ControlCenterApplication.DisplayName,
                MessageBoxButton.OK,
                MessageBoxImage.Information);
            Shutdown(1);
        }
    }

    protected override void OnExit(ExitEventArgs e)
    {
        SystemEvents.UserPreferenceChanged -= OnUserPreferenceChanged;
        _activation?.Dispose();
        if (_ownsEditorMutex) _editorMutex?.ReleaseMutex();
        _editorMutex?.Dispose();
        if (_ownsMutex)
        {
            _instanceMutex?.ReleaseMutex();
        }

        _instanceMutex?.Dispose();
        _runningMarker?.Dispose();
        base.OnExit(e);
    }

    private static bool TryAcquire(Mutex mutex)
    {
        try { return mutex.WaitOne(0); }
        catch (AbandonedMutexException) { return true; }
    }

    private void OnUserPreferenceChanged(object sender, UserPreferenceChangedEventArgs e)
    {
        if (!Dispatcher.HasShutdownStarted) Dispatcher.InvokeAsync(ApplySystemTheme);
    }

    private static void ApplySystemTheme()
    {
        try
        {
            object? lightTheme = Registry.GetValue(@"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", "AppsUseLightTheme", 1);
            ApplyTheme(lightTheme is int value && value == 0);
        }
        catch (Exception exception) when (exception is UnauthorizedAccessException or System.Security.SecurityException)
        {
            Trace.TraceWarning("System theme preference is unavailable; using the light theme.");
            ApplyTheme(false);
        }
    }

    internal static void ApplyTheme(bool dark)
    {
        ApplicationThemeManager.Apply(dark ? ApplicationTheme.Dark : ApplicationTheme.Light, Wpf.Ui.Controls.WindowBackdropType.None, false);
        string[] brushNames = ["Canvas", "Surface", "Sidebar", "Accent", "AccentHover", "AccentSoft", "TextPrimary", "TextSecondary", "Border", "Warning", "WarningSoft", "WarningBorder", "Error", "ErrorSoft", "NeutralSoft"];
        string[] lightColors = ["#EFF8F8", "#FFFFFF", "#E9F4F4", "#267F8C", "#1F6D78", "#DDF1F2", "#20353B", "#617A80", "#D5E5E7", "#86601D", "#FFF5E0", "#EBD8A9", "#AD4E4B", "#FCEDEA", "#E8F2F3"];
        string[] darkColors = ["#1B3034", "#263E43", "#22383C", "#8ECFD4", "#A7DEE0", "#305358", "#ECF5F4", "#A8C1C3", "#416168", "#F0C879", "#3D331B", "#675632", "#F0AAA3", "#492D2C", "#2B464B"];
        for (int index = 0; index < brushNames.Length; index++)
            Current.Resources[brushNames[index] + "Brush"] = new SolidColorBrush((Color)ColorConverter.ConvertFromString(dark ? darkColors[index] : lightColors[index]));
        string[] accentBrushes = ["SystemAccentColorPrimaryBrush", "SystemAccentColorSecondaryBrush", "TextControlFocusedBorderBrush", "SystemFillColorSuccessBrush"];
        foreach (string name in accentBrushes) Current.Resources[name] = Current.Resources["AccentBrush"];
        Current.Resources["TextFillColorPrimaryBrush"] = Current.Resources["TextPrimaryBrush"];
        Current.Resources["TextFillColorSecondaryBrush"] = Current.Resources["TextSecondaryBrush"];
        Current.Resources["ApplicationBackgroundBrush"] = Current.Resources["CanvasBrush"];
        Current.Resources["NavigationViewItemBackgroundSelected"] = Current.Resources["AccentSoftBrush"];
        Current.Resources["NavigationViewItemBackgroundPointerOver"] = Current.Resources["NeutralSoftBrush"];
        Current.Resources["SystemFillColorSuccessBackgroundBrush"] = Current.Resources["AccentSoftBrush"];
        Current.Resources["AccentTextBrush"] = new SolidColorBrush(dark ? Color.FromRgb(22, 37, 28) : Colors.White);
        Current.Resources["WorkbenchBackgroundBrush"] = dark
            ? new LinearGradientBrush(Color.FromRgb(23, 45, 50), Color.FromRgb(35, 64, 69), 35)
            : new LinearGradientBrush(Color.FromRgb(231, 246, 245), Color.FromRgb(205, 230, 232), 35);
        Current.Resources["WorkbenchPanelBrush"] = new SolidColorBrush((Color)ColorConverter.ConvertFromString(dark ? "#D9263E43" : "#DEFFFFFF"));
        Current.Resources["WorkbenchOutlineBrush"] = new SolidColorBrush((Color)ColorConverter.ConvertFromString(dark ? "#52747A" : "#CBE5E7"));
        Current.Resources["WorkbenchDotBrush"] = new SolidColorBrush((Color)ColorConverter.ConvertFromString(dark ? "#3F719096" : "#88FFFFFF"));
    }
}
