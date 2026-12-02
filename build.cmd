@echo off
rem Configures and builds nbajam.exe with Visual Studio's clang.
rem   build.cmd [preset] [jobs]     preset defaults to win-amd64-release
rem Needs the ReXGlue SDK installed (cmake --build ... --target install in rexglue-sdk).
setlocal
set "PRESET=%~1"
if "%PRESET%"=="" set "PRESET=win-amd64-release"
set "JOBS=%~2"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=%VS%\VC\Tools\Llvm\x64\bin;%PATH%"
cd /d "%~dp0"
cmake --preset %PRESET% || exit /b 1
if "%JOBS%"=="" (
  cmake --build --preset %PRESET%
) else (
  cmake --build --preset %PRESET% -j %JOBS%
)
