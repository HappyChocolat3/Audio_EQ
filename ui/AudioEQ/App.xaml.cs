using System;
using System.Windows.Input;
using H.NotifyIcon;
using Microsoft.UI;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace AudioEQ;

public partial class App : Application
{
    private MainWindow? _window;
    private TaskbarIcon? _tray;

    public App()
    {
        InitializeComponent();
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        _window = new MainWindow();
        CreateTray();

        // "--tray": started with Windows, stay in the notification area.
        bool startHidden = Environment.GetCommandLineArgs() is { } a && Array.Exists(a, x => x == "--tray");
        if (!startHidden) _window.Activate();
    }

    private void CreateTray()
    {
        var menu = new MenuFlyout();
        menu.Items.Add(new MenuFlyoutItem { Text = "Pokaż Audio_EQ", Command = new Relay(() => _window?.ShowFromTray()) });
        menu.Items.Add(new MenuFlyoutItem { Text = "Wyłącz efekty na wszystkich urządzeniach", Command = new Relay(() => _window?.SetAllBypass(true)) });
        menu.Items.Add(new MenuFlyoutItem { Text = "Włącz efekty na wszystkich urządzeniach", Command = new Relay(() => _window?.SetAllBypass(false)) });
        menu.Items.Add(new MenuFlyoutSeparator());
        menu.Items.Add(new MenuFlyoutItem { Text = "Zakończ", Command = new Relay(Quit) });

        _tray = new TaskbarIcon
        {
            ToolTipText = "Audio_EQ",
            IconSource = new GeneratedIconSource
            {
                Text = "EQ",
                FontSize = 30,
                FontWeight = FontWeights.Bold,
                Foreground = new SolidColorBrush(Colors.White),
                Background = new SolidColorBrush(ColorHelper.FromArgb(255, 0, 103, 192)),
            },
            ContextFlyout = menu,
            NoLeftClickDelay = true,
            LeftClickCommand = new Relay(() => _window?.ShowFromTray()),
        };
        _tray.ForceCreate(false);
    }

    private void Quit()
    {
        _tray?.Dispose();
        if (_window != null)
        {
            _window.ExitRequested = true;
            _window.Close();
        }
        Exit();
    }

    private sealed class Relay : ICommand
    {
        private readonly Action _action;
        public Relay(Action action) => _action = action;
#pragma warning disable CS0067
        public event EventHandler? CanExecuteChanged;
#pragma warning restore CS0067
        public bool CanExecute(object? parameter) => true;
        public void Execute(object? parameter) => _action();
    }
}
