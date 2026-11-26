@echo off
rem Launches the Strata launcher, building it first if needed.
setlocal
set "ROOT=%~dp0"

if not exist "%ROOT%build\bin\strata.exe" (
    call "%ROOT%build.bat"
    if errorlevel 1 exit /b 1
)

start "" "%ROOT%build\bin\strata.exe"
exit /b 0
