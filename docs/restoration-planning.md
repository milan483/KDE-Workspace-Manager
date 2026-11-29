# Restoration planning

## Scope

`src/restoration/` is a KWin-independent, side-effect-free preflight and planning library. It consumes a validated V2 profile, a read-only runtime snapshot, and an explicit desktop mapping. It produces typed actions and structured diagnostics. It does not execute actions, launch applications, mutate KWin, persist runtime identifiers, or expose Restore/Switch UI.

The library depends on the Profile Engine and Qt Core only. KWin-specific inspection and D-Bus transport remain in `src/kwin/`; concrete adapters are composed in `src/runtime/`.

## Runtime snapshot

`RuntimeSnapshot` describes the current single-monitor KWin session:

- Protocol version and screen count.
- Active runtime desktop UUID and ordered runtime desktops.
- Managed normal windows and dialogs, including runtime UUID, desktop-file name, resource class, optional role, desktop membership, current frame geometry, per-window work area, maximize/fullscreen/minimized state, and relevant window capabilities.
- Desktop creation, activation, and membership capability flags.
- Count of excluded windows.

Special windows, popup windows, and windows without desktop membership are excluded. Normal/dialog windows with no stable application identity may remain in the snapshot but cannot match a profile window. They are surfaced as unidentified-window diagnostics; if any exist, the planner will not claim an unmatched application is definitely absent or emit an automatic launch action. Runtime window UUIDs are transient handles; they are never written into profile JSON or treated as application identity.

The parser validates the protocol envelope, request ID, UUID syntax (including KWin's braced UUID representation), desktop references, unique IDs, geometry dimensions, state values, and capability fields. Both the parser and planner reject snapshots that do not describe exactly one screen. Current frame geometry retains finite fractional logical-pixel positions and dimensions in a QRectF; it is not rounded when inspecting runtime state. Target rectangles and supported work areas use integer logical pixels. A missing per-window work area is represented explicitly and blocks geometry planning for that window.

## Desktop identity and mapping

Profile desktop UUIDs are stable logical identifiers. KWin desktop UUIDs are runtime identifiers. The planner accepts explicit mappings keyed by `(profile UUID, logical desktop UUID)` and never falls back to desktop names, positions, or order to guess identity.

The [Unit 6 isolated feasibility experiment](kwin-restoration-feasibility.md) verified that KWin desktop UUIDs survived a KWin process restart when the same isolated `kwinrc` configuration was retained. The same test showed that the active desktop reset to the first desktop even though a different desktop was active before shutdown. This supports using runtime UUIDs in a separate application-owned mapping store, but does not prove that an identifier survives deletion/recreation of a desktop or a reset of KWin configuration. Unit 6 therefore consumes mapping records but does not persist them. Any future persistence belongs in the application/runtime layer and must remain outside profile JSON.

Mapping behavior is conservative:

- A valid explicit mapping is used only if the runtime desktop still exists.
- A stale explicit mapping is a blocker; the planner does not silently create a replacement desktop.
- Duplicate logical mappings and multiple logical desktops mapped to one runtime desktop are blockers.
- A logical desktop with no mapping may produce a `CreateDesktop` action when the runtime reports support.
- Missing desktops are inserted relative to adjacent mapped profile desktops where possible. Existing desktops are never deleted or reordered.
- Mapped profile desktops in the wrong order are a blocker. Interleaving with unrelated desktops is reported as a warning rather than silently rearranging them.
- The planner has no delete-desktop action. Unrelated desktops are preserved.

When the profile specifies an active logical desktop, the plan retains that logical ID and its resolved/planned runtime mapping as profile metadata. Unit 6 does not switch the user's active desktop to the profile's saved active desktop; workspace switching is explicitly out of scope. Any temporary activation needed for window geometry/state operations is followed by restoration of the originally active runtime desktop, as required by the KWin feasibility contract. The plan records both the profile's active desktop reference and the original/final runtime active desktop.

## Window matching

The matcher uses only the profile's declared identity kind and value:

1. `desktopFileName` when the profile declares a desktop-file identity.
2. `resourceClass` when the profile declares a resource-class identity.
3. An optional profile role is an exact additional discriminator.

Titles, PIDs, executable guesses, and KWin runtime UUIDs are not matching fallbacks.

Matching is one-to-one. The matcher builds candidate edges and evaluates maximum bipartite matchings. A connected candidate component is accepted only when its maximum matching is unique. If multiple equally valid assignments exist, every expected window in that component is reported ambiguous and no candidate is moved. Expected windows without a unique candidate remain unmatched.

An application is planned for launch only when none of its expected windows has a runtime match or candidate and a launch specification is present. Missing launch specifications are blockers. Partial matches never trigger a relaunch, avoiding duplicate application instances. Ambiguous candidates also block launch rather than risking duplicates. A launch action does not invent runtime window handles or placement actions for windows that do not exist yet; the executor must launch, wait, inspect again, and create a new plan before moving those windows.

## Geometry and state planning

Normalized V2 geometry is converted against each matched runtime window's current work area. The planner rounds normalized left/top/right/bottom edges to integer logical-pixel boundaries using half-away-from-zero rounding, then derives width and height from the rounded edges. This keeps the resulting rectangle within the work area without silently clamping an invalid profile rectangle.

A geometry action is omitted and a blocker is emitted when the work area is unavailable, conversion cannot produce a positive rectangle, or the requested move/resize exceeds the window's reported capabilities. When the current window is maximized, fullscreen, or minimized, the planner treats its current frame as non-normal and plans a state normalization before geometry:

1. Prepare the requested desktop membership (when it can be resolved safely).
2. Activate the target desktop when it is not active.
3. Unminimize if needed.
4. Exit fullscreen if needed.
5. Clear maximize mode if needed.
6. Apply geometry.
7. Read back and verify the requested normal rectangle.
8. Apply the requested maximize mode (`none`, vertical, horizontal, or full).
9. Apply fullscreen.
10. Apply minimized state last.

The target desktop is chosen deterministically from the profile window's specific desktop membership in profile order. For all-desktop windows, the currently planned active desktop is used. If desktop membership cannot be resolved or changed safely, state and geometry actions for that window are skipped with a blocker.

The [retained KWin 6.8.3 mutation evidence](kwin-restoration-feasibility.md), including the [rule-locked normal-window follow-up](experiments/unit-6-kwin-6.8.3-non-movable/), shows that a geometry write on an inactive desktop initially left the frame unchanged and later changed the position without changing the size. After activating the target desktop, a second write applied the complete rectangle. The planner therefore places target-desktop activation before geometry and schedules restoration of the originally active runtime desktop after all window operations. Runtime readback and failure recovery belong to a future executor; Unit 6 only describes the intended ordered actions. The same experiment showed that KWin retained fractional positions but rounded fractional dimensions, inconsistently clamped out-of-area geometry, and discarded geometry set while fullscreen when fullscreen was exited.

Window capability flags (`moveable`, `resizeable`, `maximizable`, `fullScreenable`, and desktop-membership changeability) are treated as conservative planning constraints, not proof that a setter will succeed or fail. In the isolated KWin 6.8.3 experiments, a fixed-size window reported `resizeable=false` and `maximizable=false` but a scripted frame-geometry write still changed its size. A fullscreen window temporarily reported `moveable=false`, `resizeable=false`, and `maximizable=false`; those flags returned to true after fullscreen was cleared. A normal Wayland toplevel matched by a forced-position KWin rule continued to report `moveable=false` after fullscreen exit, but its scripted frame-geometry setter still moved it. Unit 6 therefore blocks geometry conservatively when the current snapshot reports an incompatible capability; diagnostics describe KWin's reported state rather than claiming that the script setter must fail. For a fullscreen window, the diagnostic requires a fresh runtime inspection after exiting fullscreen; a persistent forced-position rule remains a blocker while reported. A future executor must distinguish state-dependent flags from persistent policy restrictions and verify every mutation by readback. Desktop creation, activation and membership availability are API-presence indicators; execution must verify real outcomes. The planner never clamps oversized or off-work-area geometry to fit.

## Action and diagnostic model

`RestorationPlan` contains:

- The profile UUID, all resolved/planned logical-to-runtime desktop mappings, the profile's active logical desktop reference (when present), and the original/final runtime active desktop IDs.
- Ordered `WindowMatchDecision` records for every expected window, including matched, missing, or ambiguous status and candidate runtime IDs.
- Ordered `PlanAction` values for desktop creation, application launch requests, explicit existing-window reuse, desktop membership assignment, activation, geometry and readback verification, maximize/fullscreen/minimized state, and restoration of the originally active runtime desktop.
- `PlanDiagnostic` values with severity (`info`, `warning`, `blocker`), typed code, message, entity IDs, and optional candidate runtime-window IDs.

`ReuseExistingWindow` is an explicit informational action that records the one-to-one runtime handle selected for an existing profile window; it does not mutate KWin. A plan with blockers remains inspectable, but is not a safe candidate for automatic execution. No action in this model is executed by the planner.

## Tests

`kwm_restoration_planner_tests` covers profile/runtime validation, exact identity and role matching, ambiguous one-to-one assignments, missing/partial applications, launch planning, stale/duplicate/colliding desktop mappings, desktop order and insertion, specific/multiple/all-desktop membership, inactive-desktop activation ordering, geometry conversion and capability constraints, maximize modes, fullscreen/minimized ordering, and deterministic side-effect-free output.

`kwm_kwin_runtime_snapshot_parser_tests` covers protocol and request validation, braced/unbraced UUIDs, desktop/window identity, membership, geometry, state, capabilities, multi-monitor rejection, and remote errors. The optional live KWin integration test exercises both capture and read-only runtime inspection against the active session. The separately invoked [isolated KWin mutation fixture](../tests/integration/fixtures/kwin-unit6/README.md) is not part of default CTest; its version-pinned raw results and cleanup snapshots are retained under `docs/experiments/unit-6-kwin-6.8.3/`.
