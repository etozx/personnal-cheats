@echo off
setlocal

rem Project path contains a space, which GCC cannot pass to ld unquoted, so the
rem toolchain lives in a space-free folder. Change MINGW if you move it.
set "ROOT=%~dp0"
set "MINGW=C:\Users\DavidSharp\vesper-tools\mingw64"
set "PATH=%MINGW%\bin;%PATH%"

set "CMAKE=%ROOT%.tools\cmake-4.5.1-windows-x86_64\bin\cmake.exe"
set "NINJA=%ROOT%.tools\ninja\ninja.exe"

"%CMAKE%" -S "%ROOT%." -B "%ROOT%build" -G Ninja -DCMAKE_BUILD_TYPE=Release ^
    -DCMAKE_C_COMPILER="%MINGW%\bin\gcc.exe" ^
    -DCMAKE_CXX_COMPILER="%MINGW%\bin\g++.exe"
if errorlevel 1 goto :fail

"%NINJA%" -C "%ROOT%build"
if errorlevel 1 goto :fail

echo.
echo Built:
echo   %ROOT%build\bin\strata.exe
echo   %ROOT%build\bin\vesper-injector.exe
echo   %ROOT%build\bin\vesper-client.dll
exit /b 0

:fail
echo.
echo Build failed.
exit /b 1
