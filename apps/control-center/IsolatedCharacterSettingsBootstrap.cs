#if AIFRIENDS_ISOLATED_CHARACTER_SETTINGS
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
#if AIFRIENDS_ISOLATED_COMPANION_HUB
using System.Diagnostics;
using System.Text.Json;
#endif

namespace AIFriendsControlCenter;

// Separate entry point: App's ordinary startup (and its real-user locks) is never invoked.
internal static class IsolatedCharacterSettingsBootstrap
{
    [STAThread]
    public static int Main(string[] args)
    {
        try
        {
            if (args.Length != 6 || args[0] != "--instance" || args[2] != "--data-root"
                || args[4] != "--page" || args[5] != "character") throw new ArgumentException("Explicit private arguments are required.");
            string key = args[1];
            if (key.Length != 42 || !key.StartsWith("character-", StringComparison.Ordinal)
                || key[10..].Any(c => !"0123456789abcdef".Contains(c))) throw new ArgumentException("Invalid private session ID.");
            string allowed = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "isolated-data"));
            string profile = Path.GetFullPath(args[3]);
            if (!Path.IsPathFullyQualified(args[3]) || !profile.StartsWith(allowed + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("Profile must be a strict child of this candidate's isolated-data directory.");
            for (DirectoryInfo? directory = new(profile); directory is not null; directory = directory.Parent)
                if ((directory.Attributes & FileAttributes.ReparsePoint) != 0) throw new IOException("Redirected profile is refused.");
            string marker = Path.Combine(profile, ".xiaomian-isolated-profile");
            if ((File.GetAttributes(marker) & FileAttributes.ReparsePoint) != 0
                || File.ReadAllText(marker) != "xiaomian-isolated-profile-v1\n") throw new IOException("Private profile marker is required.");
            var app = new PrivateCharacterApp(key, profile);
            app.InitializeComponent();
            return app.Run();
        }
        catch (Exception exception)
        {
            MessageBox.Show("隔离角色设置无法启动：" + exception.Message, "小棉 · 隔离角色体验", MessageBoxButton.OK, MessageBoxImage.Information);
            return 2;
        }
    }

    private sealed class PrivateCharacterApp(string key, string profile) : App
    {
        private Mutex? _privateMutex;
        private bool _ownsMutex;
        private ControlCenterActivation? _privateActivation;
        private readonly CancellationTokenSource _captureLifetime = new();
#if AIFRIENDS_ISOLATED_COMPANION_HUB
        private Process? _ownedHost;
#endif
        protected override async void OnStartup(StartupEventArgs e)
        {
            // Calling App.OnStartup would acquire real user maintenance/editor locks.
            try
            {
                ApplyTheme(false);
                _privateMutex = new Mutex(false, $"Local\\AIFriendsNext.IsolatedCharacterSettings.v1.{key}");
                try { _ownsMutex = _privateMutex.WaitOne(0); }
                catch (AbandonedMutexException) { _ownsMutex = true; }
                _privateActivation = new ControlCenterActivation(key);
                if (!_ownsMutex) { await _privateActivation.ForwardAsync("character"); Shutdown(); return; }
#if AIFRIENDS_ISOLATED_COMPANION_HUB
                if (!await AttachOwnedHostAsync()) { Shutdown(); return; }
#endif
                var window = new MainWindow(new ControlCenterClient(key), "character")
                { Title = "小棉 · 隔离角色体验设置" };
                window.ContentRendered += (_, _) =>
                {
                    // Keep the shared page/save handlers; omit destinations outside this session's capabilities.
                    foreach (RadioButton navigation in Descendants(window).OfType<RadioButton>())
                        if (navigation.Tag is string page && new[] { "general", "ai", "voice", "data", "privacy", "usage" }.Contains(page))
                            navigation.Visibility = Visibility.Collapsed;
                    foreach (TabItem tab in Descendants(window).OfType<TabItem>())
                        if (tab.Header is string title && title == "桌面场景") tab.Visibility = Visibility.Collapsed;
                };
                MainWindow = window;
                window.Show();
                _privateActivation.Start(window);
                _ = IsolatedCharacterWindowCapture.ListenAsync(window, key, profile, _captureLifetime.Token);
            }
            catch (Exception exception)
            {
                MessageBox.Show("私有设置连接失败：" + exception.Message, "小棉 · 隔离角色体验");
                Shutdown(1);
            }
        }
#if AIFRIENDS_ISOLATED_COMPANION_HUB
        private async Task<bool> AttachOwnedHostAsync()
        {
            string descriptor = Path.Combine(profile, "logs", $"character-session-{key[10..]}.json");
            byte[]? bytes = null;
            for (int attempt = 0; attempt < 40; ++attempt)
            {
                try
                {
                    if ((File.GetAttributes(descriptor) & FileAttributes.ReparsePoint) != 0)
                        throw new ArgumentException("Redirected host descriptor is refused.");
                    bytes = File.ReadAllBytes(descriptor); break;
                }
                catch (IOException) when (attempt < 39) { await Task.Delay(50); }
            }
            using JsonDocument document = JsonDocument.Parse(bytes ?? throw new IOException("Host descriptor unavailable."));
            JsonElement session = document.RootElement;
            if (session.GetProperty("instanceKey").GetString() != key
                || !session.GetProperty("experienceHub").GetBoolean()
                || session.GetProperty("networkEnabled").GetBoolean()
                || session.GetProperty("voiceEnabled").GetBoolean()
                || !string.Equals(Path.GetFullPath(session.GetProperty("dataRoot").GetString()!), profile, StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("This settings window requires its owned isolated experience.");
            try { _ownedHost = Process.GetProcessById(session.GetProperty("hostProcessId").GetInt32()); }
            catch (ArgumentException) { return false; }
#if AIFRIENDS_ISOLATED_COMPANION_PREFERENCES
            string expected = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "AIFriendsCharacterHostExperiencePreferences.exe"));
#elif AIFRIENDS_ISOLATED_COMPANION_STYLE
            string expected = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "AIFriendsCharacterHostExperienceStyle.exe"));
#else
            string expected = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "AIFriendsCharacterHostExperience.exe"));
#endif
            if (_ownedHost.HasExited) return false;
            if (!string.Equals(_ownedHost.MainModule?.FileName, expected, StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("Host executable does not match this experience candidate.");
            _ownedHost.EnableRaisingEvents = true;
            _ownedHost.Exited += (_, _) => Dispatcher.InvokeAsync(() =>
            {
                if (!Dispatcher.HasShutdownStarted) Shutdown();
            });
            return !_ownedHost.HasExited;
        }
#endif
        private static IEnumerable<DependencyObject> Descendants(DependencyObject parent)
        {
            for (int i = 0; i < VisualTreeHelper.GetChildrenCount(parent); i++)
            {
                DependencyObject child = VisualTreeHelper.GetChild(parent, i); yield return child;
                foreach (DependencyObject nested in Descendants(child)) yield return nested;
            }
        }
        protected override void OnExit(ExitEventArgs e)
        {
            _captureLifetime.Cancel();
#if AIFRIENDS_ISOLATED_COMPANION_HUB
            _ownedHost?.Dispose();
#endif
            _privateActivation?.Dispose();
            if (_ownsMutex) _privateMutex?.ReleaseMutex();
            _privateMutex?.Dispose();
            base.OnExit(e);
        }
    }
}
#endif
