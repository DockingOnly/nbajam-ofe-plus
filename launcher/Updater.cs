using System.Diagnostics;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json;

namespace NbaJamLauncher;

/// <summary>Installs a newer release from GitHub over this folder (Update now).
///
/// The release zip (tools/make_release.ps1) is downloaded into .update\ next to the launcher,
/// checked against the SHA-256 GitHub lists for it, and unpacked there. Then each top-level
/// file and folder the release ships (the launcher, buildkit\, licenses\, README.txt,
/// recomplauncher.json) is swapped in: the old one is moved to .update\old\ and the new one moved
/// into place. Moves on one drive are renames, so this takes a moment and can be undone if one
/// fails; Windows lets a running program's file be renamed, which is how the launcher replaces
/// itself. Everything else stays: the game folder, nbajam.exe, nbajam.toml, launcher.json, logs,
/// the player's mods (only mods\README.txt is refreshed), the mod tools and Python that Add a mod
/// fetched (tools\, python\; ModTools.cs keeps them current), and the saves in Documents. The new launcher starts, deletes .update\ and offers to rebuild the game.</summary>
static class Updater
{
    public sealed record Asset(string Name, string Url, long Size, string? Sha256);

    /// <summary>What a release names the launcher (AssemblyName in NbaJamLauncher.csproj).</summary>
    const string LauncherExe = "NBA Jam OFE+ Launcher.exe";

    static string Root => Path.Combine(AppPaths.BaseDir, ".update");
    static string OldDir => Path.Combine(Root, "old");
    static string NewDir => Path.Combine(Root, "new");
    static string DoneFile => Path.Combine(Root, "updated.json");
    static string KeepFile => Path.Combine(Root, "KEEP.txt");

    /// <summary>The player's, never replaced even if a release held one.</summary>
    static readonly HashSet<string> PlayerOwned = new(StringComparer.OrdinalIgnoreCase)
    {
        "game", "nbajam.exe", "nbajam.toml", "nbajam.build.json", "launcher.json", "logs", "reports", "mods", ".update",
    };

    public sealed class UpdateException(string message) : Exception(message);

    public sealed record Done(string Version, string? Url);

    static Task _cleanup = Task.CompletedTask;

    /// <summary>At startup: what the last update installed (null if none), and removes .update\
    /// in the background. The launcher that ran the update may still be closing, holding its
    /// old file, so this tries for a while.</summary>
    public static Done? FinishPending()
    {
        if (!Directory.Exists(Root) || File.Exists(KeepFile)) return null;
        Done? done = Json.Load<Done>(DoneFile);
        _cleanup = Task.Run(async () =>
        {
            for (int attempt = 0; attempt < 30; attempt++)
            {
                try
                {
                    if (!Directory.Exists(Root)) return;
                    foreach (var f in new DirectoryInfo(Root).EnumerateFiles("*", SearchOption.AllDirectories))
                        f.Attributes = FileAttributes.Normal;  // read-only files would stop the delete
                    Directory.Delete(Root, recursive: true);
                    return;
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                {
                    await Task.Delay(500);
                }
            }
        });
        return done;
    }

    /// <summary>The release's Windows zip from GitHub's answer (null when it has none). Only a
    /// download from this repository's own releases is accepted.</summary>
    public static Asset? FindZip(JsonElement release, string tag)
    {
        if (!release.TryGetProperty("assets", out var assets) || assets.ValueKind != JsonValueKind.Array) return null;
        string prefix = $"{Project.RepoUrl}/releases/download/";
        Asset? best = null;
        foreach (var a in assets.EnumerateArray())
        {
            string name = a.TryGetProperty("name", out var n) ? n.GetString() ?? "" : "";
            string url = a.TryGetProperty("browser_download_url", out var u) ? u.GetString() ?? "" : "";
            if (!name.EndsWith(".zip", StringComparison.OrdinalIgnoreCase) || !url.StartsWith(prefix, StringComparison.Ordinal)) continue;
            long size = a.TryGetProperty("size", out var s) && s.TryGetInt64(out long sz) ? sz : 0;
            string? sha = a.TryGetProperty("digest", out var d) && d.GetString() is { } digest
                          && digest.StartsWith("sha256:", StringComparison.OrdinalIgnoreCase) ? digest[7..].ToLowerInvariant() : null;
            var asset = new Asset(name, url, size, sha);
            if (name.EndsWith("-windows-x64.zip", StringComparison.OrdinalIgnoreCase)) return asset;
            best ??= asset;
        }
        return best;
    }

    /// <summary>Downloads, checks and installs release. progress gets 0..1 and what is happening.
    /// Returns the new launcher's path, to start in place of this one. Throws UpdateException
    /// with a message for the player when it can't; then nothing in the folder has changed.
    /// Cancelling works until the files start moving.</summary>
    public static async Task<string> InstallAsync(Project.Release release, Action<double, string> progress, CancellationToken ct)
    {
        if (release.Zip is not { } zip)
            throw new UpdateException("This release has no Windows download on GitHub.");
        await _cleanup;
        if (File.Exists(KeepFile))
            throw new UpdateException($"An earlier update left files to put back in {Root} (KEEP.txt says how). Sort that out first.");
        try
        {
            if (Directory.Exists(Root)) Directory.Delete(Root, recursive: true);
            Directory.CreateDirectory(Root);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new UpdateException($"Couldn't clear the .update folder: {ex.Message}");
        }
        File.SetAttributes(Root, File.GetAttributes(Root) | FileAttributes.Hidden);

        string zipPath = Path.Combine(Root, zip.Name);
        try
        {
            await DownloadAsync(zip, zipPath, release.Version, progress, ct);
            progress(1, "Unpacking");
            string root = await Task.Run(() => Unpack(zipPath, ct), ct);
            CheckRelease(root, release.Version);
            File.Delete(zipPath);
            ct.ThrowIfCancellationRequested();
            progress(1, "Installing");
            await Task.Run(() => Swap(root));
            Json.Save(DoneFile, new Done(release.Version.ToString(), release.Url));
            return Path.Combine(AppPaths.BaseDir, LauncherExe);
        }
        catch (Exception ex) when (ex is not UpdateException)
        {
            CleanUpFailed();
            if (ex is OperationCanceledException) throw;
            throw new UpdateException(ex switch
            {
                HttpRequestException or TaskCanceledException => "The download stopped: " + ex.Message,
                InvalidDataException => "The download isn't a readable zip file.",
                _ => ex.Message,
            });
        }
        catch (UpdateException)
        {
            CleanUpFailed();
            throw;
        }
    }

    static async Task DownloadAsync(Asset zip, string path, Version version, Action<double, string> progress, CancellationToken ct)
    {
        using var http = new HttpClient { Timeout = Timeout.InfiniteTimeSpan };
        http.DefaultRequestHeaders.UserAgent.ParseAdd("nbajam-ofe-plus-launcher");
        using var response = await http.GetAsync(zip.Url, HttpCompletionOption.ResponseHeadersRead, ct);
        response.EnsureSuccessStatusCode();
        long total = response.Content.Headers.ContentLength ?? zip.Size;
        using var sha = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        await using (var input = await response.Content.ReadAsStreamAsync(ct))
        await using (var output = File.Create(path))
        {
            var buffer = new byte[1 << 17];
            long done = 0;
            var clock = Stopwatch.StartNew();
            int read;
            // A stalled connection never ends on its own: give up after a minute without data.
            using var stall = CancellationTokenSource.CreateLinkedTokenSource(ct);
            while (true)
            {
                stall.CancelAfter(TimeSpan.FromSeconds(60));
                try { read = await input.ReadAsync(buffer, stall.Token); }
                catch (OperationCanceledException) when (!ct.IsCancellationRequested)
                {
                    throw new UpdateException("The download stopped: GitHub sent nothing for a minute.");
                }
                if (read == 0) break;
                await output.WriteAsync(buffer.AsMemory(0, read), ct);
                sha.AppendData(buffer, 0, read);
                done += read;
                if (clock.ElapsedMilliseconds > 100 || done == total)
                {
                    clock.Restart();
                    progress(total > 0 ? (double)done / total : 0,
                        total > 0 ? $"Downloading {version} · {done / 1048576.0:N0} of {total / 1048576.0:N0} MB" : $"Downloading {version}");
                }
            }
            if (zip.Size > 0 && done != zip.Size)
                throw new UpdateException($"The download ended early ({done / 1048576.0:N0} of {zip.Size / 1048576.0:N0} MB).");
        }
        string hash = Convert.ToHexString(sha.GetHashAndReset()).ToLowerInvariant();
        if (zip.Sha256 != null && hash != zip.Sha256)
            throw new UpdateException("The download doesn't match the checksum GitHub lists for it, so it wasn't installed.");
    }

    /// <summary>Unpacks into .update\new and returns the folder holding the launcher (the zip's
    /// root, or its one top folder if someone repacked it that way).</summary>
    static string Unpack(string zipPath, CancellationToken ct)
    {
        string dest = Path.GetFullPath(NewDir) + Path.DirectorySeparatorChar;
        using (var archive = ZipFile.OpenRead(zipPath))
        {
            foreach (var entry in archive.Entries)
            {
                ct.ThrowIfCancellationRequested();
                string target = Path.GetFullPath(Path.Combine(dest, entry.FullName));
                if (!target.StartsWith(dest, StringComparison.OrdinalIgnoreCase))
                    throw new UpdateException($"The download holds a file outside its folder ({entry.FullName}), so it wasn't installed.");
                if (entry.FullName.EndsWith('/') || entry.FullName.EndsWith('\\'))
                {
                    Directory.CreateDirectory(target);
                    continue;
                }
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                entry.ExtractToFile(target, overwrite: true);
            }
        }
        if (File.Exists(Path.Combine(NewDir, LauncherExe))) return NewDir;
        var dirs = Directory.GetDirectories(NewDir);
        if (dirs.Length == 1 && Directory.GetFiles(NewDir).Length == 0 && File.Exists(Path.Combine(dirs[0], LauncherExe))) return dirs[0];
        throw new UpdateException($"The download has no {LauncherExe}, so it wasn't installed.");
    }

    static void CheckRelease(string root, Version version)
    {
        var kit = Json.Load<KitInfo>(Path.Combine(root, "buildkit", "kit.json"));
        if (kit == null || !Project.TryParse(kit.Version, out var v))
            throw new UpdateException("The download has no buildkit, so it wasn't installed.");
        if (v != version)
            throw new UpdateException($"The download holds version {kit.Version}, not {version}, so it wasn't installed.");
    }

    /// <summary>Moves the release's files into place, keeping the old ones in .update\old.
    /// If any move fails, the ones already made are undone.</summary>
    static void Swap(string root)
    {
        Directory.CreateDirectory(OldDir);
        var moves = new List<(string From, string To)>();
        try
        {
            foreach (string entry in Directory.EnumerateFileSystemEntries(root).ToList())
            {
                string name = Path.GetFileName(entry);
                string target = Path.Combine(AppPaths.BaseDir, name);
                if (name.Equals("mods", StringComparison.OrdinalIgnoreCase))
                {
                    RefreshModsReadme(entry);
                    continue;
                }
                if (PlayerOwned.Contains(name)) continue;
                if (File.Exists(target) || Directory.Exists(target)) Move(target, Path.Combine(OldDir, name), moves);
                Move(entry, target, moves);
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            for (int i = moves.Count - 1; i >= 0; i--)
            {
                try { MoveOnce(moves[i].To, moves[i].From); } catch (Exception) { /* best effort; the rest still goes back */ }
            }
            throw new UpdateException(
                $"A file in the launcher's folder is in use ({ex.Message}). Close the game and anything else using that folder, then try again.");
        }
    }

    static void RefreshModsReadme(string newMods)
    {
        try
        {
            Directory.CreateDirectory(AppPaths.ModsDir);
            foreach (string file in Directory.GetFiles(newMods))
                File.Copy(file, Path.Combine(AppPaths.ModsDir, Path.GetFileName(file)), overwrite: true);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }  // only a readme
    }

    /// <summary>A virus scanner looking at a new file can hold it for a moment: tries for about two seconds.</summary>
    static void Move(string from, string to, List<(string, string)> moves)
    {
        for (int attempt = 1; ; attempt++)
        {
            try
            {
                MoveOnce(from, to);
                moves.Add((from, to));
                return;
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException && attempt < 10)
            {
                Thread.Sleep(200);
            }
        }
    }

    static void MoveOnce(string from, string to)
    {
        if (Directory.Exists(from)) Directory.Move(from, to);
        else File.Move(from, to);
    }

    /// <summary>After a failed update: removes the download, but keeps .update\old if an undo
    /// left anything there, marked with KEEP.txt so no clean-up deletes it.</summary>
    static void CleanUpFailed()
    {
        try
        {
            bool oldLeft = Directory.Exists(OldDir) && Directory.EnumerateFileSystemEntries(OldDir).Any();
            if (!oldLeft) { if (Directory.Exists(Root)) Directory.Delete(Root, recursive: true); }
            else
            {
                if (Directory.Exists(NewDir)) Directory.Delete(NewDir, recursive: true);
                File.WriteAllText(KeepFile,
                    "An update couldn't be undone completely. The files in the \"old\" folder belong next to the launcher: " +
                    "move them back, then delete this .update folder.\r\n");
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
    }
}
