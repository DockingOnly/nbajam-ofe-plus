@echo off
rem Creates the Ghidra project out\ghidra\nbajam.gpr from out\default.pe and out\symbols.txt,
rem then runs full auto-analysis (expect a long run: 9.6 MB of code).
rem   tools\xex_dump\xex_dump.exe game\extracted\default.xex out\default.pe
rem   python tools\make_symbols.py
rem   tools\ghidra\make_project.cmd [ghidra install folder]
setlocal
set "GHIDRA=%~1"
if "%GHIDRA%"=="" set "GHIDRA=E:\Dev\gc-tools\ghidra\ghidra_12.1.4_PUBLIC"
for %%I in ("%~dp0..\..") do set "ROOT=%%~fI"
if not exist "%ROOT%\out\default.pe" (echo out\default.pe missing: run tools\xex_dump first & exit /b 1)
if not exist "%ROOT%\out\symbols.txt" (echo out\symbols.txt missing: run tools\make_symbols.py first & exit /b 1)
if not exist "%ROOT%\out\ghidra" mkdir "%ROOT%\out\ghidra"
call "%GHIDRA%\support\analyzeHeadless.bat" "%ROOT%\out\ghidra" nbajam ^
  -import "%ROOT%\out\default.pe" -overwrite ^
  -loader BinaryLoader -loader-baseAddr 0x82000000 ^
  -processor PowerPC:BE:64:A2ALT-32addr -cspec default ^
  -scriptPath "%ROOT%\tools\ghidra" ^
  -preScript SetupXexImage.java ^
  -preScript ImportSymbols.java "%ROOT%\out\symbols.txt" ^
  -analysisTimeoutPerFile 14400
