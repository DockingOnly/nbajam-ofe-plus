<#
.SYNOPSIS
    Assembles a release folder: the launcher plus the build kit it compiles the game from.

.DESCRIPTION
    The release contains no game code or data, and no compiled game either: the launcher
    builds nbajam.exe on the player's PC from their own copy of the game. What ships:

      NBA Jam OFE+ Launcher.exe the launcher (self-contained .NET 8)
      buildkit\kit.json         kit version and commit; the launcher offers a rebuild when it changes
      buildkit\source\          this repository's sources (CMakeLists.txt, src\, thirdparty\, *.toml, patch notes)
      buildkit\sdk\             the installed, patched ReXGlue SDK, Release files only
      mods\                     empty: the player's own mods go here
      recomplauncher.json       setup, Play and settings for RecompLauncher (recomplauncher.com)
      README.txt, licenses\

    No mod tools and no Python ship. The tools are released on their own, from
    github.com/DockingOnly/nbajam-ofe-plus-mod-tools (tools/sync_mod_tools.ps1), and the
    launcher's "Add a mod" downloads that repository's latest release into tools\ and python.org's
    embeddable Python into python\ the first time (launcher/ModTools.cs).

    Before it zips anything it refuses game files (.xex, .ast, .viv, .xpr, the game's
    databases), a prebuilt nbajam.exe and recompiled code.

.PARAMETER SdkDir
    The installed ReXGlue SDK, built with 3on3NHL-recomp's patches and this repository's
    patches/rexglue (see README.md).

.PARAMETER Version
    Release version, written to buildkit\kit.json. Defaults to the launcher's <Version>.

.PARAMETER LauncherExe
    A launcher built by the Launcher workflow (.github/workflows/launcher.yml) and signed through
    SignPath (docs/SIGNING.md), to ship instead of building one here. Its version must match the
    release and its signature must be valid, or nothing is assembled. Its update check and issue
    link name the repository the workflow ran in. Get it with:
    gh run download <run id> -n nbajam-ofe-plus-launcher-signed -D out\ci-launcher

.EXAMPLE
    pwsh tools/make_release.ps1 -Zip

.EXAMPLE
    pwsh tools/make_release.ps1 -LauncherExe "out\ci-launcher\NBA Jam OFE+ Launcher.exe" -Zip
#>
param(
    [string]$SdkDir = (Join-Path $PSScriptRoot '..\..\rexglue-sdk\out\install\win-amd64'),
    [string]$Version,
    [string]$OutDir = (Join-Path $PSScriptRoot '..\out\release'),
    [string]$LauncherExe,
    [switch]$Zip,
    # Build from uncommitted changes (for testing the kit; never for a published release).
    [switch]$AllowDirty,
    # The GitHub repository releases come from, "owner/name". Defaults to the origin remote's.
    # (Not -Repo: PowerShell names ignore case, and $repo is this repository's folder.)
    # The launcher checks it for new releases and links its issues; recomplauncher.json names it.
    [string]$GitHubRepo
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$SdkDir = (Resolve-Path $SdkDir).Path
if (-not (Test-Path (Join-Path $SdkDir 'lib\cmake\rexglue\rexglueConfig.cmake'))) {
    throw "$SdkDir is not an installed ReXGlue SDK (lib\cmake\rexglue\rexglueConfig.cmake is missing)."
}

# The launcher checks the player's copy against constants in GameSource.cs; they must be the
# version this repository is locked to (game.lock.toml), or every player sees a warning.
$lock = Get-Content (Join-Path $repo 'game.lock.toml') -Raw
$gameSource = Get-Content (Join-Path $repo 'launcher\GameSource.cs') -Raw
$lockTitle = [regex]::Match($lock, '(?m)^title_id\s*=\s*"([0-9A-Fa-f]{8})"').Groups[1].Value
$lockXex = [regex]::Match($lock, '(?ms)^\[xex\].*?^sha256\s*=\s*"([0-9a-f]{64})"').Groups[1].Value
$srcTitle = [regex]::Match($gameSource, 'TitleId\s*=\s*0x([0-9A-Fa-f]{8})').Groups[1].Value
$srcXex = [regex]::Match($gameSource, 'KnownXexSha256\s*=\s*"([0-9a-f]{64})"').Groups[1].Value
if (-not $lockTitle -or -not $lockXex) { throw 'game.lock.toml has no title_id or [xex] sha256.' }
if ($srcTitle -ne $lockTitle) { throw "launcher\GameSource.cs checks title $srcTitle; game.lock.toml says $lockTitle." }
if ($srcXex -ne $lockXex) { throw "launcher\GameSource.cs expects default.xex $srcXex; game.lock.toml says $lockXex." }

# What the build kit's source is made of. Only tracked files ship.
$sourceFiles = 'CMakeLists.txt', 'nbajam.toml', 'nbajam_functions.toml', 'nbajam_manifest.toml',
    'patch_notes.txt', 'LICENSE', 'generated/rexglue.cmake'
$sourceDirs = 'src', 'thirdparty'
if (-not (Test-Path (Join-Path $repo 'thirdparty\dock-ui\CMakeLists.txt'))) {
    throw "thirdparty\dock-ui is empty; run 'git submodule update --init' first."
}

# A release must match a commit: the kit copies the working tree, not HEAD.
$dirty = git -C $repo status --porcelain --untracked-files=no -- @($sourceFiles + $sourceDirs +
    'launcher', 'dist', 'recomplauncher.json')
if ($dirty -and -not $AllowDirty) {
    throw "Uncommitted changes in files the release ships; commit them first:`n$($dirty -join "`n")"
}
if (-not $Version) {
    $Version = ([xml](Get-Content (Join-Path $repo 'launcher\NbaJamLauncher.csproj'))).Project.PropertyGroup.Version |
        Select-Object -First 1
}

if ($LauncherExe) {
    # The CI build, signed: check it is this version and really signed before assembling anything.
    $LauncherExe = (Resolve-Path $LauncherExe).Path
    $exeVersion = (Get-Item $LauncherExe).VersionInfo.ProductVersion -replace '\+.*$', ''
    if ($exeVersion -ne $Version) { throw "$LauncherExe is version $exeVersion, not $Version." }
    $signature = Get-AuthenticodeSignature $LauncherExe
    if ($signature.Status -ne 'Valid') { throw "$LauncherExe isn't validly signed ($($signature.Status))." }
}

if (-not $GitHubRepo) {
    $origin = git -C $repo remote get-url origin 2>$null
    if ($origin -match 'github\.com[:/]([^/]+)/([^/]+?)(\.git)?$') { $GitHubRepo = "$($Matches[1])/$($Matches[2])" }
}
if ($GitHubRepo -and $GitHubRepo -notmatch '^[A-Za-z0-9-]+/[A-Za-z0-9._-]+$') { throw "-GitHubRepo must be owner/name, not '$GitHubRepo'." }
if ($GitHubRepo) { Write-Host "GitHub repository: $GitHubRepo" }
else { Write-Warning 'No GitHub repository (-GitHubRepo or an origin remote): the launcher won''t check for updates.' }

if (Test-Path $OutDir) { Remove-Item -Recurse -Force $OutDir }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

if ($LauncherExe) {
    Write-Host "Using the signed launcher ($($signature.SignerCertificate.Subject))..."
    Copy-Item $LauncherExe (Join-Path $OutDir 'NBA Jam OFE+ Launcher.exe')
} else {
    Write-Host "Publishing the launcher (unsigned)..."
    dotnet publish (Join-Path $repo 'launcher') -c Release -r win-x64 --self-contained `
        -p:PublishSingleFile=true -p:EnableCompressionInSingleFile=true `
        -p:IncludeNativeLibrariesForSelfExtract=true -p:DebugType=none `
        -p:Version=$Version "-p:Repo=$GitHubRepo" -o $OutDir --nologo -v q
    if ($LASTEXITCODE -ne 0) { throw 'dotnet publish failed' }
}

function Copy-Tracked([string[]]$paths, [string]$destRoot) {
    # Submodules' files too (thirdparty\dock-ui). Of Dock UI only what the game compiles ships,
    # not its launcher library or tools.
    $files = @(git -C $repo ls-files --recurse-submodules -- $paths)
    if ($LASTEXITCODE -ne 0) { throw "git ls-files failed for $paths" }
    # -AllowDirty also takes new files not yet committed (but never ignored ones).
    if ($AllowDirty) {
        $files += @(git -C $repo ls-files --others --exclude-standard -- $paths)
        if ($LASTEXITCODE -ne 0) { throw "git ls-files failed for $paths" }
    }
    $files = @($files | Where-Object { $_ -notmatch '^thirdparty/dock-ui/(wpf|tools)/' } |
        Select-Object -Unique)
    foreach ($f in $files) {
        $dest = Join-Path $destRoot $f
        New-Item -ItemType Directory -Force (Split-Path $dest) | Out-Null
        Copy-Item (Join-Path $repo $f) $dest
    }
    return $files.Count
}

# --- build kit: sources -------------------------------------------------------------
$kit = Join-Path $OutDir 'buildkit'
$src = Join-Path $kit 'source'
Write-Host "Copying the port's sources..."
$count = Copy-Tracked ($sourceFiles + $sourceDirs) $src
foreach ($f in $sourceFiles) {
    if (-not (Test-Path (Join-Path $src $f))) { throw "$f is not tracked." }
}
Write-Host "  $count files"

# --- build kit: SDK, Release files only ---------------------------------------------
Write-Host "Copying the ReXGlue SDK (Release files)..."
$sdk = Join-Path $kit 'sdk'
function Test-DebugVariant([System.IO.FileInfo]$file) {
    if ($file.Name -match '-(debug|relwithdebinfo)\.cmake$') { return $true }
    if ($file.Extension -notin '.dll', '.lib', '.pdb', '.exe') { return $false }
    foreach ($suffix in 'rd', 'd') {
        if ($file.BaseName.EndsWith($suffix)) {
            $release = $file.BaseName.Substring(0, $file.BaseName.Length - $suffix.Length) + $file.Extension
            if (Test-Path (Join-Path $file.DirectoryName $release)) { return $true }
        }
    }
    return $false
}
# Header folders the game's build never includes.
$unusedHeaders = 'dxc', 'renderdoc', 'disruptorplus', 'tracy' |
    ForEach-Object { (Join-Path $SdkDir 'include' $_) + [IO.Path]::DirectorySeparatorChar }
Get-ChildItem -Recurse -File $SdkDir | Where-Object {
    $file = $_
    -not (Test-DebugVariant $file) -and $file.Extension -ne '.pdb' -and
    -not ($unusedHeaders | Where-Object { $file.FullName.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) })
} | ForEach-Object {
    $dest = Join-Path $sdk $_.FullName.Substring($SdkDir.Length + 1)
    New-Item -ItemType Directory -Force (Split-Path $dest) | Out-Null
    Copy-Item $_.FullName $dest
}
# The SDK's CMake package lists those folders as include directories and stops if they don't
# exist, so they ship empty.
foreach ($name in 'dxc', 'renderdoc', 'disruptorplus', 'tracy') {
    $dir = Join-Path $sdk "include\$name"
    New-Item -ItemType Directory -Force $dir | Out-Null
    Set-Content (Join-Path $dir 'README.txt') "Left empty on purpose: the game's build includes no headers from here."
}

# The commit lets a tester's report be traced back to the exact sources.
$commit = (git -C $repo rev-parse --short HEAD).Trim()
if ($dirty) { $commit += '-dirty' }
@{ version = $Version; commit = $commit } | ConvertTo-Json | Set-Content -Encoding utf8 (Join-Path $kit 'kit.json')

# --- player files --------------------------------------------------------------------
Copy-Item (Join-Path $repo 'dist\README.txt') $OutDir
$recomp = Get-Content (Join-Path $repo 'recomplauncher.json') -Raw | ConvertFrom-Json
$recomp.repo = $GitHubRepo
$recomp | ConvertTo-Json -Depth 20 | Set-Content -Encoding utf8 (Join-Path $OutDir 'recomplauncher.json')
Copy-Item -Recurse (Join-Path $repo 'dist\licenses') (Join-Path $OutDir 'licenses')
Copy-Item (Join-Path $repo 'LICENSE') (Join-Path $OutDir 'licenses\nbajam-ofe-plus.txt')
New-Item -ItemType Directory -Force (Join-Path $OutDir 'mods') | Out-Null
Set-Content (Join-Path $OutDir 'mods\README.txt') @'
Your mods go here: one folder per mod, holding only the game files it changes
(data\common\..., data\xenon\...) and optionally a mod.toml with its name.
Choose one in the launcher or in the game (Help and Options > Settings > MODS).
To add a published PlayStation 3 mod, use Add a mod in the launcher's Mods window
(or drop its .zip or .pkg files on the launcher); ..\README.txt (Mods) has more.
'@

# --- guard: nothing from the game, no prebuilt game, no recompiled code ------------------
$gameExtensions = '.xex', '.xexp', '.ast', '.viv', '.xpr', '.big', '.bh', '.db', '.xma', '.bik'
$forbidden = Get-ChildItem -Recurse -File $OutDir | Where-Object {
    $_.Extension -in $gameExtensions -or $_.Name -in 'nbajam.exe', 'ArcadeInfo.xml', 'default.xex'
}
if ($forbidden) { throw "Game files or a prebuilt game ended up in the release: $($forbidden.FullName -join ', ')" }
$generated = Get-ChildItem -Recurse -File $OutDir | Where-Object {
    $_.FullName -match '[\\/]generated[\\/]default[\\/]' -or $_.Name -match '^nbajam_(recomp|funcs|init|register|pch)\b'
}
if ($generated) { throw "Recompiled game code ended up in the release: $($generated[0].FullName) and others" }

$size = (Get-ChildItem -Recurse -File $OutDir | Measure-Object Length -Sum).Sum / 1MB
Write-Host ("Release {0} ({1}) assembled in {2} ({3:N0} MB)" -f $Version, $commit, $OutDir, $size)

if ($Zip) {
    $zipPath = Join-Path (Split-Path $OutDir) "nbajam-ofe-plus-$Version-windows-x64.zip"
    if (Test-Path $zipPath) { Remove-Item $zipPath }
    Compress-Archive -Path (Join-Path $OutDir '*') -DestinationPath $zipPath -CompressionLevel Optimal
    Write-Host ("Zipped to {0} ({1:N0} MB)" -f $zipPath, ((Get-Item $zipPath).Length / 1MB))
}
