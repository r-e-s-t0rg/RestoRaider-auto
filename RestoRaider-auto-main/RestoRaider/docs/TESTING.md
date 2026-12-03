# Testing

## Automated - core engine (RUN, passing)
`tests/test_core.cpp`, built with g++ 13.3 `-Wall -Wextra -Wpedantic`, Ubuntu (Linux).
Result: **27 tests, 1945 checks, 0 failed** (22 engine tests + 5 tray-logic tests). Mutation check: 6 deliberate bugs (wrong median rank, ignored
center weight, disabled update suppression, swapped interpolation, region size 31, min interval 100) were
each detected.

Covered: five 32x32 regions inside the screen at 5 resolutions; median (outlier robustness, not the mean,
stride handling, channel order); weighted brightness incl. every weight 0-10, clamping, all-zero;
normalization and calibration; gamma/contrast/vibrance interpolation; dark/bright selection end-to-end;
update suppression and retry-on-failure; smoothing convergence; gamma-ramp math (neutral == baseline,
monotonic); interval bounds and defaults; config round-trip, missing, corrupt, partially invalid,
newer-version, import/export, locale independence.

Tray logic covered (`core/rr_tray.h`): menu enable/disable/checked state for every app state, tooltip text and
length limit, quoted startup command line, `--minimized` argument parsing, close-hides-only-if-icon-exists.

These are simulated/unit tests on synthetic pixel data. They do not touch a real screen or GPU.

## Static check of the Windows code (limited)
`win/main.cpp` was syntax/semantics-checked with `g++ -fsyntax-only` against **hand-written stubs** of the Win32
declarations. That catches typos and wrong names (it found one questionable `_vsnwprintf_s` call, now fixed) but
cannot prove that real Windows signatures, linking, resources or runtime behavior are correct. The icon file was
validated structurally (all 9 frames decode; viewed at 16-256 px); it has not been loaded by Windows.

## NOT run (no Windows here) - must be done on Windows
The Windows app (`win/main.cpp`) has **never been compiled or executed**. Expect to fix compile errors on
first build. Manual checklist (record results before release):
- [ ] Builds on Windows (CI) with no warnings at /W4
- [ ] Launches; **custom icon (not the generic one) appears in the notification area** and in the title bar / .exe in Explorer
- [ ] Icon is in the hidden-icons popup (^) when Windows puts it there; can be dragged out and back
- [ ] Single click and double click on the icon open/restore the window (also when minimized)
- [ ] Right-click menu shows Open / Enable / Disable / Settings / Start with Windows / Exit; Enable/Disable greying and
      the Start-with-Windows check match reality after each toggle (also toggled from the main window)
- [ ] X hides to tray, no taskbar button, Auto-Brightness keeps adjusting while hidden; tooltip shows ON/OFF
- [ ] Exit: display restored, icon disappears at once (no ghost), process gone in Task Manager
- [ ] Second launch brings the first window forward; no second tray icon or process
- [ ] Restart explorer.exe (Task Manager): icon comes back, exactly one
- [ ] Start with Windows: ON creates HKCU Run value with quoted path + --minimized; reboot starts straight to tray; OFF removes it; default OFF on fresh install
- [ ] Launch with --minimized while Explorer is not ready: icon appears once it is (retry), otherwise window shows after ~60 s
- [ ] Single instance guard works
- [ ] Real capture returns plausible values on bright vs. dark content
- [ ] Gamma ramp changes visibly; interpolates as scene changes; no flicker at 200 ms
- [ ] GPU/ramp writes only on change (e.g. log or API monitor)
- [ ] Display restored on: disable, tray Exit, Exit button, sign-out; after `taskkill /f` next launch heals
- [ ] Alt+Tab / Win+Tab, window focus unaffected; no focus steal when hidden/tray; tray menu behavior
- [ ] Borderless and windowed games; exclusive fullscreen (expected black capture, see README)
- [ ] Resolution/monitor change; multi-monitor (primary only)
- [ ] Settings persist across restart; corrupt `settings.ini` recovery
- [ ] Start with Windows toggle writes/removes the HKCU Run value
- [ ] Idle CPU, memory, startup time measured (no figures exist yet)
- [ ] Vibrance: not implemented
