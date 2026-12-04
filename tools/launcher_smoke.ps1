<#
.SYNOPSIS
    Drives the launcher's window the way a player would, through UI Automation (no mouse or
    keyboard is taken over): opens it with a game copy, clicks Build game, waits for the build,
    picks a mod and back in the Mods dialog, then clicks TIP OFF and checks that nbajam.exe starts.

.DESCRIPTION
    Run it on a release folder (tools/make_release.ps1 writes out\release; copy it first, since
    this builds into it). Without -Game it opens an already-built folder on its Play screen.
    With -Mod, a mod of that name is made in the folder's mods\ for the picker to show (a folder
    with only a mod.toml, so the game plays as the base game); it is removed afterwards.

    Any error the launcher logs (logs\launcher-error.log, which it also shows in a message box)
    fails the test.

.EXAMPLE
    pwsh tools/launcher_smoke.ps1 -Release out\uitest -Game <package or folder>

.EXAMPLE
    pwsh tools/launcher_smoke.ps1 -Release out\uitest
#>
param(
    [Parameter(Mandatory)] [string]$Release,
    [string]$Game,
    [string]$Mod = 'smoketest',
    [int]$BuildTimeoutMinutes = 45
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$A = [System.Windows.Automation.AutomationElement]
$Release = (Resolve-Path $Release).Path
$exe = Join-Path $Release 'NBA Jam OFE+ Launcher.exe'
if (-not (Test-Path $exe)) { throw "$exe is missing" }

function Step([string]$text) { Write-Host ("[{0:HH:mm:ss}] {1}" -f (Get-Date), $text) }

function Find-Button($window, [string]$name) {
    $cond = New-Object System.Windows.Automation.AndCondition(
        (New-Object System.Windows.Automation.PropertyCondition($A::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)),
        (New-Object System.Windows.Automation.PropertyCondition($A::NameProperty, $name)))
    $window.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $cond)
}

# Waits until a button with that name is on screen (and enabled), then returns it.
function Wait-Button($window, [string]$name, [int]$seconds) {
    $deadline = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $deadline) {
        $b = Find-Button $window $name
        if ($b -and -not $b.Current.IsOffscreen -and $b.Current.IsEnabled) { return $b }
        Start-Sleep -Milliseconds 500
    }
    throw "No enabled '$name' button after $seconds s. Buttons: $(Get-ButtonNames $window)"
}

function Get-ButtonNames($window) {
    $all = $window.FindAll([System.Windows.Automation.TreeScope]::Descendants,
        (New-Object System.Windows.Automation.PropertyCondition($A::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)))
    ($all | ForEach-Object {
        "'$($_.Current.Name)'" + $(if ($_.Current.IsOffscreen) { ' (off)' } elseif (-not $_.Current.IsEnabled) { ' (disabled)' } else { '' })
    }) -join ', '
}

function Click($button) {
    $button.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
}

function Get-ModSetting {
    $toml = Join-Path $Release 'nbajam.toml'
    if (-not (Test-Path $toml)) { return $null }
    $line = Get-Content $toml | Where-Object { $_ -match '^\s*mod\s*=' } | Select-Object -Last 1
    if ($line) { return ($line -replace '^\s*mod\s*=\s*"?([^"]*)"?.*$', '$1') }
    return $null
}

# Invoke returns before the launcher has handled the click, so give the setting a moment.
function Wait-ModSetting([string]$expected) {
    for ($i = 0; $i -lt 30; $i++) {
        $v = Get-ModSetting
        if ($v -eq $expected) { return $v }
        Start-Sleep -Milliseconds 100
    }
    return Get-ModSetting
}

$errorLog = Join-Path $Release 'logs\launcher-error.log'
Remove-Item $errorLog -ErrorAction SilentlyContinue
function Assert-NoLauncherError {
    if (Test-Path $errorLog) { throw "The launcher logged an error: $(Get-Content $errorLog -TotalCount 1)" }
}

# Start from the base game (a failed run can leave the test mod chosen).
$toml = Join-Path $Release 'nbajam.toml'
if (Test-Path $toml) {
    $lines = Get-Content $toml | Where-Object { $_ -notmatch '^\s*mod\s*=' }
    Set-Content $toml (@($lines) + 'mod = ""')
}

if ($Mod) {
    $modDir = Join-Path $Release "mods\$Mod"
    New-Item -ItemType Directory -Force $modDir | Out-Null
    Set-Content (Join-Path $modDir 'mod.toml') "name = `"Smoke Test Mod`"`nauthor = `"launcher_smoke.ps1`""
}

if ($Game) {
    Step "Opening the launcher with $Game"
    $proc = Start-Process $exe -ArgumentList "`"$Game`"" -WorkingDirectory $Release -PassThru
} else {
    Step 'Opening the launcher'
    $proc = Start-Process $exe -WorkingDirectory $Release -PassThru
}
$window = $null
for ($i = 0; $i -lt 60 -and -not $window; $i++) {
    Start-Sleep -Milliseconds 500
    $proc.Refresh()
    if ($proc.MainWindowHandle -ne 0) { $window = $A::FromHandle($proc.MainWindowHandle) }
}
if (-not $window) { throw 'The launcher window did not open' }

$result = 'FAILED'
try {
    Start-Sleep -Seconds 1
    Assert-NoLauncherError
    if ($Game) {
        Step 'Waiting for the copy to be checked'
        $build = Wait-Button $window 'Build game' 120
        Step 'Clicking Build game'
        Click $build
        $started = Get-Date
        Step "Building (up to $BuildTimeoutMinutes min)"
        $deadline = $started.AddMinutes($BuildTimeoutMinutes)
        $play = $null
        while ((Get-Date) -lt $deadline -and -not $play) {
            $p = Find-Button $window 'Play'
            if ($p -and -not $p.Current.IsOffscreen) { $play = $p; break }
            $retry = Find-Button $window 'Try again'
            if ($retry -and -not $retry.Current.IsOffscreen) {
                throw "The build stopped; see $Release\logs\build.log"
            }
            Assert-NoLauncherError
            Start-Sleep -Seconds 2
        }
        if (-not $play) { throw "The build didn't finish within $BuildTimeoutMinutes min" }
        Step ("Built in {0:mm\:ss}" -f ((Get-Date) - $started))
    } else {
        Wait-Button $window 'Play' 20 | Out-Null
        Step 'The launcher opened on its Play screen'
    }
    Start-Sleep -Seconds 1
    Assert-NoLauncherError

    if ($Mod) {
        Step 'Opening the Mods dialog'
        Click (Wait-Button $window 'Choose mod' 20)
        Click (Wait-Button $window 'Smoke Test Mod' 10)
        $chosen = Wait-ModSetting $Mod
        if ($chosen -ne $Mod) { throw "Choosing the mod wrote mod = '$chosen', not '$Mod'" }
        Step "Chose the mod: nbajam.toml has mod = `"$chosen`""
        Click (Wait-Button $window 'Base game' 10)
        $chosen = Wait-ModSetting ''
        if ($chosen -ne '') {
            $names = $window.FindAll([System.Windows.Automation.TreeScope]::Descendants,
                (New-Object System.Windows.Automation.PropertyCondition($A::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button))) |
                ForEach-Object { "'$($_.Current.Name)'" + $(if ($_.Current.IsOffscreen) { ' (off screen)' } else { '' }) }
            throw "Choosing the base game left mod = '$chosen'. Buttons: $($names -join ', ')"
        }
        Step 'Back to the base game: mod = ""'
        Click (Wait-Button $window 'Mods done' 10)
        Assert-NoLauncherError
    }

    $before = @(Get-Process nbajam -ErrorAction SilentlyContinue | ForEach-Object Id)
    Step 'Clicking TIP OFF'
    Click (Wait-Button $window 'Play' 20)
    # (Not $game: PowerShell names ignore case, so that would be the -Game parameter.)
    $gameProc = $null
    for ($i = 0; $i -lt 30 -and -not $gameProc; $i++) {
        Start-Sleep -Milliseconds 500
        $gameProc = Get-Process nbajam -ErrorAction SilentlyContinue | Where-Object {
            $_.Id -notin $before -and $_.Path -eq (Join-Path $Release 'nbajam.exe') } | Select-Object -First 1
    }
    if (-not $gameProc) { throw 'nbajam.exe did not start' }
    Step "nbajam.exe started (pid $($gameProc.Id)); letting it run 15 s"
    Start-Sleep -Seconds 15
    $gameProc.Refresh()
    if ($gameProc.HasExited) { throw "nbajam.exe exited on its own (code $($gameProc.ExitCode))" }
    Stop-Process -Id $gameProc.Id -Force
    Assert-NoLauncherError
    $result = 'PASSED'
}
finally {
    if ($Mod) { Remove-Item -Recurse -Force (Join-Path $Release "mods\$Mod") -ErrorAction SilentlyContinue }
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue }
    Step "Launcher smoke test $result"
}
