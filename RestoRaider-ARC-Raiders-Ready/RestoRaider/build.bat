@echo off
rem Builds RestoRaider.exe (Windows 10/11 x64) and copies it to .\dist\
rem Requires: Visual Studio 2019/2022 or "Build Tools for Visual Studio" with the
rem "Desktop development with C++" workload (this includes CMake). Run from a normal cmd/PowerShell.
setlocal
where cmake >nul 2>nul
if errorlevel 1 (
  echo CMake was not found on PATH.
  echo Install "Build Tools for Visual Studio" ^(Desktop development with C++, includes CMake^),
  echo then open "Developer Command Prompt for VS" and run build.bat again.
  exit /b 1
)
cmake -S . -B build -A x64 || exit /b 1
cmake --build build --config Release || exit /b 1
ctest --test-dir build -C Release --output-on-failure || exit /b 1
if not exist dist mkdir dist
copy /y build\Release\RestoRaider.exe dist\RestoRaider.exe >nul || exit /b 1
echo.
echo Done. Your executable: %cd%\dist\RestoRaider.exe
