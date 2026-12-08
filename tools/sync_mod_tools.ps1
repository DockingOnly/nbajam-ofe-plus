<#
.SYNOPSIS
    Copies the mod tools, as committed here, into a checkout of the NBA Jam OFE+ Mod Tools repository.

.DESCRIPTION
    The mod tools are developed in this repository and released from
    github.com/DockingOnly/nbajam-ofe-plus-mod-tools, whose README is the mod making guide. The
    game's release doesn't ship them: the launcher's "Add a mod" downloads that repository's latest
    release into tools\ (launcher/ModTools.cs) and runs mod_import.py from it, so a tools release
    is what players' Add a mod uses from then on.

    This copies each tool as HEAD has it (never uncommitted edits) into DEST\tools and shows what
    changed there. Then, in DEST: commit, `python make_zip.py VERSION`, tag vVERSION, push, and
    `gh release create vVERSION dist\nbajam-ofe-plus-mod-tools-VERSION.zip --verify-tag`.

.EXAMPLE
    .\tools\sync_mod_tools.ps1 ..\nbajam-ofe-plus-mod-tools
#>
param([Parameter(Mandatory)][string]$Dest)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent

# Every mod tool, including everything mod_import.py imports: the launcher's "Add a mod" runs
# mod_import.py from the release this makes.
$tools = 'mod_import.py', 'ps3_pkg.py', 'bgfa.py', 'refpack.py', 'xenos_tex.py', 'tdb.py', 'attribdb.py',
    'mod_check.py', 'mod_pack.py', 'mod_player.py', 'mod_find.py'
$paths = $tools | ForEach-Object { "tools/$_" }

if (-not (Test-Path (Join-Path $Dest '.git'))) { throw "$Dest is not a checkout of the mod tools repository" }
foreach ($p in $paths) {
    if (git -C $repo status --porcelain -- $p) { Write-Warning "$p has uncommitted changes here: copying the committed one" }
}

$tar = Join-Path ([IO.Path]::GetTempPath()) "nbajam-mod-tools-$PID.tar"
try {
    # LF, as that repository keeps them, whatever this checkout's core.autocrlf is.
    git -C $repo -c core.autocrlf=false archive --format=tar -o $tar HEAD -- @paths
    if ($LASTEXITCODE) { throw 'git archive failed' }
    & "$env:SystemRoot\System32\tar.exe" -xf $tar -C $Dest   # Windows' own: Git's tar takes C: for a host
    if ($LASTEXITCODE) { throw 'tar failed' }
} finally {
    Remove-Item $tar -ErrorAction SilentlyContinue
}
Write-Host "Copied $($tools.Count) tools from $(git -C $repo rev-parse --short HEAD) into $Dest\tools"
git -C $Dest status --short -- tools
