# KWin integration

## Status and boundary

The repository contains a working KWin capture backend connected to user-confirmed Save and Update workflows through `WorkspaceService`, plus a separate read-only runtime-inspection operation used by the Unit 6 planner. The Workspaces page also exposes profile preview and CRUD operations. Application launching, restoration action execution, and workspace switching are not implemented; the UI does not expose nonfunctional Restore or Switch controls.

The integration is isolated from the Profile Engine:

- `src/kwin/` contains the C++ D-Bus bridge service, request queue, script controller, shared capture/runtime-inspection client, and both snapshot parsers.
- `src/workspaces/` contains the application-level service and QML profile-list model. It coordinates capture and Profile Engine operations without owning KWin or D-Bus transport.
- `kwin-script/` contains the KPackage metadata and JavaScript adapter loaded by KWin.
- `src/profiles/` remains Qt Core-only and has no KWin or D-Bus dependency.

## Runtime protocol

The bridge uses session D-Bus:

| Item | Value |
|---|---|
| Service | `org.kde.kdeworkspacemanager.KWinBridge` |
| Object path | `/org/kde/kdeworkspacemanager/KWinBridge` |
| Interface | `org.kde.kdeworkspacemanager.KWinBridge1` |
| Protocol version | `1` |

The C++ request queue exposes two methods to the KWin script:

- `takeNextRequest()` returns an empty string when the queue is empty. An active request is returned repeatedly until it is completed, so a transient script/D-Bus interruption does not silently lose a read-only capture request.
- `completeRequest(requestId, responseJson)` acknowledges the active request and delivers its response to the C++ capture client. A mismatched request ID is rejected. The shared C++ client allows one outstanding request (capture or inspection) at a time and cancels it after 15 seconds if KWin does not respond or the script stops.

Requests contain `protocol_version`, `request_id`, and `operation`. Protocol version 1 supports `capture` and `inspect`. The capture response contract is unchanged. The `inspect` operation returns live runtime state and capability data without changing windows or desktops. The KWin script polls asynchronously through `callDBus()`; it does not execute shell commands or accept arbitrary method names from the request. The C++ script controller loads and runs the script through KWin's `/Scripting` D-Bus interface and unloads it when stopped. A stale copy of the same plugin is unloaded before a new controller instance starts, preventing duplicate pollers after an application restart.

## Runtime inspection

The `inspect` operation returns a `RuntimeSnapshot` for the current KWin session. It includes the active desktop, ordered runtime desktop UUIDs/names, screen count, excluded-window count, desktop creation/activation/membership capabilities, and managed normal windows/dialogs. Each window includes its runtime UUID, desktop-file name, resource class, optional role, desktop memberships or all-desktop flag, frame geometry (including fractional coordinates), per-window `KWin.MaximizeArea` work area when available, independent maximize/fullscreen/minimized state, and move/resize/maximize/fullscreen/desktop-membership capabilities.

KWin's `moveable` and `resizeable` values are read-only, user-facing capability reports, not guarantees that a scripted `frameGeometry` assignment will be rejected. The isolated KWin 6.8.3 follow-up demonstrated both cases: a normal window kept `moveable=false` under a forced-position rule after fullscreen exit, yet the script setter still moved it; a fixed-size window accepted a scripted resize while `resizeable=false`. The planner therefore blocks conservatively and uses wording that describes KWin's reported capability. Any future executor must verify the actual geometry readback.

The inspection adapter excludes special windows, popup windows, and windows without desktop membership. It retains eligible windows with empty application identity so the planner can report that they cannot be matched. Runtime window UUIDs are transient handles and are not written into profile JSON. KWin exposes `internalId` as a braced UUID object; the parser accepts braced or unbraced canonical UUID strings and normalizes them to `QUuid` values.

The runtime parser rejects malformed or mismatched protocol envelopes, duplicate or malformed identifiers, unknown desktop references, invalid rectangles/state values, missing capability fields, and any screen count other than one. It does not infer KWin version from an undocumented script property; the protocol version and explicit runtime capability flags describe the adapter contract and supported operations.

`KWinCaptureClient::inspectRuntime()` shares the existing D-Bus bridge and script lifecycle with capture. `createWorkspaceRuntime()` exposes a non-owning pointer to this same client from the runtime composition root; it does not register a second bridge. The operation is read-only.

## Captured data

The adapter captures:

- Ordered virtual desktops, their runtime UUIDs and names, and the active desktop.
- Managed normal application windows and dialogs. Special windows, popup windows, and windows without a stable application identity or desktop membership are excluded and counted.
- `desktopFileName` as the preferred application identity, falling back to `resourceClass`.
- `windowRole` when non-empty.
- Specific multi-desktop membership or explicit all-desktop/sticky membership.
- Minimized, fullscreen, and four-mode maximization state. Maximize mode is captured independently of fullscreen so any flags KWin retains underneath fullscreen are preserved.
- Normal window geometry normalized against `workspace.clientArea(KWin.MaximizeArea, window)` when it is available and fully contained in the work area.

Runtime KWin desktop UUIDs are mapped to newly generated logical profile UUIDs by the C++ parser. KWin window UUIDs, process IDs, and window titles are not persisted as profile identity.

The response includes counts for excluded windows, omitted normal geometry, and windows whose maximized/fullscreen state prevents capture of their underlying normal geometry.

## Geometry limitations

KWin 6.8.3 exposes `frameGeometry` but does not expose `geometryRestore` to KWin JavaScript. For maximized or fullscreen windows, `frameGeometry` describes the current maximized/fullscreen rectangle, not the hidden normal restore rectangle. The adapter therefore omits geometry for those windows instead of storing a misleading rectangle. Their maximize/fullscreen state is still captured.

The current profile format is single-monitor. The adapter rejects capture when KWin reports more than one screen rather than silently discarding monitor identity. It also omits normal geometry for windows outside the work area instead of clamping their coordinates or silently changing their layout.

The [isolated KWin 6.8.3 mutation experiment](kwin-restoration-feasibility.md) established a restoration ordering constraint. In a controlled-window test, assigning a new rectangle on an inactive desktop initially left the frame unchanged and then changed its position while retaining the old size. After activating the target desktop, setting `frameGeometry` applied the complete requested rectangle exactly. Fractional positions were preserved while fractional dimensions were rounded; out-of-area clamping was inconsistent. A future restore operation must activate each target desktop before applying geometry, verify the readback, and restore the originally active runtime desktop after temporary activations.

## Native verification

The live environment used for the Unit 4 spike was Plasma 6.8.3, KWin 6.8.3, and Wayland.

Verified behaviors:

- `workspace.windowList()` enumerates managed windows; the adapter filters special and popup windows.
- Application identity, role, frame geometry, maximize mode, minimized/fullscreen state, sticky state, and desktop memberships are readable.
- `workspace.clientArea(KWin.MaximizeArea, window)` returns the work area used for normalized geometry.
- Inactive-desktop geometry writes did not apply the complete requested rectangle (position changed, size did not); activating the target desktop before writing applied the complete rectangle and allowed the original active desktop to be restored.
- A real Qt D-Bus service and KWin script exchanged an asynchronous request and callback through `callDBus()`.
- The production C++ bridge, script controller, JavaScript adapter, capture parser, and runtime snapshot parser completed live capture and runtime inspection and unloaded the script and bridge service afterward.
- The controller also recovered from a previously loaded, non-running copy of the same script before performing capture.
- A controlled normal Qt window was captured with normalized geometry.

The optional live integration test is disabled by default because it requires an active KWin session. Enable it with:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON -DBUILD_KWIN_INTEGRATION_TESTS=ON
cmake --build build --parallel
ctest --test-dir build -R kwm_kwin_live_capture --output-on-failure
```

The test performs a read-only capture followed by a read-only runtime inspection, then verifies that the shared script is unloaded when the client is destroyed. It does not move existing windows or change virtual desktops.

The isolated Unit 6 experiment also verified desktop UUID persistence across a KWin restart while the active desktop reset to the first desktop. A fixed-size fixture reported `resizeable=false` but still accepted a scripted resize. A fullscreen fixture reported `moveable=false`, `resizeable=false`, and `maximizable=false`; those flags returned to true after exiting fullscreen. A normal Wayland toplevel matched by a forced-position rule remained non-movable after fullscreen exit, while its scripted frame-geometry setter still moved it. The planner therefore treats current capability flags conservatively and requires fresh inspection before assuming fullscreen-related limitations have cleared. The complete fixture, raw observations, and cleanup evidence are retained in [KWin restoration feasibility](kwin-restoration-feasibility.md), `docs/experiments/unit-6-kwin-6.8.3/`, and `docs/experiments/unit-6-kwin-6.8.3-non-movable/`.

## Remaining work

- Populate safe application launch specifications through a separate desktop-entry resolution task; the capture parser must not infer commands from window classes.
- Decide how to preserve or explicitly report normal restore geometry for maximized/fullscreen windows if a future KWin API or safe source becomes available.
- Implement the application-owned desktop mapping store separately from profile JSON.
- Implement application launching and restoration action execution.
- Execute the planned inactive-desktop activation/geometry/readback sequence with failure recovery and restoration of the originally active runtime desktop.
- Add multi-monitor identity and geometry conversion before claiming multi-monitor support.
