# Unit 6 KWin restoration feasibility

## Test environment and isolation

The reproducible mutation experiment is retained in [`docs/experiments/unit-6-kwin-6.8.3/`](experiments/unit-6-kwin-6.8.3/). Its runner and disposable Qt fixture are in [`tests/integration/fixtures/kwin-unit6/`](../tests/integration/fixtures/kwin-unit6/README.md).

The baseline experiment ran against KWin 6.8.3 and Plasma 6.8.3, Qt 6.12.1, on Linux 7.3.6-3-cachyos. It used one 1280 × 800 virtual output, a nested KWin Wayland compositor, a private D-Bus session for each run, a private `HOME`, and private XDG runtime/config/data/cache directories. KWin ran with `QT_QPA_PLATFORM=offscreen`; fixture windows connected to its private Wayland socket. `DISPLAY` and `XAUTHORITY` were unset, and Xwayland was not started. The experiment did not connect to or mutate the working Plasma session.

The original baseline run used two disposable windows: one normal/resizable window and one fixed-size window. The follow-up run in [`docs/experiments/unit-6-kwin-6.8.3-non-movable/`](experiments/unit-6-kwin-6.8.3-non-movable/) adds a third normal Wayland toplevel matched by a private forced-position KWin rule. Both runs use the same two-phase restart/cleanup procedure: the mutation probe creates and tests disposable desktops, KWin restarts against the same isolated configuration, desktop UUID and active-desktop behavior are checked, and only the two test desktops are removed. Raw and final configuration snapshots are retained. The fixture is deliberately excluded from the default CTest suite because it mutates a disposable compositor and configuration.

## Verified observations on KWin 6.8.3

The machine-readable observations are in `phase1-mutations.jsonl` and `phase2-restart-cleanup.jsonl`; `summary.json` records the assertions and their results.

| Operation | Observed result |
|---|---|
| Desktop creation and insertion | Creating Alpha at position 1, then Beta at position 1, produced `Desktop 1`, `Beta`, `Alpha` in that order. |
| Desktop rename | The Beta desktop name changed to `KWM Unit 6 Beta Renamed`. |
| Desktop UUID persistence | All three desktop UUIDs survived a KWin process restart with the same `kwinrc` configuration. This does not establish persistence after deletion/recreation or configuration reset. |
| Active desktop across restart | Beta was active immediately before shutdown. After restart, KWin selected the first desktop (`Desktop 1`), not Beta. |
| Window desktop membership | Single-desktop, two-desktop, and all-desktop membership writes were read back as requested. All-desktop membership reported an empty specific-desktop list. |
| Geometry on an inactive desktop | The immediate readback was unchanged. After the delayed update, the position changed to `(150,160)` but the size remained `420×328` instead of `500×350`. |
| Geometry after activation | After activating the target desktop and applying geometry again, the delayed readback exactly matched `(180,190,520,360)`. The original active desktop was then restored. |
| Fractional geometry | Requested `(180.25,190.5,520.75,360.5)` read back as `(180.25,190.5,521,361)`: fractional positions were retained and dimensions rounded to integer logical pixels. |
| Out-of-work-area geometry | Requesting `(-200,-150,1800,1200)` read back as `(-200,0,1800,1200)`. The Y coordinate was clamped while X and the oversized dimensions were not. KWin clamping is therefore not a safe validation strategy. |
| Maximize modes | `none`, vertical, horizontal, and full read back as mode values `0`, `1`, `2`, and `3`. |
| Fullscreen and minimized state | Both toggles round-tripped. While fullscreen, the normal window reported `moveable=false`, `resizeable=false`, and `maximizable=false`; after exiting fullscreen those three capabilities returned to `true`. During all four maximize modes and while minimized, the same capabilities remained `true`. Minimizing a vertically maximized window retained vertical maximize mode; unminimizing restored the same mode. |
| Geometry during fullscreen | The window was fullscreen at the time of the geometry write. On leaving fullscreen, KWin restored the pre-fullscreen frame `(430,236,420,328)`; the geometry set while fullscreen did not persist. |
| Fixed-size capability | KWin reported the fixed-size fixture as `resizeable=false` and `maximizable=false`. A scripted frame-geometry write nevertheless changed its size from `320×268` to `400×328`. These capability flags do not prove that a scripted setter will reject an operation. |
| Rule-locked normal Wayland toplevel | The follow-up fixture matched a normal `QMainWindow` by exact app ID and title, with a KWin rule restricted to normal windows (`types=1`) and forced position (`positionrule=2`, `Force`). With fullscreen off, the window was not special, popup, or transient; KWin reported `moveable=false` and `moveableAcrossScreens=false`, while `resizeable=true`, `maximizable=true`, and `fullScreenable=true`. |
| Persistent non-movability after fullscreen exit | The rule-locked normal window reported `moveable=false` before fullscreen, during fullscreen, and after fullscreen was cleared. Its movement restriction therefore did not disappear with the fullscreen state. |
| Scripted move with `moveable=false` | The rule-locked window's `frameGeometry` setter moved it from `(80,80)` to `(120,80)` and delayed readback confirmed the requested rectangle. The KWin `moveable` property therefore reports an interactive-move capability, not whether a KWin script can assign frame geometry. |
| Cleanup | The test windows exited with the fixture process. KWin removed the two test desktops; `Number=1` and the baseline desktop UUID remained. KWin left per-desktop tiling sections keyed by the removed desktop UUIDs in `kwinrc`. The runner retained this raw post-KWin snapshot, then removed only those two test-specific sections from the isolated configuration. |

The complete raw post-removal configuration is `kwinrc-after-phase2`; the isolated configuration after the runner's narrowly scoped tiling-section cleanup is `kwinrc-after-final-cleanup`. No user configuration was read or modified.

The follow-up closes the normal-window/non-movable-after-fullscreen gap using a per-window forced-position rule. This is a KWin policy restriction, not an application-intrinsic Wayland hint: KWin 6.8.3's `XdgToplevelWindow::isMovable()` returns false for a requested-fullscreen window, a special window, a forced-position rule, or globally disabled interactive movement ([KWin 6.8.3 source](https://github.com/KDE/kwin/blob/v6.8.3/src/xdgshellwindow.cpp)). The public scripting API exposes `moveable` as a read-only property ([KWin Window API](https://develop.kde.org/docs/plasma/kwin/api/)). The follow-up also showed that assigning `frameGeometry` can still move a rule-locked window while `moveable=false`; the flag is therefore not a reliable prediction of script-setter acceptance. The fixed-size window likewise accepted a scripted resize while `resizeable=false`. The experiment used one output only and does not establish multi-monitor behavior.

## Consequences for implementation

Unit 6 remains a side-effect-free planner. It consumes explicit logical-to-runtime desktop mappings and never deletes or reorders existing desktops. KWin UUIDs are suitable runtime mapping keys across a KWin process restart when the same configuration is retained, but they are not profile identity and are not written into profile JSON. Active desktop selection is not restored by KWin across this restart test; the planner's temporary activation must therefore be explicitly undone within the same restore operation.

The planner activates the target desktop before geometry, verifies geometry after the write, and schedules restoration of the originally active runtime desktop. The inactive-desktop test showed that a geometry write may partially apply before activation; the active-desktop test then applied the full target. The planner must not rely on KWin's inconsistent clamping of out-of-area geometry.

Normal geometry must be applied before maximize/fullscreen state. The fullscreen test showed that a geometry write made while fullscreen is lost when fullscreen is disabled. Minimized state is applied last; a minimized window retained its maximize mode in this test.

Current runtime frame geometry retains fractional logical-pixel positions and dimensions in `QRectF`. KWin 6.8.3 retained fractional positions but rounded fractional dimensions when the scripted frame geometry was applied. The planner therefore compares fractional current geometry against integer-pixel target geometry without rounding away a difference.

The fixed-size test showed that `resizeable=false` is not proof that KWin's scripting setter cannot resize the window. The fullscreen test showed the reverse complication: KWin temporarily reports `moveable=false`, `resizeable=false`, and `maximizable=false` while fullscreen, then reports them as available again after fullscreen is cleared. Unit 6 deliberately treats the current capability snapshot as a conservative planning constraint and emits blockers when geometry is requested while those flags are false. For a fullscreen window, the blocker explicitly requires a fresh runtime inspection after exiting fullscreen; the current dry-run planner does not assume those capabilities will become available. A future executor must distinguish state-dependent flags from intrinsic limitations and verify every mutation by readback. No setter success should be inferred from a capability flag.

The official [KWin scripting reference](https://develop.kde.org/docs/plasma/kwin/api/) is API guidance; the retained experiment is the version-specific execution evidence. The optional live KWin integration test in the default suite remains read-only and must not be cited as mutation evidence.
