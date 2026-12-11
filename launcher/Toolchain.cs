using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Security.Cryptography.X509Certificates;
using System.Text.Json;
using Microsoft.Win32;

namespace NbaJamLauncher;

public sealed record VsInstance(string Path, Version Version, string Name, string ProductId)
{
    public bool IsBuildTools => ProductId.EndsWith(".BuildTools", StringComparison.OrdinalIgnoreCase);
}

/// <summary>A Visual Studio install with everything the build needs.</summary>
public sealed class Toolchain
{
    public required VsInstance Instance { get; init; }
    public required string VcVars { get; init; }
    /// <summary>The MSVC toolset Inspect checked, VC\Tools\MSVC\&lt;version&gt;.</summary>
    public required string MsvcDir { get; init; }
    public required WindowsSdk Sdk { get; init; }
    public required string LlvmBin { get; init; }
    public required string CMake { get; init; }
    public required string Ninja { get; init; }
    public required int ClangMajor { get; init; }

    public string Description => $"{Instance.Name} {Instance.Version.Major}.{Instance.Version.Minor} · Clang {ClangMajor}";
    public string Clang => Path.Combine(LlvmBin, "clang.exe");
    public string ClangXX => Path.Combine(LlvmBin, "clang++.exe");
    public string MsvcVersion => Path.GetFileName(MsvcDir);

    const string EnvMarker = "==== nbajam-launcher environment ====";

    /// <summary>The environment of an x64 Developer Command Prompt, with Visual Studio's
    /// Clang, CMake and Ninja first on PATH.</summary>
    public async Task<Dictionary<string, string>> CaptureEnvironmentAsync(Action<string> log, CancellationToken cancel)
    {
        // The toolset Inspect checked, named outright: left to itself vcvars64.bat takes the
        // version in a default file, or in a VCToolsVersion it inherits.
        string args = $"/d /s /c \"\"{VcVars}\" -vcvars_ver={MsvcVersion} && echo {EnvMarker} && set\"";
        var (code, output) = await ProcessRunner.CaptureAsync("cmd.exe", args, cancel, psiEnv =>
        {
            foreach (string name in psiEnv.Keys.Where(InheritedFromAnotherSetup).ToList())
            {
                log($"Ignoring {name} from the launcher's environment");
                psiEnv.Remove(name);
            }
            psiEnv["VSCMD_SKIP_SENDTELEMETRY"] = "1";
        });
        int marker = output.IndexOf(EnvMarker, StringComparison.Ordinal);
        foreach (string line in (marker < 0 ? output : output[..marker]).Split('\n'))
            if (line.Contains("[ERROR", StringComparison.Ordinal) || line.Contains("[WARN", StringComparison.Ordinal))
                log("vcvars64.bat: " + line.Trim());
        if (code != 0 || marker < 0)
            throw new InvalidOperationException($"Setting up the Visual Studio environment failed (vcvars64.bat exited with {code}).");
        var env = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (string line in output[(marker + EnvMarker.Length)..].Split('\n'))
        {
            int eq = line.IndexOf('=');
            if (eq <= 0) continue;
            env[line[..eq]] = line[(eq + 1)..].TrimEnd('\r');
        }
        if (!env.ContainsKey("VCINSTALLDIR"))
            throw new InvalidOperationException("Setting up the Visual Studio environment failed (vcvars64.bat set nothing).");
        CompleteSearchPaths(env, log);
        env.TryGetValue("PATH", out string? path);
        env["PATH"] = string.Join(';', LlvmBin, Path.GetDirectoryName(CMake)!, Path.GetDirectoryName(Ninja)!, path ?? "");
        return env;
    }

    /// <summary>Variables that a Developer Command Prompt, another toolchain or the player's own
    /// setup can leave in the launcher's environment. vcvars64.bat builds on them: an inherited
    /// VCToolsVersion picks a toolset that may not be there, and INCLUDE and LIB are extended,
    /// not replaced. The linker reads LINK and _LINK_ as extra options.</summary>
    static bool InheritedFromAnotherSetup(string name) =>
        name.StartsWith("VSCMD_", StringComparison.OrdinalIgnoreCase)
        || name.StartsWith("__VSCMD", StringComparison.OrdinalIgnoreCase)
        || name.StartsWith("__VCVARS", StringComparison.OrdinalIgnoreCase)
        || name.ToUpperInvariant() is "INCLUDE" or "LIB" or "LIBPATH" or "EXTERNAL_INCLUDE"
            or "VCINSTALLDIR" or "VCTOOLSINSTALLDIR" or "VCTOOLSVERSION" or "VCTOOLSREDISTDIR"
            or "VCIDEINSTALLDIR" or "VCVARS_USER_VERSION" or "VSINSTALLDIR" or "DEVENVDIR"
            or "VISUALSTUDIOVERSION" or "WINDOWSSDKDIR" or "WINDOWSSDKVERSION" or "WINDOWSSDKLIBVERSION"
            or "WINDOWSSDKBINPATH" or "WINDOWSSDKVERBINPATH" or "UNIVERSALCRTSDKDIR" or "UCRTVERSION"
            or "PLATFORM" or "CL" or "_CL_" or "LINK" or "_LINK_";

    /// <summary>vcvars64.bat can finish without putting MSVC or the Windows SDK on INCLUDE and
    /// LIB. The build would then fail in CMake's compiler check with "could not open
    /// 'oldnames.lib'", although the file is there. This adds the folders Inspect found.</summary>
    void CompleteSearchPaths(Dictionary<string, string> env, Action<string> log)
    {
        string inc = Path.Combine(Sdk.Root, "Include", Sdk.Version);
        string lib = Path.Combine(Sdk.Root, "Lib", Sdk.Version);
        (string Var, string File, string[] Dirs)[] needs =
        [
            ("INCLUDE", "vector", [Path.Combine(MsvcDir, "include")]),
            ("INCLUDE", "corecrt.h", [Path.Combine(inc, "ucrt")]),
            ("INCLUDE", "windows.h", [Path.Combine(inc, "um"), Path.Combine(inc, "shared"), Path.Combine(inc, "winrt"), Path.Combine(inc, "cppwinrt")]),
            ("LIB", "oldnames.lib", [Path.Combine(MsvcDir, "lib", "x64")]),
            ("LIB", "ucrt.lib", [Path.Combine(lib, "ucrt", "x64")]),
            ("LIB", "kernel32.lib", [Path.Combine(lib, "um", "x64")]),
        ];
        foreach (var (name, file, dirs) in needs)
        {
            env.TryGetValue(name, out string? value);
            var list = (value ?? "").Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
            if (list.Any(d => File.Exists(Path.Combine(d, file)))) continue;
            string[] add = dirs.Where(Directory.Exists).ToArray();
            log($"vcvars64.bat left {file} off {name}; adding {string.Join(", ", add)}");
            env[name] = string.Join(';', add.Concat(list));
            if (!add.Any(d => File.Exists(Path.Combine(d, file))))
                throw new BuildException($"The Build Tools are missing {file}.",
                    $"Open the Visual Studio Installer and choose More > Repair for {Instance.Name}, then try again.");
        }
    }
}

/// <summary>A Windows SDK with the x64 libraries and headers the build needs.</summary>
public sealed record WindowsSdk(string Root, string Version);

/// <summary>What <see cref="ToolchainLocator.Detect"/> found.</summary>
public sealed class ToolchainStatus
{
    public Toolchain? Ready { get; init; }
    /// <summary>An existing Build Tools 2026+ install to add the missing pieces to, if any.</summary>
    public VsInstance? ModifyTarget { get; init; }
    /// <summary>The install <see cref="Missing"/> is about: the modify target, else the newest
    /// Visual Studio found. Null when there is none.</summary>
    public VsInstance? Found { get; init; }
    /// <summary>What the build still needs, by the names the Visual Studio Installer gives them
    /// under Individual components.</summary>
    public IReadOnlyList<string> Missing { get; init; } = [];
}

static class ToolchainLocator
{
    public const int MinClangMajor = 20;   // the generated code needs Clang 20+
    public const int MinVsMajor = 18;      // Visual Studio 2026 ships Clang 20+; 2022 has 19
    public const string BootstrapperUrl = "https://aka.ms/vs/18/stable/vs_buildtools.exe";
    public const string InfoUrl = "https://visualstudio.microsoft.com/visual-cpp-build-tools/";
    public const string ApproxDownload = "about 3 GB to download, about 8 GB on disk";

    // Only the components the build uses, not the "Desktop development with C++" workload: the
    // workload's required parts add the IDE shell, test tools, WebView2 and .NET runtimes, about
    // 1 GB more to download and 3 GB more on disk (measured against Microsoft's 18.12 catalog).
    // The installer resolves each component's own dependencies (vcvars, the CRT, Ninja inside
    // the CMake package).
    static readonly string[] Components =
    [
        "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
        "Microsoft.VisualStudio.Component.VC.CMake.Project",
        "Microsoft.VisualStudio.Component.VC.Llvm.Clang",
        "Microsoft.VisualStudio.Component.Windows11SDK.26100",
    ];

    static string VsWhere => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86),
        "Microsoft Visual Studio", "Installer", "vswhere.exe");

    /// <summary>"A", "A and B", "A, B and C".</summary>
    public static string JoinNames(IReadOnlyList<string> names) => names.Count <= 1
        ? string.Concat(names)
        : string.Join(", ", names.Take(names.Count - 1)) + " and " + names[^1];

    /// <summary>NBAJAM_LAUNCHER_TOOLS_ROOT, for testing: the folder of a separate Build Tools copy.</summary>
    static string? TestRoot =>
        Environment.GetEnvironmentVariable("NBAJAM_LAUNCHER_TOOLS_ROOT") is { Length: > 0 } dir
            ? Path.GetFullPath(dir).TrimEnd('\\') + "\\" : null;

    public static async Task<ToolchainStatus> DetectAsync()
    {
        // For testing the setup screen and --prepare on a PC that has the tools.
        if (Environment.GetEnvironmentVariable("NBAJAM_LAUNCHER_PRETEND_NO_TOOLS") == "1")
            return new ToolchainStatus { Missing = ["Microsoft C++ Build Tools"] };
        // For testing what the setup screen says about a Visual Studio that lacks parts:
        // NBAJAM_LAUNCHER_PRETEND_MISSING lists them (';' between), as this PC's Build Tools'.
        // NBAJAM_LAUNCHER_PRETEND_FOUND="<name>;<version>" makes it another product instead, one
        // the launcher installs Build Tools beside.
        if (Environment.GetEnvironmentVariable("NBAJAM_LAUNCHER_PRETEND_MISSING") is { Length: > 0 } pretend)
        {
            var real = (await QueryInstancesAsync()).OrderByDescending(i => i.Version).FirstOrDefault()
                       ?? new VsInstance(@"C:\BuildTools", new Version(18, 0), "Visual Studio Build Tools 2026", "Microsoft.VisualStudio.Product.BuildTools");
            var found = Environment.GetEnvironmentVariable("NBAJAM_LAUNCHER_PRETEND_FOUND")?.Split(';') is [var name, var version]
                ? new VsInstance(real.Path, Version.Parse(version), name, "Microsoft.VisualStudio.Product.Community")
                : real;
            return new ToolchainStatus
            {
                ModifyTarget = found.IsBuildTools ? found : null,
                Found = found,
                Missing = pretend.Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries),
            };
        }
        var instances = await QueryInstancesAsync();
        // For testing the real install on a PC that has the tools: only a copy under this folder
        // counts, and InstallAsync installs a new one there.
        if (TestRoot is { } root)
            instances = instances.Where(i => (Path.GetFullPath(i.Path).TrimEnd('\\') + "\\").StartsWith(root, StringComparison.OrdinalIgnoreCase)).ToList();
        var sdk = FindWindowsSdk();
        VsInstance? modify = null, newest = null;
        List<string>? modifyMissing = null;
        List<string>? anyMissing = null;
        foreach (var inst in instances.OrderByDescending(i => i.Version))
        {
            var (toolchain, missing) = Inspect(inst, sdk);
            if (toolchain != null) return new ToolchainStatus { Ready = toolchain };
            newest ??= inst;
            anyMissing ??= missing;
            if (modify == null && inst.IsBuildTools && inst.Version.Major >= MinVsMajor)
            {
                modify = inst;
                modifyMissing = missing;
            }
        }
        return new ToolchainStatus
        {
            ModifyTarget = modify,
            Found = modify ?? newest,
            Missing = modifyMissing ?? anyMissing ?? ["Microsoft C++ Build Tools"],
        };
    }

    internal static (Toolchain?, List<string>) Inspect(VsInstance inst, WindowsSdk? sdk)
    {
        var missing = new List<string>();
        string vc = Path.Combine(inst.Path, "VC");
        string vcvars = Path.Combine(vc, "Auxiliary", "Build", "vcvars64.bat");
        string? msvcDir = File.Exists(vcvars) ? FindMsvc(vc) : null;
        if (msvcDir == null) missing.Add("MSVC Build Tools for x64/x86 (Latest)");

        string llvmBin = Path.Combine(vc, "Tools", "Llvm", "x64", "bin");
        int clangMajor = 0;
        string clangLib = Path.Combine(vc, "Tools", "Llvm", "x64", "lib", "clang");
        if (File.Exists(Path.Combine(llvmBin, "clang++.exe")) && Directory.Exists(clangLib))
        {
            foreach (string d in Directory.EnumerateDirectories(clangLib))
                if (int.TryParse(Path.GetFileName(d).Split('.')[0], out int major))
                    clangMajor = Math.Max(clangMajor, major);
        }
        if (clangMajor == 0) missing.Add("C++ Clang Compiler for Windows");
        else if (clangMajor < MinClangMajor) missing.Add($"C++ Clang Compiler for Windows (Clang {MinClangMajor} or newer; this install has Clang {clangMajor})");

        string cmakeRoot = Path.Combine(inst.Path, "Common7", "IDE", "CommonExtensions", "Microsoft", "CMake");
        string cmake = Path.Combine(cmakeRoot, "CMake", "bin", "cmake.exe");
        string ninja = Path.Combine(cmakeRoot, "Ninja", "ninja.exe");
        if (!File.Exists(cmake) || !File.Exists(ninja)) missing.Add("C++ CMake tools for Windows");
        if (sdk == null) missing.Add("Windows 11 SDK");

        if (missing.Count > 0) return (null, missing);
        return (new Toolchain
        {
            Instance = inst, VcVars = vcvars, MsvcDir = msvcDir!, Sdk = sdk!, LlvmBin = llvmBin, CMake = cmake, Ninja = ninja,
            ClangMajor = clangMajor,
        }, missing);
    }

    /// <summary>The MSVC toolset to build with: the one vcvars64.bat would choose when it has
    /// the C++ headers and the x64 libraries, else the newest that has them.</summary>
    internal static string? FindMsvc(string vc)
    {
        string tools = Path.Combine(vc, "Tools", "MSVC");
        if (!Directory.Exists(tools)) return null;
        static bool Complete(string dir) =>
            File.Exists(Path.Combine(dir, "include", "vector")) && File.Exists(Path.Combine(dir, "lib", "x64", "oldnames.lib"));
        string build = Path.Combine(vc, "Auxiliary", "Build");
        foreach (string file in new[] { "Microsoft.VCToolsVersion.v145.default.txt", "Microsoft.VCToolsVersion.default.txt" })
        {
            try
            {
                string path = Path.Combine(build, file);
                if (!File.Exists(path)) continue;
                string version = File.ReadAllText(path).Trim();
                if (version.Length == 0 || version.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0) continue;
                string dir = Path.Combine(tools, version);
                if (Complete(dir)) return dir;
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
        return Directory.EnumerateDirectories(tools)
            .Where(Complete)
            .OrderByDescending(d => Version.TryParse(Path.GetFileName(d), out var v) ? v : new Version())
            .FirstOrDefault();
    }

    static async Task<List<VsInstance>> QueryInstancesAsync()
    {
        var list = new List<VsInstance>();
        if (!File.Exists(VsWhere)) return list;
        try
        {
            var (code, json) = await ProcessRunner.CaptureAsync(VsWhere,
                "-all -prerelease -products * -format json -utf8");
            if (code != 0) return list;
            using var doc = JsonDocument.Parse(json);
            foreach (var e in doc.RootElement.EnumerateArray())
            {
                string? path = e.TryGetProperty("installationPath", out var p) ? p.GetString() : null;
                string? ver = e.TryGetProperty("installationVersion", out var v) ? v.GetString() : null;
                string name = e.TryGetProperty("displayName", out var n) ? n.GetString() ?? "Visual Studio" : "Visual Studio";
                string product = e.TryGetProperty("productId", out var pid) ? pid.GetString() ?? "" : "";
                if (path == null || !Version.TryParse(ver, out var version) || !Directory.Exists(path)) continue;
                list.Add(new VsInstance(path, version, name, product));
            }
        }
        catch (Exception ex) when (ex is JsonException or IOException or Win32Exception or InvalidOperationException) { }
        return list;
    }

    /// <summary>The newest Windows 10/11 SDK with the x64 libraries and the headers the build
    /// uses, or null.</summary>
    internal static WindowsSdk? FindWindowsSdk()
    {
        foreach (var view in new[] { RegistryView.Registry64, RegistryView.Registry32 })
        {
            try
            {
                using var hklm = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, view);
                using var key = hklm.OpenSubKey(@"SOFTWARE\Microsoft\Windows Kits\Installed Roots");
                if (key?.GetValue("KitsRoot10") is not string root) continue;
                string lib = Path.Combine(root, "Lib");
                if (!Directory.Exists(lib)) continue;
                string? version = Directory.EnumerateDirectories(lib)
                    .Select(Path.GetFileName)
                    .Where(v => v != null
                        && File.Exists(Path.Combine(lib, v, "um", "x64", "kernel32.lib"))
                        && File.Exists(Path.Combine(lib, v, "ucrt", "x64", "ucrt.lib"))
                        && File.Exists(Path.Combine(root, "Include", v, "um", "windows.h"))
                        && File.Exists(Path.Combine(root, "Include", v, "ucrt", "corecrt.h")))
                    .OrderByDescending(v => Version.TryParse(v, out var parsed) ? parsed : new Version())
                    .FirstOrDefault();
                if (version != null) return new WindowsSdk(root, version);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Security.SecurityException) { }
        }
        return null;
    }

    /// <summary>Downloads Microsoft's Build Tools bootstrapper, checks its signature, and runs it
    /// (elevated, in passive mode: Microsoft's own progress window, no questions) to install or
    /// complete Build Tools 2026. Returns a message for the player when it did not work.</summary>
    public static async Task<string?> InstallAsync(VsInstance? modify, Action<string> log,
        IProgress<double> downloadProgress, CancellationToken cancel)
    {
        string dir = Path.Combine(Path.GetTempPath(), "nbajam-launcher");
        Directory.CreateDirectory(dir);
        string bootstrapper = Path.Combine(dir, "vs_buildtools.exe");

        log($"Downloading {BootstrapperUrl}");
        using (var http = new HttpClient { Timeout = TimeSpan.FromMinutes(5) })
        using (var response = await http.GetAsync(BootstrapperUrl, HttpCompletionOption.ResponseHeadersRead, cancel))
        {
            response.EnsureSuccessStatusCode();
            long total = response.Content.Headers.ContentLength ?? 0;
            await using var input = await response.Content.ReadAsStreamAsync(cancel);
            await using var output = File.Create(bootstrapper);
            var buffer = new byte[81920];
            long done = 0;
            int n;
            while ((n = await input.ReadAsync(buffer, cancel)) > 0)
            {
                await output.WriteAsync(buffer.AsMemory(0, n), cancel);
                done += n;
                if (total > 0) downloadProgress.Report((double)done / total);
            }
        }

        if (!IsSignedByMicrosoft(bootstrapper))
        {
            File.Delete(bootstrapper);
            return "The downloaded Build Tools installer isn't signed by Microsoft, so it was not run.";
        }

        var args = new List<string>();
        if (modify != null)
        {
            args.AddRange(["modify", "--installPath", modify.Path]);
        }
        else
        {
            if (TestRoot is { } root) args.AddRange(["--installPath", root.TrimEnd('\\')]);
            // A new install of ours keeps no copy of what it downloaded (the installer's cache,
            // another 3 GB in ProgramData). A later modify or repair downloads again.
            args.Add("--nocache");
        }
        foreach (string c in Components) args.AddRange(["--add", c]);
        args.AddRange(["--passive", "--wait", "--norestart"]);
        log($"Running vs_buildtools.exe {string.Join(' ', args.Select(a => a.Contains(' ') ? $"\"{a}\"" : a))}");

        var psi = new ProcessStartInfo(bootstrapper) { UseShellExecute = true, Verb = "runas" };
        foreach (string a in args) psi.ArgumentList.Add(a);
        Process? process;
        try { process = Process.Start(psi); }
        catch (Win32Exception ex) when (ex.NativeErrorCode == 1223)
        {
            return "Windows didn't get permission to install the Build Tools.";
        }
        if (process == null) return "The Build Tools installer didn't start.";
        using (process)
        {
            await process.WaitForExitAsync(cancel);
            int code = process.ExitCode;
            log($"Build Tools installer exited with {code}");
            return code switch
            {
                0 or 3010 => null,  // 3010: done, a restart is recommended
                1602 or 1223 =>"The Build Tools installation was cancelled.",
                5007 => "The Build Tools installation was blocked by policy on this PC.",
                8006 => "Close Visual Studio and the Visual Studio Installer, then try again.",
                1641 => "Windows needs to restart to finish installing the Build Tools. Restart, then open the launcher again.",
                _ => $"The Build Tools installer stopped with code {code}. Its log is in %TEMP% (files named dd_*.log).",
            };
        }
    }

    internal static bool IsSignedByMicrosoft(string file)
    {
        if (!AuthenticodeValid(file)) return false;
        try
        {
#pragma warning disable SYSLIB0057
            using var cert = new X509Certificate2(X509Certificate.CreateFromSignedFile(file));
#pragma warning restore SYSLIB0057
            return cert.Subject.Contains("O=Microsoft Corporation", StringComparison.Ordinal);
        }
        catch (Exception) { return false; }
    }

    // --- WinVerifyTrust ---------------------------------------------------------------

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct WinTrustFileInfo
    {
        public uint cbStruct;
        public string pcwszFilePath;
        public IntPtr hFile;
        public IntPtr pgKnownSubject;
    }

    [StructLayout(LayoutKind.Sequential)]
    struct WinTrustData
    {
        public uint cbStruct;
        public IntPtr pPolicyCallbackData;
        public IntPtr pSIPClientData;
        public uint dwUIChoice;
        public uint fdwRevocationChecks;
        public uint dwUnionChoice;
        public IntPtr pFile;
        public uint dwStateAction;
        public IntPtr hWVTStateData;
        public IntPtr pwszURLReference;
        public uint dwProvFlags;
        public uint dwUIContext;
        public IntPtr pSignatureSettings;
    }

    [DllImport("wintrust.dll", CharSet = CharSet.Unicode)]
    static extern int WinVerifyTrust(IntPtr hwnd, ref Guid action, ref WinTrustData data);

    static bool AuthenticodeValid(string file)
    {
        var action = new Guid("00AAC56B-CD44-11d0-8CC2-00C04FC295EE");  // WINTRUST_ACTION_GENERIC_VERIFY_V2
        var fileInfo = new WinTrustFileInfo { cbStruct = (uint)Marshal.SizeOf<WinTrustFileInfo>(), pcwszFilePath = file };
        IntPtr pFile = Marshal.AllocHGlobal(Marshal.SizeOf<WinTrustFileInfo>());
        try
        {
            Marshal.StructureToPtr(fileInfo, pFile, false);
            var data = new WinTrustData
            {
                cbStruct = (uint)Marshal.SizeOf<WinTrustData>(),
                dwUIChoice = 2,          // WTD_UI_NONE
                fdwRevocationChecks = 0, // WTD_REVOKE_NONE
                dwUnionChoice = 1,       // WTD_CHOICE_FILE
                pFile = pFile,
                dwStateAction = 1,       // WTD_STATEACTION_VERIFY
            };
            int result = WinVerifyTrust(IntPtr.Zero, ref action, ref data);
            data.dwStateAction = 2;      // WTD_STATEACTION_CLOSE
            WinVerifyTrust(IntPtr.Zero, ref action, ref data);
            return result == 0;
        }
        finally
        {
            Marshal.DestroyStructure<WinTrustFileInfo>(pFile);
            Marshal.FreeHGlobal(pFile);
        }
    }
}
