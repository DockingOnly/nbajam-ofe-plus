using System.Windows;
using System.Windows.Media;
using System.Windows.Threading;

namespace NbaJamLauncher;

public partial class App : Application
{
    protected override void OnStartup(StartupEventArgs e)
    {
        DispatcherUnhandledException += OnUnhandled;
        base.OnStartup(e);
        // RecompLauncher's setup step and Play run without a window (LauncherCli.cs).
        if (LauncherCli.Handles(e.Args))
        {
            Shutdown(LauncherCli.Run(e.Args));
            return;
        }
        // Dock UI's glass in NBA Jam's colour, the ball on fire (App.xaml).
        DockUi.DockTheme.SetAccent(Color.FromRgb(0xFF, 0x8A, 0x2A), animate: false);
        new MainWindow().Show();
    }

    static void OnUnhandled(object sender, DispatcherUnhandledExceptionEventArgs e)
    {
        try
        {
            Directory.CreateDirectory(AppPaths.LogsDir);
            File.AppendAllText(Path.Combine(AppPaths.LogsDir, "launcher-error.log"), $"{DateTime.Now:u} {e.Exception}\n\n");
        }
        catch (Exception) { }
        MessageBox.Show(e.Exception.Message, "NBA Jam OFE+", MessageBoxButton.OK, MessageBoxImage.Error);
        e.Handled = true;
    }
}
