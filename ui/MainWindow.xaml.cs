using System.Collections.ObjectModel;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Windows.System;

namespace DpiTray.Manager;

public sealed partial record GroupItem(string Name, bool On, int Count);
public sealed partial record HostItem(string Name, bool On);
public sealed partial record RecentItem(string Host, string Program, int Hits, bool Listed, string Domain)
{
    public string Detail => $"{Program}  ·  {Hits}×";
    public bool CanAdd => !Listed;
    public string Glyph => Listed ? "" : "";
    public string Tip => Listed ? "Already in a list" : $"Add {Domain}";
}

/// <summary>View of the tray's state. The tray owns all data; this window only sends requests.</summary>
public sealed partial class MainWindow : Window
{
    private readonly string _tray;
    private readonly ObservableCollection<GroupItem> _groups = new();
    private readonly ObservableCollection<HostItem> _hosts = new();
    private readonly ObservableCollection<RecentItem> _recents = new();
    private readonly Dictionary<string, List<HostItem>> _byGroup = new(StringComparer.OrdinalIgnoreCase);
    private readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromMilliseconds(500) };
    private MemoryMappedFile? _map;
    private MemoryMappedViewAccessor? _view;
    private int _seq = -1;
    private bool _on, _busy, _syncing;
    private string? _selected;
    private string? _icon;

    public MainWindow()
    {
        InitializeComponent();
        var argv = Environment.GetCommandLineArgs();
        _tray = argv.Length > 1 ? argv[1] : "DpiTray";

        // Windows 10 has no Mica: paint a solid background instead.
        if (!Microsoft.UI.Composition.SystemBackdrops.MicaController.IsSupported())
            Root.Background = (Microsoft.UI.Xaml.Media.Brush)Application.Current.Resources["SolidBackgroundFillColorBaseBrush"];
        ExtendsContentIntoTitleBar = true;
        SetTitleBar(AppTitleBar);
        double scale = GetDpiForWindow(WinRT.Interop.WindowNative.GetWindowHandle(this)) / 96.0;
        AppWindow.Resize(new((int)(1040 * scale), (int)(680 * scale)));

        Groups.ItemsSource = _groups;
        Hosts.ItemsSource = _hosts;
        Recents.ItemsSource = _recents;

        _timer.Tick += (_, _) => Poll();
        _timer.Start();
        Closed += (_, _) => _timer.Stop();
        Poll();
    }

    // ---------------------------------------------------------------- state

    private void Poll()
    {
        if (FindWindowW(_tray + "Main", null) == 0) { Close(); return; }   // tray exited
        try
        {
            if (_view is null)
            {
                _map = MemoryMappedFile.OpenExisting($@"Local\{_tray}State", MemoryMappedFileRights.Read);
                _view = _map.CreateViewAccessor(0, 0, MemoryMappedFileAccess.Read);
            }
            int seq = _view.ReadInt32(0);
            if (seq == _seq || (seq & 1) != 0) return;
            int length = _view.ReadInt32(4);
            if (length < 0 || length > (_view.Capacity - 8) / 2) return;
            var chars = new char[length];
            _view.ReadArray(8, chars, 0, length);
            if (_view.ReadInt32(0) != seq) return;   // changed while reading
            _seq = seq;
            Load(new string(chars));
        }
        catch (FileNotFoundException) { Status.Text = "Waiting for DpiTray..."; }
    }

    private void Load(string state)
    {
        var groups = new List<(string Name, bool On)>();
        var recents = new List<RecentItem>();
        bool monitor = false;
        List<HostItem>? current = null;
        _byGroup.Clear();
        foreach (var line in state.Split('\n', StringSplitOptions.RemoveEmptyEntries))
        {
            var f = line.Split('\t');
            switch (f[0])
            {
                case "S" when f.Length >= 3: _on = f[1] == "1"; monitor = f[2] == "1"; break;
                case "I" when f.Length >= 2: ShowIcon(f[1]); break;
                case "G" when f.Length >= 3:
                    groups.Add((f[2], f[1] == "1"));
                    _byGroup[f[2]] = current = new();
                    break;
                case "H" when f.Length >= 3: current?.Add(new(f[2], f[1] == "1")); break;
                case "R" when f.Length >= 6:
                    recents.Add(new(f[3], f[4], int.Parse(f[1]), f[2] == "1", f[5]));
                    break;
            }
        }

        _syncing = true;
        LockGlyph.Glyph = _on ? "\uE72E" : "\uE785";
        Status.Text = _on ? "On - your listed hosts are being unblocked" : "Off";
        if (!_busy) Power.IsOn = _on;

        Sync(_groups, groups.ConvertAll(g => new GroupItem(g.Name, g.On, _byGroup[g.Name].Count)));
        var pick = _groups.FirstOrDefault(g => g.Name == _selected) ?? _groups.FirstOrDefault();
        _selected = pick?.Name;
        Groups.SelectedItem = pick;
        ShowHosts();
        Sync(_recents, recents);
        Hint.Text = !monitor ? "Connection monitor unavailable (needs administrator)."
                  : _recents.Count == 0 ? "Open a site or app to see its hostnames here. Browsers using Secure DNS are not shown."
                  : "+ adds the domain to the selected group. Right-click for the exact host.";
        _syncing = false;
    }

    private void ShowIcon(string custom)
    {
        var path = File.Exists(custom) ? custom : Path.Combine(AppContext.BaseDirectory, "app.ico");
        if (path == _icon || !File.Exists(path)) return;
        _icon = path;
        Logo.Source = new Microsoft.UI.Xaml.Media.Imaging.BitmapImage(new Uri(path));
        // The taskbar only takes .ico files.
        AppWindow.SetIcon(path.EndsWith(".ico", StringComparison.OrdinalIgnoreCase)
            ? path : Path.Combine(AppContext.BaseDirectory, "app.ico"));
    }

    private void ShowHosts()
    {
        var list = _selected != null && _byGroup.TryGetValue(_selected, out var h) ? h : new();
        Sync(_hosts, list);
        HostsTitle.Text = _selected ?? "Hosts";
        AddHostButton.IsEnabled = NewHost.IsEnabled = _selected != null;
    }

    // Update in place so scroll position survives the refresh.
    private static void Sync<T>(ObservableCollection<T> target, List<T> source) where T : class
    {
        for (int i = 0; i < source.Count; i++)
        {
            if (i < target.Count && target[i].Equals(source[i])) continue;
            int at = -1;
            for (int j = i + 1; j < target.Count && at < 0; j++) if (target[j].Equals(source[i])) at = j;
            if (at >= 0) target.Move(at, i);
            else target.Insert(i, source[i]);
        }
        while (target.Count > source.Count) target.RemoveAt(target.Count - 1);
    }

    // ---------------------------------------------------------------- requests

    private unsafe bool Request(string text)
    {
        nint tray = FindWindowW(_tray + "Main", null);
        if (tray == 0) return false;
        fixed (char* p = text)
        {
            var data = new CopyData { Id = 1, Bytes = text.Length * 2, Data = (nint)p };
            return SendMessageTimeoutW(tray, 0x004A /* WM_COPYDATA */, 0, &data, 0x0002, 15000, out nint result) != 0 && result != 0;
        }
    }

    private bool Send(params string[] parts)
    {
        bool ok = Request(string.Join('\t', parts));
        Poll();
        return ok;
    }

    private async void Power_Toggled(object sender, RoutedEventArgs e)
    {
        if (_syncing || _busy || Power.IsOn == _on) return;
        _busy = true;
        Power.IsEnabled = false;
        await Task.Run(() => Request("power"));
        _busy = false;
        Power.IsEnabled = true;
        _seq = -1;
        Poll();
        Power.IsOn = _on;
    }

    private void Groups_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_syncing || Groups.SelectedItem is not GroupItem g) return;
        _selected = g.Name;
        ShowHosts();
    }

    private void GroupCheck_Click(object sender, RoutedEventArgs e)
    {
        if (sender is CheckBox { Tag: GroupItem g } box) Send("gon", g.Name, box.IsChecked == true ? "1" : "0");
    }

    private void HostCheck_Click(object sender, RoutedEventArgs e)
    {
        if (sender is CheckBox { Tag: HostItem h } box && _selected != null)
            Send("hon", _selected, h.Name, box.IsChecked == true ? "1" : "0");
    }

    private void AddGroup_Click(object sender, RoutedEventArgs e) => AddGroup();
    private void NewGroup_KeyDown(object sender, KeyRoutedEventArgs e) { if (e.Key == VirtualKey.Enter) AddGroup(); }

    private void AddGroup()
    {
        var name = NewGroup.Text.Trim().Replace('\t', ' ');
        if (name.Length == 0) return;
        _selected = name;
        if (Send("gadd", name)) NewGroup.Text = "";
    }

    private void AddHost_Click(object sender, RoutedEventArgs e) => AddHost();
    private void NewHost_KeyDown(object sender, KeyRoutedEventArgs e) { if (e.Key == VirtualKey.Enter) AddHost(); }

    private void AddHost()
    {
        var text = NewHost.Text.Trim().Replace('\t', ' ');
        if (text.Length == 0 || _selected == null) return;
        if (Send("hadd", _selected, text)) { NewHost.Text = ""; NewHost.Description = null; }
        else NewHost.Description = "That is not a hostname or URL.";
    }

    private void RemoveHost_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: HostItem h } && _selected != null) Send("hdel", _selected, h.Name);
    }

    private void Hosts_KeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Key == VirtualKey.Delete && Hosts.SelectedItem is HostItem h && _selected != null) Send("hdel", _selected, h.Name);
    }

    private void AddDomain_Click(object sender, RoutedEventArgs e) => AddRecent(sender, false);
    private void AddExact_Click(object sender, RoutedEventArgs e) => AddRecent(sender, true);

    private void AddRecent(object sender, bool exact)
    {
        if (sender is FrameworkElement { Tag: RecentItem r } && _selected != null)
            Send("radd", _selected, r.Host, exact ? "1" : "0");
    }

    private void Clear_Click(object sender, RoutedEventArgs e) => Send("rclear");

    private async void RenameGroup_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not FrameworkElement { Tag: GroupItem g }) return;
        var box = new TextBox { Text = g.Name, MaxLength = 63 };
        if (await Ask("Rename group", box, "Rename") != ContentDialogResult.Primary) return;
        var name = box.Text.Trim().Replace('\t', ' ');
        if (name.Length == 0) return;
        var before = _selected;
        if (_selected == g.Name) _selected = name;
        if (!Send("gren", g.Name, name)) _selected = before;
    }

    private async void DeleteGroup_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not FrameworkElement { Tag: GroupItem g }) return;
        if (await Ask($"Delete \"{g.Name}\"?", $"{g.Count} host(s) will be removed with it.", "Delete") == ContentDialogResult.Primary)
            Send("gdel", g.Name);
    }

    private async Task<ContentDialogResult> Ask(string title, object content, string action)
    {
        var dialog = new ContentDialog
        {
            XamlRoot = Root.XamlRoot, Title = title, Content = content,
            PrimaryButtonText = action, CloseButtonText = "Cancel", DefaultButton = ContentDialogButton.Primary,
        };
        return await dialog.ShowAsync();
    }

    // ---------------------------------------------------------------- Win32

    [StructLayout(LayoutKind.Sequential)]
    private struct CopyData { public nint Id; public int Bytes; public nint Data; }

    [LibraryImport("user32.dll", StringMarshalling = StringMarshalling.Utf16)]
    private static partial nint FindWindowW(string className, string? title);

    [LibraryImport("user32.dll")]
    private static unsafe partial nint SendMessageTimeoutW(nint window, uint message, nint wParam, CopyData* lParam,
        uint flags, uint timeout, out nint result);

    [LibraryImport("user32.dll")]
    private static partial uint GetDpiForWindow(nint window);
}
