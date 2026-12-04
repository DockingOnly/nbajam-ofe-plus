# Plays one scripted 75-second JAM NOW match (tests\input\bench_match.txt) and prints the
# [perf] lines logged during play, plus how many CPU cores the game kept busy over it.
#   tools\bench.ps1 -Name base3x -Flags "--resolution_scale=3"
#   tools\bench.ps1 -Name o3 -Exe out\build\win-amd64-o3\nbajam.exe
#   tools\bench.ps1 -Name base -Shots     also captures the window every 10 s of play
# The log goes to out\bench\<Name>.log (screenshots to out\bench\shots_<Name>\). Keep the window
# visible and the PC otherwise idle: the numbers are only good for comparing runs on one PC.
param([Parameter(Mandatory)][string]$Name, [string]$Flags = "",
      [string]$Exe = (Join-Path $PSScriptRoot '..\out\build\win-amd64-release\nbajam.exe'),
      [string]$Script = (Join-Path $PSScriptRoot '..\tests\input\bench_match.txt'),
      [switch]$Shots)
$Exe = (Resolve-Path $Exe).Path
$Script = (Resolve-Path $Script).Path
$dir = Join-Path $PSScriptRoot '..\out\bench'
New-Item -ItemType Directory -Force $dir | Out-Null
$dir = (Resolve-Path $dir).Path
$log = Join-Path $dir "$Name.log"
Remove-Item $log -ErrorAction SilentlyContinue

$gameArgs = @("--input_script=$Script", "--log_file=$log", "--log_flush_interval=1") +
            ($Flags -split ' ' | Where-Object { $_ })
$p = Start-Process -FilePath $Exe -ArgumentList $gameArgs -WorkingDirectory (Split-Path $Exe) -PassThru
$cpu0 = $null; $cpu1 = $null; $capture = $null
$deadline = (Get-Date).AddMinutes(4)
while ((Get-Date) -lt $deadline -and -not $p.HasExited) {
  Start-Sleep -Milliseconds 250
  if (-not (Test-Path $log)) { continue }
  $text = Get-Content $log -Raw -ErrorAction SilentlyContinue
  if (-not $cpu0 -and $text -match 'bench: play') {
    $p.Refresh(); $cpu0 = $p.TotalProcessorTime; $t0 = Get-Date
    if ($Shots) {
      $capture = Start-Job -ScriptBlock { param($c, $o, $id) & $c -Out $o -Frames 8 -IntervalMs 10000 -ProcessId $id } `
        -ArgumentList (Join-Path $PSScriptRoot 'screen_capture.ps1'), (Join-Path $dir "shots_$Name"), $p.Id
    }
  }
  if ($cpu0 -and $text -match 'bench: done') { $p.Refresh(); $cpu1 = $p.TotalProcessorTime; $t1 = Get-Date; break }
}
$memMB = [math]::Round($p.PrivateMemorySize64 / 1MB)
if ($capture) { Wait-Job $capture | Out-Null; Remove-Job $capture }
if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
if (-not $cpu1) { "[$Name] the match didn't reach 'bench: done' (game exited: $($p.HasExited)); see $log"; exit 1 }
Start-Sleep -Seconds 1

$in = $false
$perf = foreach ($l in Get-Content $log) {
  if ($l -match 'bench: play') { $in = $true; continue }
  if ($l -match 'bench: done') { break }
  if ($in -and $l -match '\[perf\] (.*)') { $Matches[1] }
}
$secs = ($t1 - $t0).TotalSeconds
"[$Name] $Flags"
"  CPU: {0:N2} cores busy on average over {1:N0} s of play; private memory {2} MB" -f `
  (($cpu1 - $cpu0).TotalSeconds / $secs), $secs, $memMB
$perf | ForEach-Object { "  $_" }
