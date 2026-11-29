@echo off
rem Decompile all of main.dol to C:\dev\castaway3ds\decomp (close the Ghidra window first: the project must not be open).
set GHIDRA=C:\dev\devtools\ghidra_12.0_PUBLIC
set OUT=C:\dev\castaway3ds\decomp
"%GHIDRA%\support\analyzeHeadless.bat" C:\dev\Ghidra LostInBlue -process main.dol -noanalysis -readOnly ^
  -scriptPath "%~dp0" -postScript DumpAll.java "%OUT%" -log "%OUT%_log.txt"
echo.
echo Finished. Output is in %OUT%
pause
