# Captures the primary screen to numbered PNGs (half size), optionally launching the game first.
# For things too quick to catch by hand, such as the boot movie:
#   tools\screen_capture.ps1 -Out shots -Launch -Frames 35 -IntervalMs 100
# Each file is named f<index>_<ms since start>ms.png.
param([Parameter(Mandatory)][string]$Out, [int]$Frames = 32, [int]$IntervalMs = 200, [switch]$Launch,
      [string]$Exe = (Join-Path $PSScriptRoot '..\out\build\win-amd64-release\nbajam.exe'))
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
New-Item -ItemType Directory -Force $Out | Out-Null
$b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
if ($Launch) {
  $exePath = (Resolve-Path $Exe).Path
  Start-Process -FilePath $exePath -WorkingDirectory (Split-Path $exePath) | Out-Null
}
$sw = [Diagnostics.Stopwatch]::StartNew()
for ($i = 0; $i -lt $Frames; $i++) {
  $full = New-Object System.Drawing.Bitmap $b.Width, $b.Height
  $g = [System.Drawing.Graphics]::FromImage($full)
  $g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
  $half = New-Object System.Drawing.Bitmap ([int]($b.Width / 2)), ([int]($b.Height / 2))
  $g2 = [System.Drawing.Graphics]::FromImage($half)
  $g2.DrawImage($full, 0, 0, $half.Width, $half.Height)
  $half.Save((Join-Path $Out ('f{0:D2}_{1:D5}ms.png' -f $i, $sw.ElapsedMilliseconds)))
  $g.Dispose(); $g2.Dispose(); $full.Dispose(); $half.Dispose()
  Start-Sleep -Milliseconds $IntervalMs
}
