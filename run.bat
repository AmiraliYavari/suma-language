@echo off
rem Run: run.bat file.suma  (or drag a .suma file onto run.bat)
if "%~1"=="" (
    "%~dp0suma.exe" "%~dp0examples\hello.suma"
    "%~dp0suma.exe" "%~dp0examples\features.suma"
) else (
    "%~dp0suma.exe" "%~1"
)
pause
