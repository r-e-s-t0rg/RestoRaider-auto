# Build

## Easiest: build.bat (Windows 10/11 x64)
Install *Build Tools for Visual Studio* (workload **Desktop development with C++**, includes CMake), then in the project folder run
`build.bat`. It builds, runs the unit tests and leaves the executable at **`dist\RestoRaider.exe`**.
The icon is embedded in the .exe (no separate files needed).

## CI

Push to GitHub; `.github/workflows/build.yml` builds on `windows-latest` (MSVC, x64, static CRT),
runs the tests, and uploads `RestoRaider-win-x64` containing `RestoRaider.exe`.

## Local, Windows (Visual Studio 2019+ or Build Tools, CMake 3.16+)
    cmake -S . -B build -A x64
    cmake --build build --config Release
    ctest --test-dir build -C Release --output-on-failure
Output: `build\Release\RestoRaider.exe`.

## Core tests only, any OS (g++/clang, C++17)
    g++ -std=c++17 -O2 -Wall -Wextra -o test_core tests/test_core.cpp && ./test_core

MinGW is not covered: `win/main.cpp` uses MSVC secure CRT helpers (`_wdupenv_s`, `_vsnwprintf_s`, `wcscpy_s`).

## Regenerating the icon (optional)
`python tools/make_icon.py` (needs Pillow) rewrites `res/RestoRaider.ico`.

## Windows SmartScreen
The .exe is unsigned, so Windows may show "Windows protected your PC" on first run (More info > Run anyway).
