namespace NbaJamLauncher;

/// <summary>Adds a mod as the player downloaded it by running tools\mod_import.py, which writes
/// mods\&lt;id&gt;\: an NBA Jam OFE+ mod's .zip (tools\mod_pack.py makes them) or folder, copied
/// as it is, or a PlayStation 3 mod (its .zip, its .pkg files or a folder holding them), whose
/// packages it reads itself (no RPCS3) and converts. The tools and Python (python\python.exe, else
/// one installed on the PC) aren't in the release: ModTools fetches them first.</summary>
static class ModImport
{
    public sealed record Result(bool Ok, string? ModId, string Message);

    public static string Script => Path.Combine(AppPaths.BaseDir, "tools", "mod_import.py");
    public static string Log => Path.Combine(AppPaths.LogsDir, "mod_import.log");

    /// <summary>True for what a drop or the file picker may hand us.</summary>
    public static bool Accepts(string path) =>
        Directory.Exists(path)
        || path.EndsWith(".pkg", StringComparison.OrdinalIgnoreCase)
        || path.EndsWith(".zip", StringComparison.OrdinalIgnoreCase);

    /// <summary>The Python to run the tools with, and the arguments that go before the script.</summary>
    public static (string Exe, string[] Prefix)? FindPython()
    {
        string bundled = Path.Combine(ModTools.PythonDir, "python.exe");
        if (File.Exists(bundled)) return (bundled, []);
        foreach (string dir in (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator))
        {
            if (dir.Length == 0) continue;
            // The Microsoft Store's python.exe stand-ins open the Store instead of running.
            if (dir.Contains("WindowsApps", StringComparison.OrdinalIgnoreCase)) continue;
            try
            {
                string py = Path.Combine(dir, "py.exe");
                if (File.Exists(py)) return (py, ["-3"]);
                string python = Path.Combine(dir, "python.exe");
                if (File.Exists(python)) return (python, []);
            }
            catch (ArgumentException) { }
        }
        return null;
    }

    /// <summary>status gets what happens before the import starts (fetching the tools);
    /// progress gets the import's percentage and step.</summary>
    public static async Task<Result> RunAsync(IReadOnlyList<string> sources, Action<string> status,
        Action<int, string> progress, CancellationToken cancel)
    {
        if (!AppPaths.GameUnpacked)
            return new(false, null, "Build the game first: mods are made from your copy of it.");

        Directory.CreateDirectory(AppPaths.LogsDir);
        using var log = new StreamWriter(Log, append: false);
        log.WriteLine($"{DateTime.Now:yyyy-MM-dd HH:mm:ss} adding {string.Join(" ", sources.Select(a => "\"" + a + "\""))}");
        try
        {
            if (await ModTools.EnsureAsync(status, line => log.WriteLine(line), cancel) is { } problem)
                return new(false, null, problem);
        }
        catch (OperationCanceledException)
        {
            return new(false, null, "Stopped.");
        }
        var python = FindPython();
        if (python == null)
            return new(false, null, "Adding a mod needs Python, and none could be downloaded or found. Install Python 3 from python.org and try again.");

        // -I: ignore the PC's PYTHON* variables and user packages; -X utf8: any file name prints.
        var args = new List<string>(python.Value.Prefix) { "-I", "-X", "utf8", Script };
        args.AddRange(sources);
        args.AddRange(["--force", "--progress", "--mods", AppPaths.ModsDir]);
        log.WriteLine($"{python.Value.Exe} {string.Join(" ", args.Select(a => "\"" + a + "\""))}");
        string? modId = null;
        string lastLine = "";
        int code;
        try
        {
            code = await ProcessRunner.RunAsync(python.Value.Exe, args, AppPaths.BaseDir, null, line =>
            {
                lock (log) log.WriteLine(line);
                if (line.StartsWith("progress: ", StringComparison.Ordinal))
                {
                    string rest = line[10..];
                    int sp = rest.IndexOf(' ');
                    if (int.TryParse(sp < 0 ? rest : rest[..sp], out int pct))
                        progress(pct, sp < 0 ? "" : rest[(sp + 1)..]);
                    return;
                }
                if (line.StartsWith("mod id: ", StringComparison.Ordinal)) modId = line[8..].Trim();
                if (line.Trim().Length > 0) lastLine = line.Trim();
            }, cancel);
        }
        catch (OperationCanceledException)
        {
            return new(false, null, "Stopped.");
        }
        catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or IOException)
        {
            return new(false, null, "Couldn't start Python: " + ex.Message);
        }
        lock (log) log.WriteLine($"exit code {code}");
        if (code == 0 && modId != null) return new(true, modId, "");
        if (lastLine.StartsWith("error: ", StringComparison.Ordinal)) lastLine = lastLine[7..];
        return new(false, null, lastLine.Length > 0 ? lastLine : $"The import stopped (exit code {code}).");
    }
}
