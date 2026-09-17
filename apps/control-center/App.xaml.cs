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
            string page = "general";
            for (int index = 0; index + 1 < e.Args.Length; index++)
                if (e.Args[index] == "--page") page = ControlCenterActivation.NormalizePage(e.Args[index + 1]);
            _activation = new ControlCenterActivation(instanceKey);
            // Coordinate startup with the native installer's per-user transaction.
            // Release before any await; Windows mutex ownership is thread-bound.
            using (Mutex maintenance = new(false, $"Global\\AIFriendsNext.Maintenance.{userSid}"))
            {
                if (!TryAcquire(maintenance))
                {
                    MessageBox.Show("AI Friends Next 正在安装、更新或卸载，请完成后再打开控制中心。",
                        "AI Friends Next", MessageBoxButton.OK, MessageBoxImage.Information);
                    Shutdown();
                    return;
                }
                try
                {
                    _instanceMutex = new Mutex(false, $"Local\\AIFriendsNext.ControlCenter.v1.{instanceKey}");
                    _ownsMutex = TryAcquire(_instanceMutex);
                    if (_ownsMutex)
                        _runningMarker = new Mutex(false, $"Global\\AIFriendsNext.ControlCenter.Active.{userSid}");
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

            MainWindow = new MainWindow(new ControlCenterClient(instanceKey), page);
            MainWindow.Show();
            _activation.Start((MainWindow)MainWindow);
        }
        catch (Exception exception)
        {
            Trace.TraceError("Control Center startup failed: {0}", exception.GetType().Name);
            MessageBox.Show(
                "控制中心暂时无法打开。请关闭后重试，并确认小棉正在运行。",
                "AI Friends Next 控制中心",
                MessageBoxButton.OK,
                MessageBoxImage.Information);
            Shutdown(1);
        }
    }

    protected override void OnExit(ExitEventArgs e)
    {
        SystemEvents.UserPreferenceChanged -= OnUserPreferenceChanged;
        _activation?.Dispose();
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
        string[] lightColors = ["#F4F5F0", "#FFFFFF", "#E9EDE5", "#376653", "#294F40", "#E5EDDF", "#263C31", "#69776B", "#DFE5DA", "#86601D", "#FFF5E0", "#EBD8A9", "#AD4E4B", "#FCEDEA", "#EDF0E9"];
        string[] darkColors = ["#171E1A", "#232E27", "#1D2721", "#A3CEAD", "#C1DEC4", "#304735", "#EBF1E7", "#AEBFAC", "#3D4D40", "#F0C879", "#3D331B", "#675632", "#F0AAA3", "#492D2C", "#2B382D"];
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
        Current.Resources["AccentTextBrush"] = new SolidColorBrush(dark ? Color.FromRgb(21, 30, 27) : Colors.White);
    }
}
