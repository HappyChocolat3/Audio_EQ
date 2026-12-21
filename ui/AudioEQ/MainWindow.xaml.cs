using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using Windows.Foundation;
using Windows.Storage.Pickers;

namespace AudioEQ;

public sealed partial class MainWindow : Window
{
    private static readonly string[] BandLabels = { "31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k" };
    private static readonly string[] EnvNames = { "Wyłączone", "Pokój", "Salon", "Sala koncertowa", "Jaskinia", "Arena", "Łazienka" };

    private List<DeviceInfo> _devices = new();
    private DeviceInfo? _current;
    private AeqProfile _profile = Native.Default();
    private bool _loading;
    private readonly List<Action> _refreshers = new();
    private readonly Microsoft.UI.Dispatching.DispatcherQueueTimer _saveTimer;
    private readonly Microsoft.UI.Dispatching.DispatcherQueueTimer _deviceTimer;

    // Controls built in code
    private TextBlock _deviceTitle = null!;
    private ToggleSwitch _power = null!;
    private InfoBar _attachBar = null!;
    private InfoBar _errorBar = null!;
    private ComboBox _presetBox = null!;
    private Canvas _curve = null!;
    private TextBox _textEditor = null!;
    private TextBlock _filtersInfo = null!;
    private StackPanel _settingsPanel = null!;
    private List<PresetItem> _presetItems = new();

    public bool ExitRequested { get; set; }

    public MainWindow()
    {
        InitializeComponent();
        SystemBackdrop = new MicaBackdrop();
        ExtendsContentIntoTitleBar = true;
        SetTitleBar(TitleBar);
        // 1280x900, but never bigger than the screen's work area.
        var area = Microsoft.UI.Windowing.DisplayArea.GetFromWindowId(AppWindow.Id,
            Microsoft.UI.Windowing.DisplayAreaFallback.Primary).WorkArea;
        int ww = Math.Min(1280, area.Width - 40), wh = Math.Min(900, area.Height - 40);
        AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(area.X + (area.Width - ww) / 2,
            area.Y + (area.Height - wh) / 2, ww, wh));
        AppWindow.Closing += (s, e) =>
        {
            // Close button keeps Audio_EQ in the tray; "Zakończ" in the tray menu exits.
            if (!ExitRequested)
            {
                e.Cancel = true;
                AppWindow.Hide();
            }
        };

        _saveTimer = DispatcherQueue.CreateTimer();
        _saveTimer.Interval = TimeSpan.FromMilliseconds(120);
        _saveTimer.IsRepeating = false;
        _saveTimer.Tick += (s, e) => SaveNow();

        _deviceTimer = DispatcherQueue.CreateTimer();
        _deviceTimer.Interval = TimeSpan.FromMilliseconds(600);
        _deviceTimer.IsRepeating = false;
        _deviceTimer.Tick += (s, e) => ReloadDevices();

        BuildContent();
        AutostartBox.IsChecked = Devices.StartWithWindows;

        try
        {
            Native.Verify();
        }
        catch (Exception ex)
        {
            ShowError("Nie można załadować silnika (aeq_capi.dll): " + ex.Message);
        }

        ReloadDevices();
        if (int.TryParse(Environment.GetEnvironmentVariable("AEQ_DEMO_SCROLL"), out var demoScroll))
            ContentScroll.Loaded += (s, e) => DispatcherQueue.TryEnqueue(() => ContentScroll.ChangeView(null, demoScroll, null, true));
        Devices.Watch(() => DispatcherQueue.TryEnqueue(() =>
        {
            _deviceTimer.Stop();
            _deviceTimer.Start();
        }));
    }

    // ------------------------------------------------------------- devices

    private void ReloadDevices()
    {
        var keep = _current?.Guid;
        _devices = Devices.List();
        DeviceList.ItemsSource = _devices;
        var select = _devices.FirstOrDefault(d => d.Guid == keep) ?? _devices.FirstOrDefault(d => d.IsDefault) ??
                     _devices.FirstOrDefault();
        if (select != null) DeviceList.SelectedItem = select;
        else
        {
            _current = null;
            _deviceTitle.Text = "Brak urządzeń odtwarzania";
            _settingsPanel.Visibility = Visibility.Collapsed;
        }
    }

    private void DeviceList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (DeviceList.SelectedItem is not DeviceInfo d) return;
        bool sameDevice = _current?.Guid == d.Guid;
        _current = d;
        _deviceTitle.Text = d.Name;
        _attachBar.IsOpen = !d.Attached;
        _settingsPanel.Visibility = Visibility.Visible;
        if (!sameDevice)
        {
            _saveTimer.Stop();
            _profile = Devices.LoadProfile(d.Guid);
            RefreshAll();
        }
    }

    private void Refresh_Click(object sender, RoutedEventArgs e) => ReloadDevices();

    private void AutostartBox_Changed(object sender, RoutedEventArgs e)
    {
        try
        {
            Devices.StartWithWindows = AutostartBox.IsChecked == true;
        }
        catch (Exception ex)
        {
            ShowError("Nie udało się zmienić autostartu: " + ex.Message);
        }
    }

    private async void Attach_Click(object sender, RoutedEventArgs e)
    {
        if (_current == null) return;
        var guid = _current.Guid;
        _attachBar.Message = "Czekam na zgodę administratora…";
        var code = await Task.Run(() => Devices.RunElevated($"attach {guid}"));
        _attachBar.Message = AttachMessage;
        if (code == null)
            ShowError(Devices.AeqExe() == null ? "Nie znaleziono aeq.exe — uruchom install.ps1." : "Anulowano.");
        else if (code != 0)
            ShowError("aeq attach zakończył się błędem " + code + ". Uruchom w terminalu: aeq attach " + guid);
        ReloadDevices();
    }

    private const string AttachMessage =
        "Windows jeszcze nie przepuszcza dźwięku tego urządzenia przez Audio_EQ. Ustawienia zostaną zapisane, " +
        "ale usłyszysz je dopiero po włączeniu (wymaga uprawnień administratora, dźwięk zniknie na ~2 s).";

    // ------------------------------------------------------------ profile

    private void Changed()
    {
        if (_loading) return;
        UpdateCurve();
        UpdateTextEditor();
        _saveTimer.Stop();
        _saveTimer.Start();
    }

    private void SaveNow()
    {
        if (_current == null) return;
        try
        {
            Devices.SaveProfile(_current.Guid, _profile);
            _errorBar.IsOpen = false;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            ShowError("Nie mogę zapisać profilu (" + ex.Message + "). Czy uruchomiono install.ps1?");
        }
    }

    private void RefreshAll()
    {
        _loading = true;
        try
        {
            foreach (var r in _refreshers) r();
            _power.IsOn = _profile.Bypass == 0;
            _presetBox.SelectedIndex = -1;
            _presetBox.PlaceholderText = _profile.Name;
        }
        finally
        {
            _loading = false;
        }
        UpdateCurve();
        UpdateTextEditor();
    }

    private void ApplyPreset(AeqProfile p)
    {
        _profile = p;
        RefreshAll();
        _saveTimer.Stop();
        _saveTimer.Start();
    }

    private void ShowError(string msg)
    {
        _errorBar.Message = msg;
        _errorBar.IsOpen = true;
    }

    // ------------------------------------------------------------- presets

    private sealed record PresetItem(string Display, AeqProfile? Builtin, string? Path, bool IsCorrection)
    {
        public override string ToString() => Display;
    }

    private void LoadPresetList()
    {
        _presetItems = new List<PresetItem>();
        foreach (var p in Native.Presets()) _presetItems.Add(new PresetItem(p.Name, p, null, false));
        try
        {
            if (Directory.Exists(Devices.PresetsDir))
                foreach (var f in Directory.GetFiles(Devices.PresetsDir, "*.txt").OrderBy(x => x))
                    _presetItems.Add(new PresetItem("★ " + System.IO.Path.GetFileNameWithoutExtension(f), null, f, false));
            if (Directory.Exists(Devices.AutoEqDir))
                foreach (var f in Directory.GetFiles(Devices.AutoEqDir, "*.txt").OrderBy(x => x))
                    _presetItems.Add(new PresetItem("🎧 " + System.IO.Path.GetFileNameWithoutExtension(f) + " (korekcja AutoEQ)",
                        null, f, true));
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
        _presetBox.ItemsSource = _presetItems.Select(i => i.Display).ToList();
    }

    private void PresetBox_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_loading || _presetBox.SelectedIndex < 0 || _presetBox.SelectedIndex >= _presetItems.Count) return;
        var item = _presetItems[_presetBox.SelectedIndex];
        if (item.Builtin is AeqProfile b)
        {
            ApplyPreset(b);
            return;
        }
        if (item.Path != null) ApplyFile(item.Path, item.IsCorrection);
    }

    /// Correction files (AutoEQ) replace only preamp + filters and keep the
    /// rest (bass, width...); full presets replace everything.
    private void ApplyFile(string path, bool correction)
    {
        try
        {
            var text = File.ReadAllText(path);
            var p = correction ? _profile : Native.Default();
            var name = System.IO.Path.GetFileNameWithoutExtension(path).Replace(" ParametricEQ", "");
            if (!correction) p.Name = name;
            if (!Native.Parse(text, ref p))
            {
                ShowError("W pliku nie ma ustawień, które rozumiem: " + path);
                return;
            }
            if (correction) p.Name = name;
            ApplyPreset(p);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            ShowError(ex.Message);
        }
    }

    private async void Import_Click(object sender, RoutedEventArgs e)
    {
        var picker = new FileOpenPicker();
        picker.FileTypeFilter.Add(".txt");
        WinRT.Interop.InitializeWithWindow.Initialize(picker, WinRT.Interop.WindowNative.GetWindowHandle(this));
        var file = await picker.PickSingleFileAsync();
        if (file == null) return;
        // A file with "Name:" (our own format) is a full preset; otherwise treat as AutoEQ correction.
        bool full = false;
        try
        {
            full = File.ReadLines(file.Path).Any(l => l.TrimStart().StartsWith("Name:", StringComparison.OrdinalIgnoreCase));
        }
        catch (IOException) { }
        ApplyFile(file.Path, !full);
    }

    private async void SavePreset_Click(object sender, RoutedEventArgs e)
    {
        var box = new TextBox { Text = _profile.Name, PlaceholderText = "Nazwa presetu" };
        var dlg = new ContentDialog
        {
            Title = "Zapisz jako preset",
            Content = box,
            PrimaryButtonText = "Zapisz",
            CloseButtonText = "Anuluj",
            DefaultButton = ContentDialogButton.Primary,
            XamlRoot = Content.XamlRoot,
        };
        if (await dlg.ShowAsync() != ContentDialogResult.Primary) return;
        var name = string.Join("_", box.Text.Trim().Split(System.IO.Path.GetInvalidFileNameChars()));
        if (string.IsNullOrWhiteSpace(name)) return;
        _profile.Name = box.Text.Trim();
        try
        {
            Devices.WriteAtomic(System.IO.Path.Combine(Devices.PresetsDir, name + ".txt"), Native.Write(_profile));
            LoadPresetList();
            Changed();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            ShowError(ex.Message);
        }
    }

    private void AutoPreamp_Click(object sender, RoutedEventArgs e)
    {
        _profile.PreampDb = 0;
        _profile.PreampDb = Math.Round(Native.SuggestedPreamp(_profile), 1);
        RefreshAll();
        Changed();
    }

    private void Reset_Click(object sender, RoutedEventArgs e) => ApplyPreset(Native.Default());

    // --------------------------------------------------------------- curve

    private static readonly double[] CurveFreqs =
        Enumerable.Range(0, 200).Select(i => 20.0 * Math.Pow(1000.0, i / 199.0)).ToArray();

    private void UpdateCurve()
    {
        if (_curve == null) return;
        double w = _curve.ActualWidth, h = _curve.ActualHeight;
        if (w < 10 || h < 10) return;
        _curve.Children.Clear();

        const double range = 18; // ±18 dB
        double X(double f) => Math.Log(f / 20.0) / Math.Log(1000.0) * w;
        double Y(double db) => h / 2 - Math.Clamp(db, -range, range) / range * (h / 2 - 4);

        var gridBrush = B("DividerStrokeColorDefaultBrush");
        var textBrush = B("TextFillColorTertiaryBrush");
        foreach (var f in new[] { 50.0, 100, 200, 500, 1000, 2000, 5000, 10000 })
        {
            _curve.Children.Add(new Line { X1 = X(f), X2 = X(f), Y1 = 0, Y2 = h, Stroke = gridBrush, StrokeThickness = 1 });
            var t = new TextBlock { Text = f >= 1000 ? $"{f / 1000}k" : $"{f}", FontSize = 11, Foreground = textBrush };
            Canvas.SetLeft(t, X(f) + 3);
            Canvas.SetTop(t, h - 16);
            _curve.Children.Add(t);
        }
        foreach (var db in new[] { -12.0, -6, 0, 6, 12 })
        {
            _curve.Children.Add(new Line
            {
                X1 = 0, X2 = w, Y1 = Y(db), Y2 = Y(db), Stroke = gridBrush,
                StrokeThickness = db == 0 ? 2 : 1,
            });
            var t = new TextBlock { Text = (db > 0 ? "+" : "") + db + " dB", FontSize = 11, Foreground = textBrush };
            Canvas.SetLeft(t, 4);
            Canvas.SetTop(t, Y(db) - 16);
            _curve.Children.Add(t);
        }

        var resp = Native.Response(_profile, CurveFreqs);
        var accent = B("AccentFillColorDefaultBrush");
        var poly = new Polyline { Stroke = accent, StrokeThickness = 3, StrokeLineJoin = PenLineJoin.Round };
        var fill = new Polygon { Fill = accent, Opacity = 0.15 };
        fill.Points.Add(new Point(0, Y(0)));
        for (int i = 0; i < CurveFreqs.Length; i++)
        {
            var pt = new Point(X(CurveFreqs[i]), Y(resp[i]));
            poly.Points.Add(pt);
            fill.Points.Add(pt);
        }
        fill.Points.Add(new Point(w, Y(0)));
        if (_profile.Bypass != 0)
        {
            poly.Opacity = 0.3;
            fill.Opacity = 0.05;
        }
        _curve.Children.Add(fill);
        _curve.Children.Add(poly);
    }

    // --------------------------------------------------------- text editor

    private void UpdateTextEditor()
    {
        if (_textEditor == null) return;
        if (_textEditor.FocusState == FocusState.Unfocused) _textEditor.Text = Native.Write(_profile);
        _filtersInfo.Text = _profile.NumFilters == 0
            ? "Brak filtrów parametrycznych."
            : $"Filtry parametryczne: {_profile.NumFilters} (np. z korekcji AutoEQ). Edytujesz je w polu poniżej.";
    }

    private void ApplyText_Click(object sender, RoutedEventArgs e)
    {
        var p = Native.Default();
        if (!Native.Parse(_textEditor.Text, ref p))
        {
            ShowError("Nie rozpoznano żadnych ustawień w tekście.");
            return;
        }
        ApplyPreset(p);
    }

    // ------------------------------------------------------------ building

    private static object? Res(string key)
    {
        try
        {
            if (Application.Current.Resources.TryGetValue(key, out var v)) return v;
            foreach (var md in Application.Current.Resources.MergedDictionaries)
            {
                if (md.TryGetValue(key, out v)) return v;
                foreach (var td in md.ThemeDictionaries.Values)
                    if (td is ResourceDictionary rd && rd.TryGetValue(key, out v)) return v;
            }
        }
        catch (Exception)
        {
        }
        return null;
    }

    private static Brush B(string key) => Res(key) as Brush ?? new SolidColorBrush(Microsoft.UI.Colors.Gray) { Opacity = 0.25 };
    private static Style? S(string key) => Res(key) as Style;

    private Border Card(string title, string? subtitle, out StackPanel body)
    {
        body = new StackPanel { Spacing = 6 };
        var head = new StackPanel { Spacing = 2, Margin = new Thickness(0, 0, 0, 8) };
        head.Children.Add(new TextBlock { Text = title, Style = S("BodyStrongTextBlockStyle") });
        if (subtitle != null)
            head.Children.Add(new TextBlock
            {
                Text = subtitle, TextWrapping = TextWrapping.Wrap,
                Style = S("CaptionTextBlockStyle"),
                Foreground = B("TextFillColorSecondaryBrush"),
            });
        var outer = new StackPanel();
        outer.Children.Add(head);
        outer.Children.Add(body);
        return new Border
        {
            Child = outer,
            Padding = new Thickness(18, 14, 18, 14),
            CornerRadius = new CornerRadius(8),
            Background = B("CardBackgroundFillColorDefaultBrush"),
            BorderBrush = B("CardStrokeColorDefaultBrush"),
            BorderThickness = new Thickness(1),
        };
    }

    private delegate double Getter();
    private delegate void Setter(double v);

    private void AddSlider(Panel panel, string label, string? tip, double min, double max, double step,
                           Func<double, string> format, Getter get, Setter set)
    {
        var g = new Grid { ColumnSpacing = 12 };
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(190) });
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(80) });
        var l = new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center, TextWrapping = TextWrapping.Wrap };
        if (tip != null) ToolTipService.SetToolTip(l, tip);
        var s = new Slider { Minimum = min, Maximum = max, StepFrequency = step, VerticalAlignment = VerticalAlignment.Center };
        var v = new TextBlock { VerticalAlignment = VerticalAlignment.Center, HorizontalAlignment = HorizontalAlignment.Right };
        Grid.SetColumn(s, 1);
        Grid.SetColumn(v, 2);
        g.Children.Add(l);
        g.Children.Add(s);
        g.Children.Add(v);
        s.ValueChanged += (o, e) =>
        {
            v.Text = format(e.NewValue);
            if (_loading) return;
            set(e.NewValue);
            Changed();
        };
        _refreshers.Add(() =>
        {
            s.Value = Math.Clamp(get(), min, max);
            v.Text = format(s.Value);
        });
        panel.Children.Add(g);
    }

    private void AddToggle(Panel panel, string label, string? tip, Func<bool> get, Action<bool> set)
    {
        var t = new ToggleSwitch { Header = null, OnContent = label, OffContent = label };
        if (tip != null) ToolTipService.SetToolTip(t, tip);
        t.Toggled += (o, e) =>
        {
            if (_loading) return;
            set(t.IsOn);
            Changed();
        };
        _refreshers.Add(() => t.IsOn = get());
        panel.Children.Add(t);
    }

    private static string Db(double v) => (v > 0 ? "+" : "") + v.ToString("0.0") + " dB";
    private static string Pct(double v) => Math.Round(v * 100) + " %";
    private static string Hz(double v) => Math.Round(v) + " Hz";

    private void BuildContent()
    {
        var panel = ContentPanel;

        // Header: device name + power
        var header = new Grid { Margin = new Thickness(0, 4, 0, 0) };
        header.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        header.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        _deviceTitle = new TextBlock
        {
            Text = "…", Style = S("TitleTextBlockStyle"),
            TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center,
        };
        _power = new ToggleSwitch { OnContent = "Efekty włączone", OffContent = "Efekty wyłączone", VerticalAlignment = VerticalAlignment.Center };
        _power.Toggled += (s, e) =>
        {
            if (_loading) return;
            _profile.Bypass = _power.IsOn ? 0 : 1;
            Changed();
        };
        Grid.SetColumn(_power, 1);
        header.Children.Add(_deviceTitle);
        header.Children.Add(_power);
        panel.Children.Add(header);

        _errorBar = new InfoBar { Severity = InfoBarSeverity.Error, Title = "Problem", IsOpen = false };
        panel.Children.Add(_errorBar);

        var attachBtn = new Button { Content = "Włącz Audio_EQ dla tego urządzenia" };
        attachBtn.Click += Attach_Click;
        _attachBar = new InfoBar
        {
            Severity = InfoBarSeverity.Warning, Title = "Audio_EQ nie jest jeszcze aktywny na tym urządzeniu",
            Message = AttachMessage, IsClosable = false, ActionButton = attachBtn,
        };
        panel.Children.Add(_attachBar);

        _settingsPanel = new StackPanel { Spacing = 12 };
        panel.Children.Add(_settingsPanel);
        var sp = _settingsPanel;

        // Preset picker (full width) + actions below, so nothing is cut off in narrow windows.
        _presetBox = new ComboBox { HorizontalAlignment = HorizontalAlignment.Stretch, PlaceholderText = "Preset" };
        ToolTipService.SetToolTip(_presetBox, "Presety wbudowane, Twoje (★) i korekcje słuchawek AutoEQ (🎧)");
        _presetBox.SelectionChanged += PresetBox_SelectionChanged;
        sp.Children.Add(_presetBox);
        var bar = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        bar.Children.Add(MakeButton("\uE8E5", "Importuj…", "Wczytaj plik AutoEQ / Equalizer APO lub preset", Import_Click));
        bar.Children.Add(MakeButton("\uE74E", "Zapisz preset", "Zapisz obecne ustawienia jako preset", SavePreset_Click));
        bar.Children.Add(MakeButton("\uE9D2", "Auto preamp", "Obniż wzmocnienie tak, by korektor nie przesterowywał", AutoPreamp_Click));
        bar.Children.Add(MakeButton("\uE72C", "Reset", "Płasko, bez efektów", Reset_Click));
        sp.Children.Add(new ScrollViewer
        {
            Content = bar, HorizontalScrollBarVisibility = ScrollBarVisibility.Auto,
            VerticalScrollBarVisibility = ScrollBarVisibility.Disabled, HorizontalScrollMode = ScrollMode.Auto,
            VerticalScrollMode = ScrollMode.Disabled,
        });

        // Curve
        _curve = new Canvas { Height = 220 };
        _curve.SizeChanged += (s, e) => UpdateCurve();
        sp.Children.Add(new Border
        {
            Child = _curve, Padding = new Thickness(8), CornerRadius = new CornerRadius(8),
            Background = B("CardBackgroundFillColorDefaultBrush"),
            BorderBrush = B("CardStrokeColorDefaultBrush"),
            BorderThickness = new Thickness(1),
        });

        // Graphic EQ
        sp.Children.Add(Card("Korektor graficzny", "10 pasm jak w Realtek HD Audio Manager. Podwójne kliknięcie suwaka zeruje pasmo.", out var eqBody));
        var eqGrid = new Grid { ColumnSpacing = 4 };
        for (int i = 0; i < 10; i++)
        {
            int band = i;
            eqGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            var col = new StackPanel { Spacing = 4, HorizontalAlignment = HorizontalAlignment.Center };
            var val = new TextBlock { HorizontalAlignment = HorizontalAlignment.Center, FontSize = 12 };
            var s = new Slider
            {
                Orientation = Orientation.Vertical, Height = 170, Minimum = -12, Maximum = 12, StepFrequency = 0.5,
                TickFrequency = 6, TickPlacement = TickPlacement.Outside, HorizontalAlignment = HorizontalAlignment.Center,
            };
            s.ValueChanged += (o, e) =>
            {
                val.Text = (e.NewValue > 0 ? "+" : "") + e.NewValue.ToString("0.#");
                if (_loading) return;
                _profile.SetGraphic(band, e.NewValue);
                Changed();
            };
            s.DoubleTapped += (o, e) => s.Value = 0;
            _refreshers.Add(() =>
            {
                s.Value = Math.Clamp(_profile.GetGraphic(band), -12, 12);
                val.Text = (s.Value > 0 ? "+" : "") + s.Value.ToString("0.#");
            });
            col.Children.Add(val);
            col.Children.Add(s);
            col.Children.Add(new TextBlock { Text = BandLabels[i], HorizontalAlignment = HorizontalAlignment.Center, FontSize = 12 });
            Grid.SetColumn(col, i);
            eqGrid.Children.Add(col);
        }
        eqBody.Children.Add(eqGrid);

        // Bass
        sp.Children.Add(Card("Bas",
            "Smart Bass podbija tylko najniższe pasmo i sam się wycofuje przy głośnym basie — reszta (wokal, " +
            "dialogi) zostaje nietknięta. „Bas wirtualny” dodaje harmoniczne, dzięki którym małe głośniki " +
            "brzmią, jakby schodziły niżej.", out var bass));
        AddSlider(bass, "Smart Bass", "Dynamiczne podbicie basu", 0, 12, 0.5, Db,
            () => _profile.SmartBassDb, v => _profile.SmartBassDb = v);
        AddSlider(bass, "Zakres basu", "Do jakiej częstotliwości działa Smart Bass", 40, 200, 5, Hz,
            () => _profile.SmartBassFreq, v => _profile.SmartBassFreq = v);
        AddSlider(bass, "Bas wirtualny", "Harmoniczne dla małych głośników bez subwoofera", 0, 1, 0.05, Pct,
            () => _profile.BassHarmonics, v => _profile.BassHarmonics = v);
        AddSlider(bass, "Klasyczny Bass Boost", "Zwykła półka basowa (jak w FxSound) — wymaga obniżenia preampu", 0, 12, 0.5, Db,
            () => _profile.BassBoostDb, v => _profile.BassBoostDb = v);

        // Sound & space
        sp.Children.Add(Card("Brzmienie i przestrzeń", null, out var space));
        AddSlider(space, "Klarowność", "Delikatne podbicie wysokich tonów", 0, 9, 0.5, Db,
            () => _profile.ClarityDb, v => _profile.ClarityDb = v);
        AddSlider(space, "Szerokość stereo", "100 % = bez zmian, 0 % = mono", 0, 2, 0.05, Pct,
            () => _profile.StereoWidth, v => _profile.StereoWidth = v);
        AddSlider(space, "Crossfeed (słuchawki)", "Dźwięk mniej „w głowie”, bardziej jak z głośników", 0, 1, 0.05, Pct,
            () => _profile.Crossfeed, v => _profile.Crossfeed = v);

        var envRow = new Grid { ColumnSpacing = 12 };
        envRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(190) });
        envRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        var envBox = new ComboBox { ItemsSource = EnvNames, MinWidth = 220 };
        envBox.SelectionChanged += (s, e) =>
        {
            if (_loading || envBox.SelectedIndex < 0) return;
            Native.SetEnvironment(ref _profile, envBox.SelectedIndex);
            RefreshAll();
            Changed();
        };
        _refreshers.Add(() => envBox.SelectedIndex = Math.Clamp(_profile.Environment, 0, EnvNames.Length - 1));
        envRow.Children.Add(new TextBlock { Text = "Otoczenie", VerticalAlignment = VerticalAlignment.Center });
        Grid.SetColumn(envBox, 1);
        envRow.Children.Add(envBox);
        space.Children.Add(envRow);
        AddSlider(space, "Intensywność otoczenia", null, 0, 0.6, 0.01, Pct,
            () => _profile.ReverbWet, v => _profile.ReverbWet = v);

        // Volume
        sp.Children.Add(Card("Głośność", null, out var vol));
        AddSlider(vol, "Preamp", "Wzmocnienie przed korektorem", -24, 6, 0.5, Db,
            () => _profile.PreampDb, v => _profile.PreampDb = v);
        AddSlider(vol, "Wyjście", "Wzmocnienie na końcu toru", -24, 6, 0.5, Db,
            () => _profile.OutputDb, v => _profile.OutputDb = v);
        AddToggle(vol, "Wyrównanie głośności (Loudness Equalization)",
            "Ciche i głośne fragmenty grają podobnie głośno — dobre do filmów i nocą",
            () => _profile.LoudnessEq != 0, v => _profile.LoudnessEq = v ? 1 : 0);
        AddSlider(vol, "Docelowa głośność", null, -30, -10, 1, v => v.ToString("0") + " dBFS",
            () => _profile.LoudnessTargetDb, v => _profile.LoudnessTargetDb = v);
        AddToggle(vol, "Limiter (ochrona przed przesterem)", null,
            () => _profile.Limiter != 0, v => _profile.Limiter = v ? 1 : 0);

        // Advanced
        var adv = new StackPanel { Spacing = 8 };
        _filtersInfo = new TextBlock { TextWrapping = TextWrapping.Wrap };
        _textEditor = new TextBox
        {
            AcceptsReturn = true, TextWrapping = TextWrapping.NoWrap, MinHeight = 260,
            FontFamily = new FontFamily("Cascadia Mono, Consolas"),
        };
        ScrollViewer.SetHorizontalScrollBarVisibility(_textEditor, ScrollBarVisibility.Auto);
        var apply = new Button { Content = "Zastosuj tekst" };
        apply.Click += ApplyText_Click;
        adv.Children.Add(_filtersInfo);
        adv.Children.Add(_textEditor);
        adv.Children.Add(apply);
        sp.Children.Add(new Expander
        {
            Header = "Zaawansowane — profil jako tekst (filtry parametryczne, format Equalizer APO)",
            Content = adv, HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
        });

        LoadPresetList();
    }

    private static Button MakeButton(string glyph, string text, string tip, RoutedEventHandler click)
    {
        var sp = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        sp.Children.Add(new FontIcon { Glyph = glyph, FontSize = 14 });
        sp.Children.Add(new TextBlock { Text = text });
        var b = new Button { Content = sp };
        ToolTipService.SetToolTip(b, tip);
        b.Click += click;
        return b;
    }

    // ------------------------------------------------------- tray actions

    public void ShowFromTray()
    {
        AppWindow.Show();
        Activate();
    }

    /// Bypass every device (tray "turn everything off").
    public void SetAllBypass(bool bypass)
    {
        foreach (var d in _devices)
        {
            var p = Devices.LoadProfile(d.Guid);
            p.Bypass = bypass ? 1 : 0;
            try
            {
                Devices.SaveProfile(d.Guid, p);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
        if (_current != null)
        {
            _profile.Bypass = bypass ? 1 : 0;
            RefreshAll();
        }
    }
}
