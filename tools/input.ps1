# Sends scripted input commands to a running nbajam.exe started with --input_inbox=true,
# and waits until they have run. One argument per command, or -File for a script:
#   tools\input.ps1 "press start" "wait 1500" "press a"
#   tools\input.ps1 -File tests\input\menu_to_match.txt
# Commands are listed in src/nbajam_input_script.h. -NoWait returns at once.
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(ValueFromRemainingArguments)][string[]]$Commands,
  [string]$File,
  [switch]$NoWait,
  [int]$TimeoutSec = 300,
  [string]$ExeFolder = (Join-Path $PSScriptRoot '..\out\build\win-amd64-release')
)
$ErrorActionPreference = 'Stop'
$folder = (Resolve-Path $ExeFolder).Path
$inbox = Join-Path $folder 'input_inbox.txt'
$status = Join-Path $folder 'input_status.txt'

$lines = @()
if ($File) { $lines += Get-Content -LiteralPath $File }
if ($Commands) { $lines += $Commands }
if (-not $lines) { throw 'No commands: pass them as arguments or with -File.' }

# The status line is "<game pid> <batches done> <idle|busy> <batches queued>" (the boot script
# counts too), or $null if no running game wrote it.
function Read-Status {
  try {
    # Share delete too, so the game can replace the file while it is open here.
    $share = [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
    $f = [IO.File]::Open($status, [IO.FileMode]::Open, [IO.FileAccess]::Read, $share)
    try { $text = (New-Object IO.StreamReader($f)).ReadToEnd() } finally { $f.Dispose() }
    $t = $text.Trim() -split ' '
    $game = Get-Process -Id ([int]$t[0]) -ErrorAction Stop
    if ($game.ProcessName -ne 'nbajam') { return $null }
    return @{ Pid = [int]$t[0]; Done = [int64]$t[1]; State = $t[2]; Queued = [int64]$t[3] }
  } catch { return $null }
}

# Wait for a running game (one just started may not have cleared the inbox and written its status
# yet), then for it to have taken any earlier batch.
$deadline = (Get-Date).AddSeconds($TimeoutSec)
while (-not ($s = Read-Status) -or (Test-Path -LiteralPath $inbox)) {
  if ((Get-Date) -gt $deadline) { throw 'No game is reading the inbox: start nbajam.exe with --input_inbox=true.' }
  Start-Sleep -Milliseconds 50
}
$game = $s.Pid

$tmp = "$inbox.tmp"
Set-Content -LiteralPath $tmp -Value $lines -Encoding ascii
Move-Item -LiteralPath $tmp -Destination $inbox -Force
if ($NoWait) { return }

# The game takes the inbox only when nothing else is queued (a boot script may still be running),
# and updates its status before it deletes the file. So once the file is gone, the queued count is
# our batch's number, and batches run in order.
$target = $null
while ($true) {
  $s = Read-Status
  if (-not $s -or $s.Pid -ne $game) { throw 'The game stopped before running the commands.' }
  if ($null -eq $target -and -not (Test-Path -LiteralPath $inbox)) {
    # Read again: the status above may be from before the game took the file.
    $s = Read-Status
    if (-not $s -or $s.Pid -ne $game) { throw 'The game stopped before running the commands.' }
    $target = $s.Queued
  }
  if ($null -ne $target -and $s.Done -ge $target) { break }
  if ((Get-Date) -gt $deadline) { throw "Timed out after $TimeoutSec s (status: $($s.Done) of $($s.Queued) batches, $($s.State))." }
  Start-Sleep -Milliseconds 20
}
