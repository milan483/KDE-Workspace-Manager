# Isolated KWin Unit 6 feasibility fixture

This is an explicitly invoked mutation test, not part of the default CTest suite.

Run it from a host with KWin 6.8.3, Qt 6.8+, CMake, `dbus-run-session`, `qdbus6`, and the Qt 6 Widgets/DBus development packages:

```bash
tests/integration/fixtures/kwin-unit6/run-isolated.sh
```

The runner builds a disposable Qt window/recorder and performs two KWin runs:

1. Starts a nested KWin Wayland compositor with one 1280×800 virtual output, a private D-Bus session, a private `HOME` and private XDG runtime/config/data/cache directories. `DISPLAY` and `XAUTHORITY` are unset; KWin uses the offscreen Qt platform and no Xwayland. Three test-only Wayland windows are created. The third is a normal toplevel matched by the private kwinrulesrc forced-position rule in this fixture; it remains non-movable after fullscreen is cleared. The KWin script tests desktop creation, insertion order, rename, window desktop membership, geometry, maximize/fullscreen/minimized state, fixed-size behavior, the rule-locked normal window, and restoration of the original active desktop. It then selects a test desktop immediately before shutdown.
2. Restarts KWin against the same isolated configuration. The script compares desktop UUIDs, records the active desktop selected after restart, and removes only the two uniquely named test desktops. The runner retains KWin's raw `kwinrc` after that removal, then removes only stale per-desktop tiling sections whose keys contain those two test UUIDs from the disposable config. The baseline desktop and its tiling data are retained.

The private kwinrulesrc matches only the fixture application ID and the third window's exact title, and restricts the rule to normal windows (types=1). It forces the initial position (positionrule=2, Force), which makes KWin report moveable=false and moveableAcrossScreens=false without making the window fullscreen or special. The working Plasma session is not used as the mutation target. The test does not connect to its D-Bus session, display server, runtime directory, or configuration. The temporary test `HOME` and XDG directories are removed after a successful run. On failure, the temporary directory is retained and its path is printed for diagnosis.

Evidence is written to `docs/experiments/unit-6-kwin-6.8.3/` by default. The rule-locked normal-window follow-up was retained separately under `docs/experiments/unit-6-kwin-6.8.3-non-movable/`. Retained configure/build logs and the final cleaned config have trailing whitespace normalized; JSONL mutation observations and raw post-KWin config snapshots remain unchanged. It includes raw JSONL observations, the KWin configuration before and after cleanup, version/isolation metadata, build logs, and a machine-readable summary. An alternate evidence directory can be supplied as the first argument.

The runner intentionally pins the evidence run to KWin 6.8.3. Re-run it on another KWin version into a separately named evidence directory rather than overwriting or generalizing this result.
