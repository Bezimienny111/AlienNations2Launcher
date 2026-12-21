using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Markup;
using System.Windows.Media;
using Microsoft.Win32;

sealed class Launcher
{
    sealed class Installation
    {
        public string Source;
        public Profile Profile;
        public override string ToString() { return Profile.Label + "   ·   " + Path.GetPathRoot(Source).TrimEnd('\\'); }
    }

    static readonly string Root = AppDomain.CurrentDomain.BaseDirectory;
    static readonly string Preferences = Path.Combine(Root, "launcher.ini");
    static readonly string[] Fields = { "Mode", "Resolution", "HudScale", "FpsLimit", "PulseRate" };
    static readonly string[] Flags = { "ClipCursor", "SmoothFonts" };
    readonly Window window;
    readonly ComboBox games;
    readonly RadioButton dx, vk;
    readonly Button launch;
    readonly TextBlock error;
    readonly int width, height;
    bool loading, busy;
    T Find<T>(string name) where T : class { return (T)window.FindName(name); }
    ComboBox Box(string name) { return Find<ComboBox>(name); }
    Installation Current { get { return (Installation)games.SelectedItem; } }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    static extern uint GetPrivateProfileString(string section, string key, string fallback, StringBuilder value, int size, string path);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool WritePrivateProfileString(string section, string key, string value, string path);

    static string Read(string file, string key, string fallback)
    {
        var value = new StringBuilder(1024);
        GetPrivateProfileString(file == Preferences ? "Launcher" : "DX11", key, fallback, value, value.Capacity, file);
        return value.ToString();
    }

    static void Write(string file, string key, string value)
    {
        if (Read(file, key, "") == value) return;
        if (!WritePrivateProfileString(file == Preferences ? "Launcher" : "DX11", key, value, file))
            throw new IOException("Nie udało się zapisać " + file);
    }

    static string Target(Installation game, bool vulkan)
    {
        return Path.Combine(Root, vulkan ? "Vulkan" : "DX11", game.Profile.Executable);
    }

    static bool Available(Installation game, bool vulkan)
    {
        var path = Target(game, vulkan);
        return File.Exists(Path.Combine(Path.GetDirectoryName(path), "AN2Display.dll"))
            && (!vulkan || File.Exists(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows),
                Environment.Is64BitOperatingSystem ? "SysWOW64" : "System32", "vulkan-1.dll")));
    }

    static IEnumerable<string> RegisteredGames()
    {
        foreach (var view in new[] { RegistryView.Registry32, RegistryView.Registry64 })
        using (var machine = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, view))
        using (var list = machine.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall"))
        {
            if (list == null) continue;
            foreach (var name in list.GetSubKeyNames())
            using (var app = list.OpenSubKey(name))
            {
                if (app == null) continue;
                string title = app.GetValue("DisplayName") as string;
                if (title == null || title.IndexOf("Nations", StringComparison.OrdinalIgnoreCase) < 0) continue;
                var dir = app.GetValue("InstallLocation") as string;
                if (!String.IsNullOrWhiteSpace(dir)) yield return dir;
            }
        }
    }

    Installation Identify(string source)
    {
        source = Path.GetFullPath(source);
        foreach (Installation game in games.Items)
            if (String.Equals(game.Source, source, StringComparison.OrdinalIgnoreCase)) return game;
        if (!File.Exists(source) || !String.Equals(Path.GetFileName(source), "Game.exe", StringComparison.OrdinalIgnoreCase)) return null;
        var profile = Profile.Identify(source);
        if (profile == null) return null;
        var found = new Installation { Source = source, Profile = profile };
        games.Items.Add(found);
        return found;
    }

    void Discover()
    {
        string previous = Read(Preferences, "Game", "");
        var candidates = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var dir in new[] { AppDomain.CurrentDomain.BaseDirectory, Environment.CurrentDirectory })
        {
            candidates.Add(Path.Combine(dir, "Bin", "Game.exe"));
            candidates.Add(Path.Combine(dir, "Game.exe"));
        }
        foreach (var drive in DriveInfo.GetDrives().Where(d => d.DriveType == DriveType.Fixed))
            foreach (var folder in new[] { "Gry", "Games", "GOG Games" })
                foreach (var p in Profile.Supported)
                    candidates.Add(Path.Combine(drive.Name, folder, p.Folder, "Bin", "Game.exe"));
        try {
            foreach (var dir in RegisteredGames()) candidates.Add(Path.Combine(dir, "Bin", "Game.exe"));
        } catch (UnauthorizedAccessException) { }
        if (File.Exists(previous)) candidates.Add(previous);
        foreach (string file in candidates)
        {
            try { Identify(file); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
        games.SelectedItem = games.Items.Cast<Installation>().FirstOrDefault(
            g => String.Equals(g.Source, previous, StringComparison.OrdinalIgnoreCase)) ?? games.Items.Cast<Installation>().FirstOrDefault();
        if (Current == null) SelectGame();
    }

    void Browse()
    {
        var picker = new OpenFileDialog { Title = "Wskaż Game.exe w katalogu Bin", Filter = "Gra (Game.exe)|Game.exe" };
        if (picker.ShowDialog(window) != true) return;
        try {
            var game = Identify(picker.FileName);
            if (game == null) throw new InvalidDataException("Nieznany plik Game.exe. Obsługiwane wydania to PL 1.0.0.25 i Gold 2.0.0.28.");
            games.SelectedItem = game;
            SelectGame();
        } catch (Exception ex) { MessageBox.Show(window, ex.Message, window.Title); }
    }

    void Status(string message)
    {
        error.Text = message;
        error.Visibility = message == "" ? Visibility.Collapsed : Visibility.Visible;
        launch.IsEnabled = message == "";
    }

    void SelectGame()
    {
        var game = Current;
        var location = Find<TextBlock>("Location");
        location.Text = game == null ? "Wskaż plik Game.exe przyciskiem folderu." : game.Source;
        location.ToolTip = location.Text;
        bool hasDx = game != null && Available(game, false);
        bool hasVk = game != null && Available(game, true);
        bool ready = hasDx || hasVk;
        Find<StackPanel>("Options").IsEnabled = ready;
        dx.IsEnabled = hasDx;
        vk.IsEnabled = hasVk;
        if (!ready) {
            Status(game == null ? "Nie znaleziono obsługiwanej instalacji." : "Brak gotowego renderera dla tej instalacji.");
            return;
        }
        loading = true;
        bool preferVk = vk.IsChecked == true || (dx.IsChecked != true && Read(Preferences, "Renderer", "VK") == "VK");
        (hasVk && (preferVk || !hasDx) ? vk : dx).IsChecked = true;
        loading = false;
        LoadSettings();
    }

    sealed class Choice
    {
        public string Key, Label;
        public override string ToString() { return Label; }
    }

    string Value(string key)
    {
        var choice = Box(key).SelectedItem as Choice;
        return choice == null ? null : choice.Key;
    }

    void Choices(string key, IEnumerable<string> values, string selected, Func<string, string> label)
    {
        var box = Box(key);
        var items = values.Select(v => new Choice { Key = v, Label = label(v) }).ToArray();
        box.ItemsSource = items;
        box.SelectedIndex = Math.Max(0, Array.FindIndex(items, item => item.Key == selected));
    }

    static bool Size(string text, out int w, out int h)
    {
        w = h = 0;
        var parts = text.Split('x');
        return parts.Length == 2 && Int32.TryParse(parts[0], out w) && Int32.TryParse(parts[1], out h)
            && w >= 800 && h >= 600 && w <= 16384 && h <= 16384;
    }

    void Scales(string selected)
    {
        int w, h;
        bool known = Size(Value("Resolution"), out w, out h);
        var values = new[] { 100, 125, 150, 175, 200 }
            .Where(s => s == 100 || !known || (w * 100 >= 805 * s && h * 100 >= 600 * s))
            .Select(s => s.ToString()).ToArray();
        Choices("HudScale", values, values.Contains(selected) ? selected : values.Last(), s => s + "%");
    }

    void LoadSettings()
    {
        if (loading || Current == null) return;
        loading = true;
        bool vulkan = vk.IsChecked == true;
        string file = Path.ChangeExtension(Target(Current, vulkan), ".ini");
        string mode = Read(file, "Mode", "1");
        Choices("Mode", vulkan ? new[] { "1", "2" } : new[] { "1", "2", "3" },
            vulkan && mode == "3" ? "2" : mode,
            m => m == "1" ? "Okno" : m == "2" ? "Pełny ekran bez ramki" : "Pełny ekran wyłączny");
        string saved = Read(file, "Resolution", "auto");
        string desktop = width + "x" + height;
        var sizes = new List<string> { "auto" };
        int w, h;
        foreach (string size in "800x600 1024x768 1280x720 1280x800 1280x1024 1366x768 1440x900 1600x900 1680x1050 1920x1080 1920x1200 2560x1080 2560x1440 3440x1440 3840x2160".Split(' '))
            if (Size(size, out w, out h) && w <= width && h <= height) sizes.Add(size);
        if (Size(desktop, out w, out h)) sizes.Add(desktop);
        if (Size(saved, out w, out h)) sizes.Add(saved);
        Choices("Resolution", sizes.Distinct(), saved, s => s == "auto" ? "Domyślna gry" :
            s.Replace("x", " × ") + (s == desktop ? "  (pulpit)" : ""));
        Scales(Read(file, "HudScale", "100"));
        Choices("FpsLimit", "30 60 75 90 120 144 165 180 240 360 0".Split(' '), Read(file, "FpsLimit", "60"),
            n => n == "0" ? "Bez limitu" : n + " FPS");
        Choices("PulseRate", new[] { "30", "60" }, Read(file, "PulseRate", "60"), n => n + " kroków/s");
        foreach (string flag in Flags) Find<CheckBox>(flag).IsChecked = Read(file, flag, "1") != "0";
        Status("");
        loading = false;
    }

    static ProcessStartInfo Prepare(Installation game, bool vulkan, bool checkOnly = false)
    {
        string bin = Path.GetDirectoryName(game.Source);
        string target = Target(game, vulkan);
        string directory = Path.GetDirectoryName(target);
        if (!Available(game, vulkan)) throw new IOException("Brak wybranego renderera.");
        foreach (var name in Profile.Supported.Select(p => Path.GetFileNameWithoutExtension(p.Executable)).Concat(new[] { "Game" }))
            if (Process.GetProcessesByName(name).Length != 0)
                throw new InvalidOperationException("Zamknij najpierw uruchomioną grę.");
        foreach (string dir in new[] { bin, directory })
            if (File.Exists(Path.Combine(dir, "ddraw.dll")))
                throw new IOException("Wykryto lokalną bibliotekę ddraw.dll w katalogu " + dir);
        foreach (string name in new[] { "Archive.dll", "Binkw32.dll", "Mss32.dll", @"..\DV2.ca", @"..\Music.ca" })
            if (!File.Exists(Path.Combine(bin, name)))
                throw new IOException("Brak pliku " + Path.GetFullPath(Path.Combine(bin, name)));
        game.Profile.PrepareCopy(game.Source, target, checkOnly);
        var start = new ProcessStartInfo(target) { WorkingDirectory = bin, UseShellExecute = false };
        start.EnvironmentVariables["PATH"] = bin + ";" + Environment.GetEnvironmentVariable("PATH");
        return start;
    }

    void Save(string file)
    {
        foreach (var key in Fields) Write(file, key, Value(key));
        foreach (var key in Flags) Write(file, key, Find<CheckBox>(key).IsChecked == true ? "1" : "0");
    }

    async void Launch()
    {
        if (busy || Current == null) return;
        var game = Current;
        bool vulkan = vk.IsChecked == true;
        busy = true;
        window.IsEnabled = false;
        Find<TextBlock>("LaunchText").Text = "Sprawdzanie…";
        try {
            var start = await Task.Run(() => Prepare(game, vulkan));
            if (!window.IsVisible) return;
            Save(Path.ChangeExtension(start.FileName, ".ini"));
            Write(Preferences, "Game", game.Source);
            Write(Preferences, "Renderer", vulkan ? "VK" : "DX");
            using (Process.Start(start)) { }
            window.Close();
        } catch (Exception ex) {
            MessageBox.Show(window, ex.Message, "Nie udało się uruchomić gry", MessageBoxButton.OK, MessageBoxImage.Warning);
        } finally {
            busy = false;
            Find<TextBlock>("LaunchText").Text = "Uruchom grę";
            window.IsEnabled = true;
        }
    }

    Launcher()
    {
        using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("Launcher.xaml"))
            window = (Window)XamlReader.Load(stream);
        var screen = System.Windows.Forms.Screen.PrimaryScreen.Bounds;
        width = screen.Width;
        height = screen.Height;
        games = Box("Game");
        dx = Find<RadioButton>("DX");
        vk = Find<RadioButton>("VK");
        error = Find<TextBlock>("Error");
        launch = Find<Button>("Launch");
        Find<Grid>("Header").MouseLeftButtonDown += (s, e) => window.DragMove();
        Find<Button>("Close").Click += (s, e) => window.Close();
        Find<Button>("Browse").Click += (s, e) => Browse();
        games.SelectionChanged += (s, e) => SelectGame();
        dx.Checked += (s, e) => LoadSettings();
        vk.Checked += (s, e) => LoadSettings();
        Box("Resolution").SelectionChanged += (s, e) => {
            if (!loading && Value("Resolution") != null) Scales(Value("HudScale"));
        };
        launch.Click += (s, e) => Launch();
        Discover();
        window.SourceInitialized += (s, e) => {
            double ratio = Math.Min(1, SystemParameters.WorkArea.Height / 600);
            if (ratio < 1) {
                window.Width *= ratio;
                Find<StackPanel>("Layout").LayoutTransform = new ScaleTransform(ratio, ratio);
            }
        };
    }

    void Check()
    {
        if (games.Items.Count == 0) throw new Exception("No installation found");
        int count = 0;
        foreach (Installation game in games.Items)
        {
            games.SelectedItem = game;
            foreach (var renderer in new[] { dx, vk })
            {
                if (!renderer.IsEnabled) continue;
                renderer.IsChecked = true;
                var start = Prepare(game, renderer == vk, true);
                if (!launch.IsEnabled || Box("Mode").Items.Count != (renderer == vk ? 2 : 3)
                    || Fields.Any(k => Value(k) == null)
                    || start.WorkingDirectory != Path.GetDirectoryName(game.Source))
                    throw new Exception("Invalid launch profile");
                Console.WriteLine("{0} {1} {2} {3} HUD={4} FPS={5}", game.Profile.Label, game.Source, renderer.Name,
                    Value("Resolution"), Value("HudScale"), Value("FpsLimit"));
                Box("Resolution").SelectedIndex = 1;
                if (Box("HudScale").Items.Count != 1 || Value("HudScale") != "100")
                    throw new Exception("Invalid HUD scale");
                ++count;
            }
        }
        if (count == 0) throw new Exception("No supported renderer");
    }

    [STAThread]
    static int Main(string[] args)
    {
        try {
            var app = new Application();
            var launcher = new Launcher();
            if (args.Contains("--check")) launcher.Check();
            else return app.Run(launcher.window);
            return 0;
        } catch (Exception ex) {
            if (args.Length != 0) Console.Error.WriteLine(ex);
            else MessageBox.Show(ex.Message, "AN2 Launcher", MessageBoxButton.OK, MessageBoxImage.Error);
            return 1;
        }
    }
}
