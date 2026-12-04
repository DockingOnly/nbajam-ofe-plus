# Captures the game's window (nothing else on the screen) to numbered PNGs at half size,
# optionally launching the game first. It works while other windows cover the game.
# For things too quick to catch by hand, such as the boot movie:
#   tools\screen_capture.ps1 -Out shots -Launch -Frames 35 -IntervalMs 100
#   tools\screen_capture.ps1 -Out shots -Frames 1      # one shot of the running game
#   tools\screen_capture.ps1 -Out shots -Launch -GameArgs '--skip_intro=true'
# -FullSize keeps the window's own size (for judging sharpness at higher resolution_scale).
# Each file is named f<index>_<ms since start>ms.png.
param([Parameter(Mandatory)][string]$Out, [int]$Frames = 32, [int]$IntervalMs = 200, [switch]$Launch, [switch]$FullSize, [string]$GameArgs = '',
      [string]$Exe = (Join-Path $PSScriptRoot '..\out\build\win-amd64-release\nbajam.exe'),
      # Which running game to capture when more than one is open (another copy, a test build).
      [int]$ProcessId = 0)
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class WindowShot {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hwnd, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
'@
[WindowShot]::SetProcessDPIAware() | Out-Null
New-Item -ItemType Directory -Force $Out | Out-Null
if ($Launch) {
  $exePath = (Resolve-Path $Exe).Path
  $startArgs = @{ FilePath = $exePath; WorkingDirectory = (Split-Path $exePath); PassThru = $true }
  if ($GameArgs) { $startArgs.ArgumentList = $GameArgs }
  $proc = Start-Process @startArgs
} else {
  $proc = if ($ProcessId) { Get-Process -Id $ProcessId -ErrorAction SilentlyContinue }
          else { Get-Process nbajam -ErrorAction SilentlyContinue | Select-Object -First 1 }
  if (-not $proc) { throw "nbajam.exe isn't running (add -Launch to start it)" }
}
$sw = [Diagnostics.Stopwatch]::StartNew()
while ($proc.MainWindowHandle -eq [IntPtr]::Zero) {
  if ($proc.HasExited -or $sw.ElapsedMilliseconds -gt 10000) { throw "the game's window didn't appear" }
  Start-Sleep -Milliseconds 20
  $proc.Refresh()
}
$hwnd = $proc.MainWindowHandle
for ($i = 0; $i -lt $Frames; $i++) {
  $r = New-Object WindowShot+RECT
  [WindowShot]::GetClientRect($hwnd, [ref]$r) | Out-Null
  $w = [Math]::Max(2, $r.Right - $r.Left); $h = [Math]::Max(2, $r.Bottom - $r.Top)
  $full = New-Object System.Drawing.Bitmap $w, $h
  $g = [System.Drawing.Graphics]::FromImage($full)
  $hdc = $g.GetHdc()
  # PW_CLIENTONLY | PW_RENDERFULLCONTENT: the client area, including what the GPU drew.
  [WindowShot]::PrintWindow($hwnd, $hdc, 3) | Out-Null
  $g.ReleaseHdc($hdc)
  $div = if ($FullSize) { 1 } else { 2 }
  $half = New-Object System.Drawing.Bitmap ([int]($w / $div)), ([int]($h / $div))
  $g2 = [System.Drawing.Graphics]::FromImage($half)
  $g2.DrawImage($full, 0, 0, $half.Width, $half.Height)
  $half.Save((Join-Path $Out ('f{0:D2}_{1:D5}ms.png' -f $i, $sw.ElapsedMilliseconds)))
  $g.Dispose(); $g2.Dispose(); $full.Dispose(); $half.Dispose()
  Start-Sleep -Milliseconds $IntervalMs
}
