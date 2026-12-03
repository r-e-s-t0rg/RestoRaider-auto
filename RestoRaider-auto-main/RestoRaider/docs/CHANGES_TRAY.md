# Change summary: system tray feature
Modified: `win/main.cpp`, `tests/test_core.cpp`, `CMakeLists.txt`,
`res/RestoRaider.rc`, `README.md`, `docs/BUILD.md`, `docs/TESTING.md`.
New: `core/rr_tray.h`, `res/RestoRaider.ico`, `res/resource.h`, `tools/make_icon.py`, `build.bat`, `docs/CHANGES_TRAY.md`.
Notes: the old "Keep running in tray when closed" checkbox was removed (closing now always goes to the tray). The
`background_mode` key is still read/written for settings-file compatibility but no longer has any effect.
