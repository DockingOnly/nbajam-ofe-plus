using System.Diagnostics;
using System.Globalization;
using System.Text;

namespace NbaJamLauncher;

/// <summary>The launcher without its window, for RecompLauncher (recomplauncher.json):
///
///   --prepare [--game=&lt;path&gt;] [--accept-vs-license]
///       Builds the game like the Build button, printing "progress 0.42 Text" lines. Without
///       --game it rebuilds from the game folder unpacked earlier. When the build is already
///       current it prints "progress 1 Already built". Exits with 0 when the game is ready.
///   --play [game arguments...]
///       Starts nbajam.exe with the arguments that follow, waits for it and exits with its
///       exit code.
///   --add-mod &lt;the mod's .zip, .pkg files or folder&gt;...
///       Adds a mod (an NBA Jam OFE+ mod's .zip or folder, or a PlayStation 3 mod's .zip or
///       .pkg files) like the Mods window's Add a mod (ModImport.cs), printing
///       "progress 0.42 Text" lines, and chooses it. Exits with 0 when it was added.
///
/// Without these arguments the launcher opens its window as before.</summary>
static class LauncherCli
{
    /// <summary>--play when nbajam.exe hasn't been built yet (exit_codes in recomplauncher.json).</summary>
    public const int NotBuiltExitCode = 4101;

    static readonly TextWriter Out = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true };

    public static bool Handles(string[] args) => args.Length > 0 && args[0] is "--prepare" or "--play" or "--add-mod";

    public static int Run(string[] args)
    {
        try
        {
            return args[0] switch
            {
                "--play" => Play(args[1..]),
                "--add-mod" => Task.Run(() => AddModAsync(args[1..])).GetAwaiter().GetResult(),
                _ => Task.Run(() => PrepareAsync(args[1..])).GetAwaiter().GetResult(),
            };
        }
        catch (Exception ex)
        {
            Out.WriteLine($"Something went wrong: {ex.Message}");
            return 1;
        }
    }

    static int Play(string[] gameArgs)
    {
        if (!AppPaths.GameBuilt)
        {
            Out.WriteLine("The game isn't built yet. Set it up again to build it.");
            return NotBuiltExitCode;
        }
        var psi = new ProcessStartInfo(AppPaths.GameExe) { WorkingDirectory = AppPaths.BaseDir, UseShellExecute = false };
        foreach (string arg in gameArgs) psi.ArgumentList.Add(arg);
        var game = Process.Start(psi) ?? throw new InvalidOperationException("nbajam.exe didn't start.");
        using var job = GameJob.Tie(game);  // closing this launcher closes the game
        // Switching editions restarts the game: the new copy is in the job, so wait for it too.
        for (;;)
        {
            game.WaitForExit();
            var next = job?.NextGame();
            if (next == null) break;
            game.Dispose();
            game = next;
        }
        int exitCode = game.ExitCode;
        game.Dispose();
        return exitCode;
    }

    static async Task<int> AddModAsync(string[] sources)
    {
        if (sources.Length == 0)
        {
            Out.WriteLine("Name the mod's .zip or .pkg files after --add-mod.");
            return 1;
        }
        Progress(0, "Opening the mod");
        var result = await ModImport.RunAsync(sources, what => Progress(0, what),
            (pct, what) => Progress(pct / 100.0, what), CancellationToken.None);
        if (!result.Ok)
        {
            Out.WriteLine(result.Message);
            Out.WriteLine($"The full log is {ModImport.Log}");
            return 1;
        }
        Mods.Choose(result.ModId!);
        Progress(1, $"Added mods\\{result.ModId}; it plays from the next start");
        return 0;
    }

    static async Task<int> PrepareAsync(string[] args)
    {
        string? gamePath = null;
        bool acceptVsLicense = false;
        for (int i = 0; i < args.Length; i++)
        {
            if (args[i].StartsWith("--game=", StringComparison.Ordinal)) gamePath = args[i]["--game=".Length..];
            else if (args[i] == "--game" && i + 1 < args.Length) gamePath = args[++i];
            else if (args[i] == "--accept-vs-license") acceptVsLicense = true;
        }
        if (string.IsNullOrWhiteSpace(gamePath)) gamePath = null;

        Progress(0, "Checking your copy of the game");
        if (!AppPaths.BaseDirWritable())
            return Fail("The game's folder can't be written to.", "Move the game to a library folder you can write to.");
        var kit = KitInfo.Load();
        if (kit == null)
            return Fail("The buildkit folder is missing.", "Install the game again: the release download includes it.");

        GameSource source;
        try
        {
            if (gamePath != null) source = GameSource.Resolve(gamePath);
            else if (AppPaths.GameUnpacked) source = GameSource.FromFolder(AppPaths.GameDir);
            else return Fail("No copy of the game was given, and none is unpacked yet.", "Pick your copy of the game and set it up again.");
        }
        catch (GameSourceException ex)
        {
            // Easy Setup goes back to the copy's row and shows this.
            Out.WriteLine($"wrong-input game {ex.Message}{(ex.Hint != null ? " " + ex.Hint : "")}");
            return 2;
        }

        var built = BuildInfo.Load();
        if (AppPaths.GameBuilt && AppPaths.GameUnpacked && built != null
            && built.KitVersion == kit.Version && built.XexSha256 == source.XexSha256)
        {
            Progress(1, "Already built");
            return 0;
        }
        if (!source.IsKnownVersion)
            Out.WriteLine("Warning: this copy's default.xex isn't the one the port was made for. The build may fail or the game may misbehave.");

        Progress(0, "Looking for Microsoft C++ Build Tools");
        var tools = await ToolchainLocator.DetectAsync();
        if (tools.Ready == null && !acceptVsLicense)
            return Fail("Missing: " + ToolchainLocator.JoinNames(tools.Missing) + ".",
                "Tick Microsoft Visual Studio Build Tools on the setup screen to have them installed, then set up again.");

        var reporter = new ProgressReporter();
        var pipeline = new BuildPipeline(source, tools, kit, reporter);
        try
        {
            await pipeline.RunAsync(CancellationToken.None);
        }
        catch (BuildException ex)
        {
            return Fail(ex.Message, ex.Hint);
        }
        Progress(1, "Your game is ready");
        return 0;
    }

    static int Fail(string message, string? hint)
    {
        // The setup screen shows the last lines, so the reason goes last.
        Out.WriteLine(message);
        if (!string.IsNullOrEmpty(hint)) Out.WriteLine(hint);
        if (File.Exists(AppPaths.BuildLog)) Out.WriteLine($"The full log is {AppPaths.BuildLog}");
        return 1;
    }

    static void Progress(double fraction, string text) =>
        Out.WriteLine(string.Create(CultureInfo.InvariantCulture, $"progress {Math.Clamp(fraction, 0, 1):0.000} {text}"));

    /// <summary>Turns the pipeline's stages into one 0..1 progress, weighted like the window's bar.</summary>
    sealed class ProgressReporter : IBuildReporter
    {
        readonly object _lock = new();
        readonly Dictionary<Stage, double> _fraction = [];
        readonly Stopwatch _sinceLast = Stopwatch.StartNew();
        double _shown = -1;
        string _text = "";

        public void SetStage(Stage stage, StageState state, string? detail = null)
        {
            lock (_lock)
            {
                if (state is StageState.Done or StageState.Skipped) _fraction[stage] = 1;
                Show(stage, state == StageState.Active ? detail : null, force: true);
            }
        }

        public void SetProgress(Stage stage, double fraction, string? detail = null)
        {
            lock (_lock)
            {
                if (fraction >= 0) _fraction[stage] = Math.Clamp(fraction, 0, 1);
                Show(stage, detail, force: false);
            }
        }

        public void Log(string line)
        {
            lock (_lock) Out.WriteLine(line);
        }

        void Show(Stage stage, string? detail, bool force)
        {
            double total = 0;
            foreach (var (s, weight) in BuildPipeline.Weights)
                total += weight * (_fraction.TryGetValue(s, out double f) ? f : 0);
            total = Math.Max(total, _shown);  // never go backwards
            string title = MainWindow.StageTitles.First(t => t.Stage == stage).Title;
            string text = string.IsNullOrEmpty(detail) ? title : $"{title}: {detail}";
            // Ninja reports every file; a few lines a second are plenty.
            if (!force && _sinceLast.ElapsedMilliseconds < 500 && (text == _text || total - _shown < 0.01)) return;
            _shown = total;
            _text = text;
            _sinceLast.Restart();
            Progress(total, text);
        }
    }
}
