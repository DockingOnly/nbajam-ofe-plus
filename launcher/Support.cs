using System.IO.Compression;
using System.Text;
using System.Text.Json;
using Microsoft.Win32;

namespace NbaJamLauncher;

static class Project
{
    /// <summary>The GitHub repository releases come from ("owner/name"), stamped in at build time
    /// (the Repo property in NbaJamLauncher.csproj, set by tools/make_release.ps1). Empty in a
    /// build without one: then the update check and the "new issue" link stay off.</summary>
    public static readonly string Repo = typeof(Project).Assembly
        .GetCustomAttributes(typeof(System.Reflection.AssemblyMetadataAttribute), false)
        .OfType<System.Reflection.AssemblyMetadataAttribute>()
        .FirstOrDefault(a => a.Key == "Repo")?.Value is { } r && r.Contains('/') ? r.Trim() : "";
    public static string RepoUrl => Repo.Length > 0 ? "https://github.com/" + Repo : "";
    public static string? NewIssueUrl => Repo.Length > 0 ? RepoUrl + "/issues/new" : null;
    static string LatestReleaseApi => $"https://api.github.com/repos/{Repo}/releases/latest";

    /// <summary>The port version this folder holds: the buildkit's, else the launcher's own.</summary>
    public static Version? CurrentVersion(KitInfo? kit)
    {
        if (kit is { Version.Length: > 0 } && kit.Version != "dev" && TryParse(kit.Version, out var v)) return v;
        var asm = typeof(Project).Assembly.GetName().Version;
        return asm == null ? null : new Version(asm.Major, asm.Minor, Math.Max(asm.Build, 0));
    }

    /// <summary>"v1.2.1" or "1.2.1" (anything after a '-' or '+' is ignored).</summary>
    public static bool TryParse(string text, out Version version)
    {
        string t = text.Trim().TrimStart('v', 'V');
        int cut = t.IndexOfAny(['-', '+']);
        if (cut >= 0) t = t[..cut];
        if (Version.TryParse(t, out var parsed))
        {
            version = new Version(parsed.Major, parsed.Minor, Math.Max(parsed.Build, 0));
            return true;
        }
        version = new Version(0, 0, 0);
        return false;
    }

    /// <summary>A release. Zip is its Windows download, known only right after asking GitHub
    /// (never from the answer saved in launcher.json).</summary>
    public sealed record Release(Version Version, string Tag, string Url, Updater.Asset? Zip = null);

    /// <summary>True under RecompLauncher, which brings its players every release itself (its
    /// DEVELOPERS.md update rule): then the launcher neither checks for nor installs updates.</summary>
    public static bool UnderRecompLauncher => Environment.GetEnvironmentVariable("RECOMPLAUNCHER") == "1";

    /// <summary>The newest full release on GitHub (pre-releases are left out), asked at most
    /// twice a day; between checks the answer saved in launcher.json is used. Null when it
    /// can't be found out, when update checks are off in launcher.json ("CheckForUpdates"), or
    /// under RecompLauncher. force (Check for updates, Update now) always asks GitHub, even
    /// with automatic checks off.</summary>
    public static async Task<Release?> LatestReleaseAsync(LauncherSettings settings, bool force = false)
    {
        if (Repo.Length == 0 || UnderRecompLauncher) return null;
        if (!force && !settings.CheckForUpdates) return null;
        if (!force && DateTime.UtcNow - settings.LastUpdateCheck < TimeSpan.FromHours(12))
            return settings.LatestTag is { Length: > 0 } tag && TryParse(tag, out var cached)
                ? new Release(cached, tag, settings.LatestUrl ?? RepoUrl + "/releases/latest") : null;
        try
        {
            using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(force ? 15 : 6) };
            http.DefaultRequestHeaders.UserAgent.ParseAdd("nbajam-ofe-plus-launcher");
            http.DefaultRequestHeaders.Accept.ParseAdd("application/vnd.github+json");
            using var doc = JsonDocument.Parse(await http.GetStringAsync(LatestReleaseApi));
            string tag = doc.RootElement.GetProperty("tag_name").GetString() ?? "";
            string url = doc.RootElement.TryGetProperty("html_url", out var u) ? u.GetString() ?? "" : "";
            if (!url.StartsWith(RepoUrl + "/", StringComparison.Ordinal)) url = RepoUrl + "/releases/latest";
            settings.LastUpdateCheck = DateTime.UtcNow;
            settings.LatestTag = tag;
            settings.LatestUrl = url;
            settings.Save();
            return TryParse(tag, out var v) ? new Release(v, tag, url, Updater.FindZip(doc.RootElement, tag)) : null;
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or JsonException
                                       or KeyNotFoundException or InvalidOperationException)
        {
            return null;
        }
    }
}

/// <summary>The player's mods: folders in mods\ next to the game (see mods/README.md). The
/// game plays the one named by mod = "..." in nbajam.toml from its next start.</summary>
static class Mods
{
    public sealed record Mod(string Id, string Name, string? Author);

    public static List<Mod> List()
    {
        var mods = new List<Mod>();
        try
        {
            if (!Directory.Exists(AppPaths.ModsDir)) return mods;
            foreach (var dir in new DirectoryInfo(AppPaths.ModsDir).EnumerateDirectories().OrderBy(d => d.Name, StringComparer.OrdinalIgnoreCase))
            {
                // A mod being added (mod_import.py's .unpacking-<pid> and <id>.importing) isn't one yet.
                if (dir.Name.StartsWith('.') || dir.Name.EndsWith(".importing", StringComparison.OrdinalIgnoreCase)) continue;
                string toml = Path.Combine(dir.FullName, "mod.toml");
                bool hasData = Directory.Exists(Path.Combine(dir.FullName, "data"));
                if (!hasData && !File.Exists(toml)) continue;
                mods.Add(new Mod(dir.Name, Field(toml, "name") ?? dir.Name, Field(toml, "author")));
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        return mods;
    }

    /// <summary>The chosen mod's id, or "" for the base game.</summary>
    public static string Current() => GameConfig.Get("mod") ?? "";

    public static void Choose(string id) => GameConfig.Set("mod", "\"" + id.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\"");

    // A top-level string in mod.toml: key = "value".
    static string? Field(string toml, string key)
    {
        try
        {
            if (!File.Exists(toml)) return null;
            foreach (string line in File.ReadLines(toml))
            {
                string t = line.Trim();
                if (t.StartsWith('[')) break;
                if (!t.StartsWith(key, StringComparison.Ordinal)) continue;
                string rest = t[key.Length..].TrimStart();
                if (!rest.StartsWith('=')) continue;
                rest = rest[1..].Trim();
                if (rest.Length >= 2 && rest[0] == '"' && rest.IndexOf('"', 1) is int end and > 0) return rest[1..end];
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        return null;
    }
}

/// <summary>The player's name, player_name in nbajam.toml: player 1's in the game and the
/// gamertag online, from the game's next start.</summary>
static class PlayerName
{
    public const int MaxLength = 15;
    /// <summary>What the game shows when no name is set (the SDK profile's).</summary>
    public const string Default = "User";

    /// <summary>The saved name, cleaned as the game cleans it, or "" when none is set.</summary>
    public static string Current() => Clean(GameConfig.Get("player_name") ?? "");

    /// <summary>The name as the game and the online server keep it (CleanName in
    /// src/nbajam_net.cpp, clean_gamertag in server/storage.py): ASCII letters, digits and
    /// single spaces, starting with a letter, at most 15 characters.</summary>
    public static string Clean(string raw)
    {
        var name = new StringBuilder();
        bool space = false;
        foreach (char c in raw)
        {
            if (c == ' ') { space = true; continue; }
            if (!char.IsAsciiLetter(c) && !(char.IsAsciiDigit(c) && name.Length > 0)) continue;
            if (space && name.Length > 0) name.Append(' ');
            name.Append(c);
            space = false;
        }
        return name.ToString(0, Math.Min(name.Length, MaxLength)).TrimEnd(' ');
    }

    /// <summary>Saves the cleaned name; an empty one means the game's own (User). Quotes and
    /// backslashes never get through Clean, so the TOML string needs no escapes.</summary>
    public static void Save(string raw) => GameConfig.Set("player_name", "\"" + Clean(raw) + "\"");
}

/// <summary>Puts the video settings back to their defaults, the same as holding Shift while the
/// game starts: removes their lines from nbajam.toml and the pending-restart file.</summary>
static class VideoSettings
{
    // The cvars of the VIDEO tab's rows (g_rows in src/nbajam_video_settings.cpp).
    static readonly string[] Keys =
    [
        "fullscreen", "vsync", "present_letterbox", "anisotropic_override",
        "resolution_scale", "msaa_max_samples", "frame_rate",
    ];

    public static void Reset()
    {
        foreach (string key in Keys) GameConfig.Remove(key);
        string pending = Path.Combine(AppPaths.BaseDir, "video.pending");
        if (File.Exists(pending)) File.Delete(pending);
    }
}

/// <summary>"Report a problem": one zip with what's needed to look into a problem.</summary>
static class ProblemReport
{
    public static string ReportsDir => Path.Combine(AppPaths.BaseDir, "reports");
    const int GameLogsKept = 3;

    /// <summary>The newest crash dump in the logs folder, if any.</summary>
    public static FileInfo? NewestCrashDump()
    {
        try
        {
            var dir = new DirectoryInfo(AppPaths.LogsDir);
            return dir.Exists
                ? dir.GetFiles("*.dmp").OrderByDescending(f => f.LastWriteTimeUtc).FirstOrDefault()
                : null;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return null; }
    }

    /// <summary>Writes reports\problem-report-&lt;date&gt;-&lt;time&gt;.zip and returns its path.</summary>
    public static string Create(KitInfo? kit)
    {
        Directory.CreateDirectory(ReportsDir);
        string zipPath = Path.Combine(ReportsDir, $"problem-report-{DateTime.Now:yyyyMMdd-HHmmss}.zip");
        using var zip = ZipFile.Open(zipPath, ZipArchiveMode.Create);

        var logs = new DirectoryInfo(AppPaths.LogsDir);
        if (logs.Exists)
        {
            foreach (var log in logs.GetFiles("nbajam_*.log").OrderByDescending(f => f.LastWriteTimeUtc).Take(GameLogsKept))
                Add(zip, log.FullName, "logs/" + log.Name);
            Add(zip, AppPaths.BuildLog, "logs/build.log");
        }
        if (NewestCrashDump() is { } dump) Add(zip, dump.FullName, "logs/" + dump.Name);
        Add(zip, AppPaths.GameSettings, "nbajam.toml");
        Add(zip, AppPaths.BuildInfoFile, "nbajam.build.json");
        Add(zip, AppPaths.LauncherSettingsFile, "launcher.json");
        Add(zip, Path.Combine(AppPaths.BaseDir, "video.pending"), "video.pending");

        var system = zip.CreateEntry("system.txt");
        using (var w = new StreamWriter(system.Open(), new UTF8Encoding(false)))
            w.Write(SystemSummary(kit));
        return zipPath;
    }

    // Copies a file even while the game still has it open (its current log).
    static void Add(ZipArchive zip, string path, string name)
    {
        try
        {
            if (!File.Exists(path)) return;
            using var src = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using var dst = zip.CreateEntry(name, CompressionLevel.Optimal).Open();
            src.CopyTo(dst);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
    }

    static string SystemSummary(KitInfo? kit)
    {
        var s = new StringBuilder();
        var launcher = typeof(ProblemReport).Assembly.GetName().Version;
        s.AppendLine($"Report made:   {DateTime.Now:yyyy-MM-dd HH:mm:ss zzz}");
        s.AppendLine($"Port version:  {kit?.Version ?? "(no buildkit)"}");
        s.AppendLine($"Launcher:      {launcher?.ToString(3)}");
        var build = BuildInfo.Load();
        s.AppendLine(build == null
            ? "Game build:    (not built)"
            : $"Game build:    kit {build.KitVersion}, {build.Toolchain}, built {build.BuiltAt:yyyy-MM-dd HH:mm}");
        s.AppendLine($"Windows:       {WindowsVersion()}");
        s.AppendLine($"CPU:           {Registry.GetValue(@"HKEY_LOCAL_MACHINE\HARDWARE\DESCRIPTION\System\CentralProcessor\0", "ProcessorNameString", null)?.ToString()?.Trim() ?? "?"} ({Environment.ProcessorCount} threads)");
        s.AppendLine($"Memory:        {GC.GetGCMemoryInfo().TotalAvailableMemoryBytes / (1024.0 * 1024 * 1024):0.0} GB");
        foreach (string gpu in Gpus()) s.AppendLine($"GPU:           {gpu}");
        var dump = NewestCrashDump();
        s.AppendLine($"Newest crash:  {(dump == null ? "none" : $"{dump.Name} ({dump.LastWriteTime:yyyy-MM-dd HH:mm})")}");
        return s.ToString();
    }

    static string WindowsVersion()
    {
        const string key = @"HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows NT\CurrentVersion";
        string display = Registry.GetValue(key, "DisplayVersion", null) as string ?? "";
        var v = Environment.OSVersion.Version;
        string name = v.Build >= 22000 ? "Windows 11" : "Windows 10";
        return $"{name} {display} (build {v.Build}.{Registry.GetValue(key, "UBR", 0)})".Replace("  ", " ");
    }

    // Display adapters from the registry: name, driver version and dedicated memory.
    static IEnumerable<string> Gpus()
    {
        var found = new List<string>();
        try
        {
            using var cls = Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}");
            if (cls == null) return found;
            foreach (string sub in cls.GetSubKeyNames().Where(n => n.Length == 4 && n.All(char.IsDigit)))
            {
                try
                {
                    using var k = cls.OpenSubKey(sub);
                    if (k?.GetValue("DriverDesc") is not string name) continue;
                    string driver = k.GetValue("DriverVersion") as string ?? "?";
                    string mem = k.GetValue("HardwareInformation.qwMemorySize") is long bytes && bytes > 0
                        ? $", {bytes / (1024.0 * 1024 * 1024):0.#} GB" : "";
                    found.Add($"{name} (driver {driver}{mem})");
                }
                catch (Exception ex) when (ex is System.Security.SecurityException or UnauthorizedAccessException) { }
            }
        }
        catch (Exception ex) when (ex is System.Security.SecurityException or UnauthorizedAccessException) { }
        return found.Distinct();
    }
}
