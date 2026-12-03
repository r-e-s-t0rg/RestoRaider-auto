# Resto Raider

Free Windows utility that automatically adjusts screen gamma and contrast based on what is on screen:
dark scene -> more boost, bright scene -> less. Offline, no account, no license, no telemetry.

**Status: source release. The core engine and tray logic are unit-tested; the Windows app (including the tray
icon) has NOT been compiled or run yet** (see `docs/TESTING.md`). Build it with `build.bat`, or with the CI workflow
(`docs/BUILD.md`).

## How it works
1. Every interval (default 1000 ms, minimum 200 ms) it reads five 32x32 pixel blocks from the primary
   monitor (4 corners + center) using `GetDC` + `BitBlt`. Read-only.
2. Each block -> median brightness (0-255). The five medians -> weighted mean
   (default weights TL 1, TR 1, Center 2, BL 1, BR 1; each 0-10).
3. Calibration maps your *dark* capture to 0 % and your *bright* capture to 100 %.
4. Gamma / Contrast / Vibrance are linearly interpolated between your Dark and Bright profiles.
5. The gamma ramp is only rewritten when values change beyond a small threshold.

## ARC Raiders-only activation

The Windows app polls the process list once per second for the ARC Raiders executable
(`PioneerGame.exe`). Auto-Brightness is automatically
enabled when the game process appears and disabled when it exits. The sampling timer is
gated by this detection, and the saved baseline gamma ramp is restored after the game closes.
The detector only reads process names; it does not open the game process, read its memory,
inject code, hook input, or interact with anti-cheat.

## Using it
* Tick **Auto-Brightness ON**. Set the two profile endpoints, then use **Capture dark / bright** in a
  dark and a bright scene (the window hides itself during the sample). **Apply** saves.
* **System tray:** the Resto Raider icon sits in the notification area. Windows decides whether it shows directly or in the
  hidden-icons popup (^); drag it out of the popup to pin it (Windows 11: Settings > Personalization > Taskbar).
  Click or double-click = open the window. Right-click = menu: Open, Enable / Disable Auto-Brightness (the one that does
  not apply is greyed), Settings (opens the window at the profile editor), Start with Windows (checked = really
  registered), Exit.
* Closing the window with X hides it to the tray (and removes its taskbar button); Auto-Brightness keeps running.
  Exit fully via the tray menu or **Exit Resto Raider**: it restores your display, removes the icon, then quits.
* Launching a second copy just brings the running one forward.
* **Start with Windows** (off by default) adds a per-user entry under `HKCU\...\Run`; no admin rights. Login starts go
  straight to the tray.
* Settings: `%APPDATA%\RestoRaider\settings.ini` (plain text, versioned). Nothing else is touched.
* Turning Auto-Brightness off or exiting restores your original gamma ramp (ICC/DisplayCAL preserved).
  After a crash, the next start restores the saved baseline.

## Limits you should know
* **Vibrance is not applied.** It needs NVIDIA/AMD vendor APIs, which this build does not include.
  The controls are shown disabled; values interpolate internally but are not sent to the GPU.
* Primary monitor only. Exclusive-fullscreen games can return black to `BitBlt`; use borderless/windowed.
* Some drivers restrict `SetDeviceGammaRamp`; if Windows rejects a ramp, the app says so in its status line.
* No anti-cheat compatibility is claimed. It uses ordinary user-mode screen reads and gamma-ramp calls,
  no hooks, injection or input; whether a given anti-cheat accepts that is unverified.
