# Design

**Technology:** C++17 with raw Win32 (no frameworks, no runtime installs). Chosen for native GDI/gamma
access, tiny idle footprint, and a single static `.exe`. The engine (`core/`) has no OS dependencies,
so it is unit-tested off-Windows; `win/main.cpp` is a thin shell around it.

| Module (spec name) | Where |
|---|---|
| RegionSampler / BrightnessAnalyzer | `core/rr_core.h` (`computeRegions`, `regionMedianBGRA`, `weightedBrightness`) |
| ProfileInterpolator, update gating | `core/rr_core.h` (`interpolate`), `core/rr_engine.h` (`Engine`) |
| ConfigurationManager | `core/rr_engine.h` (`Settings`, `sanitize`, `loadSettings`, `saveSettings`) |
| ScreenCapture | `win/main.cpp` `Capture` (one reused 32x32 DIB; no per-tick allocation) |
| DisplayController | `win/main.cpp` `Display` + `rr::buildRamp` |
| BackgroundController / UI | `win/main.cpp` (tray, `SetTimer`, no hooks, no overlays) |

Performance design: timer-driven (`WM_TIMER`), no busy loop; histogram median on the stack; UI text only
updated when changed and only while the window is visible; GPU only touched when values change.

## Taken from the BrightRaider docs (documented behavior)
5 zones (4 corners + center), 32x32, median per zone, weights 0-10 with defaults 1/1/2/1/1, dark cal -> 0 %,
bright cal -> 100 %, linear interpolation of gamma/contrast/vibrance, 1000 ms default / 200 ms minimum,
no smoothing curve (direct), GPU written only on change, read-only `GetDC`+`BitBlt` capture.

## My choices (NOT documented by the reference; behavior will differ from BrightRaider here)
* Corner inset: 5 % of screen width/height from each edge.
* Pixel brightness = Rec.601 luma. Even-count median = lower middle value.
* Gamma/contrast math: `y = x^(1/gamma)`, `y = (y-0.5)*contrast+0.5`, then looked up in the saved baseline ramp.
* Valid ranges: gamma 0.5-3.0, contrast 0.5-1.5, vibrance 0-100 (50 neutral), interval 200-10000 ms.
* Default profile values and calibration values (20 / 180) are placeholders.
* Change thresholds: gamma 0.005, contrast 0.005, vibrance 0.5. Optional smoothing (default off = direct).
* Not implemented from the reference: foreground-game-only operation, debug overlay, hotkeys, per-profile ranges.
* Exact numeric parity with BrightRaider is therefore **not** claimed; only the documented behavior is matched.
