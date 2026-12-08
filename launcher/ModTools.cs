using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json;

namespace NbaJamLauncher;

/// <summary>The mod tools and the Python that runs them, fetched for Add a mod.
///
/// The release ships neither. The tools (tools\mod_import.py and the modules it imports) are
/// published on their own, as the latest release of DockingOnly/nbajam-ofe-plus-mod-tools: a
/// zip with everything under tools\. Add a mod downloads it the first time, and again when that
/// repository has a newer release; tools\VERSION.txt holds the installed release's tag. Python is
/// python.org's official embeddable build, pinned and checked against its SHA-256, unpacked into
/// python\ once. Both downloads are checked before anything in the folder changes, and both stay
/// across launcher updates, since no release ships those folders. Without a connection, tools and
/// a Python that are already here (or a Python installed on the PC) are used as they are.</summary>
static class ModTools
{
    public const string Repo = "DockingOnly/nbajam-ofe-plus-mod-tools";
    public const string Url = "https://github.com/" + Repo;
    const string LatestApi = "https://api.github.com/repos/" + Repo + "/releases/latest";

    // python.org's embeddable build for Windows; the SHA-256 is the one in its SPDX file
    // (python-<version>-embed-amd64.zip.spdx.json).
    const string PythonVersion = "3.14.10";
    const string PythonSha256 = "90905e64a840557d8c1bc4f5b74db3d7ee85e3ffb217611cac1c7813acea4159";
    static string PythonUrl => $"https://www.python.org/ftp/python/{PythonVersion}/python-{PythonVersion}-embed-amd64.zip";

    public static string ToolsDir => Path.Combine(AppPaths.BaseDir, "tools");
    public static string PythonDir => Path.Combine(AppPaths.BaseDir, "python");
    static string VersionFile => Path.Combine(ToolsDir, "VERSION.txt");
    static string StageDir => Path.Combine(AppPaths.BaseDir, ".modtools");

    sealed class FetchException(string message) : Exception(message);

    /// <summary>Makes sure tools\ (the newest release when GitHub can be reached) and a Python
    /// are here. status gets what is happening; log gets a line for mod_import.log. Returns null
    /// when Add a mod can go ahead, else a message for the player.</summary>
    public static async Task<string?> EnsureAsync(Action<string> status, Action<string> log, CancellationToken ct)
    {
        using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(30) };
        http.DefaultRequestHeaders.UserAgent.ParseAdd("nbajam-ofe-plus-launcher");
        bool haveTools = File.Exists(ModImport.Script);
        try
        {
            CleanStage();
            string? installed = haveTools && File.Exists(VersionFile) ? File.ReadAllText(VersionFile).Trim() : null;
            status("Checking for the mod tools…");
            var latest = await LatestAsync(http, ct);
            if (latest == null)
                log("mod tools: the latest release couldn't be found on GitHub");
            else if (!haveTools || installed != latest.Value.Tag)
            {
                status($"Downloading the mod tools ({latest.Value.Tag})…");
                await InstallToolsAsync(http, latest.Value, ct);
                log($"mod tools: installed {latest.Value.Tag}" + (installed != null ? $" (was {installed})" : haveTools ? " (replacing the release's own)" : ""));
                haveTools = true;
            }
            else log($"mod tools: {installed}, the latest");
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or IOException or UnauthorizedAccessException
                                       or InvalidDataException or JsonException or FetchException && !ct.IsCancellationRequested)
        {
            log("mod tools: " + ex.Message);
            if (!haveTools)
                return $"The mod tools couldn't be downloaded ({ex.Message}). Check the internet connection and try again, or get them from {Url} and unzip them into this folder.";
        }

        if (!File.Exists(Path.Combine(PythonDir, "python.exe")))
        {
            try
            {
                status($"Downloading Python {PythonVersion} from python.org (about 11 MB)…");
                await InstallPythonAsync(http, ct);
                log($"python: installed the embeddable {PythonVersion}");
            }
            catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or IOException or UnauthorizedAccessException
                                           or InvalidDataException or FetchException && !ct.IsCancellationRequested)
            {
                log("python: " + ex.Message);
                if (ModImport.FindPython() == null)
                    return $"Python couldn't be downloaded ({ex.Message}). Check the internet connection and try again, or install Python 3 from python.org.";
            }
        }
        CleanStage();
        return null;
    }

    readonly record struct ToolsRelease(string Tag, string ZipUrl, string? Sha256);

    /// <summary>The tools repository's latest release and its zip, or null if it has none.</summary>
    static async Task<ToolsRelease?> LatestAsync(HttpClient http, CancellationToken ct)
    {
        using var request = new HttpRequestMessage(HttpMethod.Get, LatestApi);
        request.Headers.Accept.ParseAdd("application/vnd.github+json");
        using var response = await http.SendAsync(request, ct);
        response.EnsureSuccessStatusCode();
        using var doc = JsonDocument.Parse(await response.Content.ReadAsStringAsync(ct));
        string tag = doc.RootElement.TryGetProperty("tag_name", out var t) ? t.GetString() ?? "" : "";
        if (tag.Length == 0 || !doc.RootElement.TryGetProperty("assets", out var assets) || assets.ValueKind != JsonValueKind.Array)
            return null;
        string prefix = Url + "/releases/download/";
        foreach (var a in assets.EnumerateArray())
        {
            string name = a.TryGetProperty("name", out var n) ? n.GetString() ?? "" : "";
            string url = a.TryGetProperty("browser_download_url", out var u) ? u.GetString() ?? "" : "";
            if (!name.EndsWith(".zip", StringComparison.OrdinalIgnoreCase) || !url.StartsWith(prefix, StringComparison.Ordinal)) continue;
            string? sha = a.TryGetProperty("digest", out var d) && d.GetString() is { } digest
                          && digest.StartsWith("sha256:", StringComparison.OrdinalIgnoreCase) ? digest[7..].ToLowerInvariant() : null;
            return new ToolsRelease(tag, url, sha);
        }
        return null;
    }

    static async Task InstallToolsAsync(HttpClient http, ToolsRelease release, CancellationToken ct)
    {
        Directory.CreateDirectory(StageDir);
        string zip = Path.Combine(StageDir, "tools.zip");
        await DownloadAsync(http, release.ZipUrl, zip, release.Sha256, ct);
        string unpacked = Path.Combine(StageDir, "unpacked");
        ZipFile.ExtractToDirectory(zip, unpacked);   // throws for an entry that would land outside
        string tools = Path.Combine(unpacked, "tools");
        if (!File.Exists(Path.Combine(tools, "mod_import.py")))
            throw new FetchException($"the {release.Tag} download has no tools\\mod_import.py");
        File.WriteAllText(Path.Combine(tools, "VERSION.txt"), release.Tag + Environment.NewLine);
        Swap(tools, ToolsDir);
    }

    static async Task InstallPythonAsync(HttpClient http, CancellationToken ct)
    {
        Directory.CreateDirectory(StageDir);
        string zip = Path.Combine(StageDir, "python.zip");
        await DownloadAsync(http, PythonUrl, zip, PythonSha256, ct);
        string unpacked = Path.Combine(StageDir, "python");
        ZipFile.ExtractToDirectory(zip, unpacked);
        if (!File.Exists(Path.Combine(unpacked, "python.exe")))
            throw new FetchException("python.org's download has no python.exe");
        Swap(unpacked, PythonDir);
    }

    /// <summary>Downloads url to path and checks its SHA-256 when one is known.</summary>
    static async Task DownloadAsync(HttpClient http, string url, string path, string? sha256, CancellationToken ct)
    {
        using var response = await http.GetAsync(url, HttpCompletionOption.ResponseHeadersRead, ct);
        response.EnsureSuccessStatusCode();
        await using (var input = await response.Content.ReadAsStreamAsync(ct))
        await using (var output = File.Create(path))
            await input.CopyToAsync(output, ct);
        if (sha256 == null) return;
        string hash;
        await using (var file = File.OpenRead(path))
            hash = Convert.ToHexString(await SHA256.HashDataAsync(file, ct)).ToLowerInvariant();
        if (hash != sha256)
            throw new FetchException("the download doesn't match its checksum, so it wasn't used");
    }

    /// <summary>Puts the folder from the stage in place of target; the old one goes back to the
    /// stage and is deleted with it.</summary>
    static void Swap(string fresh, string target)
    {
        string old = Path.Combine(StageDir, "old-" + Path.GetFileName(target));
        if (Directory.Exists(target)) Directory.Move(target, old);
        try { Directory.Move(fresh, target); }
        catch
        {
            if (Directory.Exists(old) && !Directory.Exists(target)) Directory.Move(old, target);
            throw;
        }
    }

    static void CleanStage()
    {
        try { if (Directory.Exists(StageDir)) Directory.Delete(StageDir, recursive: true); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
    }
}
