@echo off
rem Builds tools\xex_dump\xex_dump.exe against the installed ReXGlue SDK.
rem   tools\xex_dump\build.cmd [path to rexglue-sdk install]
setlocal
set "SDK=%~1"
if "%SDK%"=="" set "SDK=E:\Dev\rexglue-sdk\out\install\win-amd64"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
"%VS%\VC\Tools\Llvm\x64\bin\clang-cl.exe" /nologo /O2 /std:c++20 /EHsc xex_dump.cpp /Fe:xex_dump.exe /link "%SDK%\lib\rexruntime.lib" || exit /b 1
copy /y "%SDK%\bin\rexruntime.dll" . >nul
del /q xex_dump.obj 2>nul
echo built %~dp0xex_dump.exe
