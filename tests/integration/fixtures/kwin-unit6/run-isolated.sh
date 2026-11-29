#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$SCRIPT_DIR/../../../.." && pwd)"
EVIDENCE_DIR="${1:-$REPO_ROOT/docs/experiments/unit-6-kwin-6.8.3}"
mkdir -p "$EVIDENCE_DIR"
EVIDENCE_DIR="$(cd -- "$EVIDENCE_DIR" && pwd)"
WORK_ROOT="$(mktemp -d /tmp/kwm-unit6-feasibility.XXXXXX)"
chmod 700 "$WORK_ROOT"
mkdir -m 700 "$WORK_ROOT/runtime" "$WORK_ROOT/config" "$WORK_ROOT/data" "$WORK_ROOT/cache" "$WORK_ROOT/home"
export WORK_ROOT REPO_ROOT
export HOME="$WORK_ROOT/home"
export XDG_RUNTIME_DIR="$WORK_ROOT/runtime"
export XDG_CONFIG_HOME="$WORK_ROOT/config"
export XDG_DATA_HOME="$WORK_ROOT/data"
export XDG_CACHE_HOME="$WORK_ROOT/cache"
export FIXTURE_BINARY="$WORK_ROOT/build/kwm-unit6-fixture-window"

cleanup()
{
    local status=$?
    if [[ $status -eq 0 ]]; then
        rm -rf -- "$WORK_ROOT"
    else
        printf 'Isolated test workspace retained for diagnosis: %s\n' "$WORK_ROOT" >&2
    fi
}
trap cleanup EXIT

mkdir -p "$EVIDENCE_DIR"
cp "$SCRIPT_DIR/kwinrulesrc" "$XDG_CONFIG_HOME/kwinrulesrc"
cp "$SCRIPT_DIR/kwinrulesrc" "$EVIDENCE_DIR/kwinrulesrc"
cmake -S "$SCRIPT_DIR" -B "$WORK_ROOT/build" -DCMAKE_BUILD_TYPE=Debug     > "$EVIDENCE_DIR/fixture-configure.log"
cmake --build "$WORK_ROOT/build" --parallel 2     > "$EVIDENCE_DIR/fixture-build.log"

{
    printf 'timestamp=%s\n' "$(date --iso-8601=seconds)"
    printf 'kernel=%s\n' "$(uname -srmo)"
    printf 'qt=%s\n' "$(pkg-config --modversion Qt6Core)"
    printf 'kwin=%s\n' "$(kwin_wayland --version 2>&1 | tr -d '\n')"
    printf 'plasma=%s\n' "$(plasmashell --version 2>&1 | tr -d '\n')"
    printf 'isolation=private D-Bus session; private HOME and XDG directories; offscreen KWin virtual output\n'
    printf 'display=DISPLAY and XAUTHORITY unset in both nested KWin sessions\n'
    printf 'output=1280x800; one virtual output; Wayland fixture clients; no Xwayland\n'
    printf 'non_movable_fixture=normal Wayland toplevel matched by a private forced-position KWin window rule\n'
    printf 'evidence_text_normalization=trailing whitespace and redundant final blank lines removed from retained logs and final-cleanup config; JSONL observations and raw post-KWin config unchanged\n'
} > "$EVIDENCE_DIR/run-metadata.txt"

if ! kwin_wayland --version 2>&1 | grep -q '6.8.3'; then
    printf 'This evidence run is pinned to KWin 6.8.3.\n' >&2
    exit 2
fi

cp "$SCRIPT_DIR/mutation-probe.js" "$WORK_ROOT/home/mutation-probe.js"

dbus-run-session -- bash -s <<'PHASE1'
set -euo pipefail
unset DISPLAY XAUTHORITY
export QT_QPA_PLATFORM=offscreen QT_NO_XDG_DESKTOP_PORTAL=1 GTK_USE_PORTAL=0
rm -f "$XDG_RUNTIME_DIR/kwm-unit6-test"

kwin_wayland --virtual --width 1280 --height 800 --socket kwm-unit6-test     --no-lockscreen --no-global-shortcuts --no-kactivities     > "$WORK_ROOT/phase1-kwin.log" 2>&1 &
kwin_pid=$!
helper_pid=

cleanup_phase1()
{
    test -z "$helper_pid" || kill "$helper_pid" 2>/dev/null || true
    kill "$kwin_pid" 2>/dev/null || true
    wait "$kwin_pid" 2>/dev/null || true
}
trap cleanup_phase1 EXIT

ready=false
for _ in $(seq 1 200); do
    if ! kill -0 "$kwin_pid" 2>/dev/null; then
        cat "$WORK_ROOT/phase1-kwin.log"
        exit 10
    fi
    if qdbus6 org.kde.KWin /Scripting 2>/dev/null | grep -q loadScript; then
        ready=true
        break
    fi
    sleep 0.1
done
test "$ready" = true

export QT_QPA_PLATFORM=wayland WAYLAND_DISPLAY=kwm-unit6-test
"$FIXTURE_BINARY" "$WORK_ROOT/phase1.jsonl" > "$WORK_ROOT/phase1-fixture.log" 2>&1 &
helper_pid=

helper_pid=$!
helper_ready=false
for _ in $(seq 1 100); do
    if qdbus6 --session --literal org.freedesktop.DBus /org/freedesktop/DBus         org.freedesktop.DBus.NameHasOwner org.kde.KWMUnit6Probe 2>/dev/null | grep -q true; then
        helper_ready=true
        break
    fi
    sleep 0.1
done
test "$helper_ready" = true

export QT_QPA_PLATFORM=offscreen
script_id="$(qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.loadScript     "$WORK_ROOT/home/mutation-probe.js" unit6-mutation)"
qdbus6 org.kde.KWin "/Scripting/Script$script_id" org.kde.kwin.Script.run

completed=false
for _ in $(seq 1 250); do
    if grep -Eq '"phase":"(complete|failed)"' "$WORK_ROOT/phase1.jsonl" 2>/dev/null; then
        completed=true
        break
    fi
    sleep 0.1
done
test "$completed" = true
wait "$helper_pid"
helper_pid=

kill -TERM "$kwin_pid"
if wait "$kwin_pid"; then
    kwin_exit=0
else
    kwin_exit=$?
fi
trap - EXIT
printf 'phase1_kwin_exit_after_sigterm=%s\n' "$kwin_exit" > "$WORK_ROOT/phase1-exit.txt"
cp "$XDG_CONFIG_HOME/kwinrc" "$WORK_ROOT/kwinrc-after-phase1"
PHASE1

python3 - "$SCRIPT_DIR/persistence-probe.js.in" "$WORK_ROOT/phase1.jsonl" \
    "$WORK_ROOT/home/persistence-probe.js" <<'PY'
import json
import pathlib
import sys

template_path, evidence_path, output_path = map(pathlib.Path, sys.argv[1:])
record = json.loads(evidence_path.read_text(encoding="utf-8").splitlines()[-1])
if record.get("phase") != "complete":
    raise SystemExit(f"Mutation probe did not complete: {record.get('error', record.get('phase'))}")
expected = {
    "__BASE_ID__": record["environment"]["originalActiveDesktopId"],
    "__ALPHA_ID__": record["desktopCreationAndRename"]["alphaId"],
    "__BETA_ID__": record["desktopCreationAndRename"]["betaId"],
}
script = template_path.read_text(encoding="utf-8")
for placeholder, value in expected.items():
    script = script.replace(placeholder, value)
output_path.write_text(script, encoding="utf-8")
PY
node --check "$WORK_ROOT/home/persistence-probe.js"

dbus-run-session -- bash -s <<'PHASE2'
set -euo pipefail
unset DISPLAY XAUTHORITY
export QT_QPA_PLATFORM=offscreen QT_NO_XDG_DESKTOP_PORTAL=1 GTK_USE_PORTAL=0
rm -f "$XDG_RUNTIME_DIR/kwm-unit6-test"

kwin_wayland --virtual --width 1280 --height 800 --socket kwm-unit6-test     --no-lockscreen --no-global-shortcuts --no-kactivities     > "$WORK_ROOT/phase2-kwin.log" 2>&1 &
kwin_pid=$!
helper_pid=

cleanup_phase2()
{
    test -z "$helper_pid" || kill "$helper_pid" 2>/dev/null || true
    kill "$kwin_pid" 2>/dev/null || true
    wait "$kwin_pid" 2>/dev/null || true
}
trap cleanup_phase2 EXIT

ready=false
for _ in $(seq 1 200); do
    if ! kill -0 "$kwin_pid" 2>/dev/null; then
        cat "$WORK_ROOT/phase2-kwin.log"
        exit 20
    fi
    if qdbus6 org.kde.KWin /Scripting 2>/dev/null | grep -q loadScript; then
        ready=true
        break
    fi
    sleep 0.1
done
test "$ready" = true

"$FIXTURE_BINARY" "$WORK_ROOT/phase2.jsonl" --headless     > "$WORK_ROOT/phase2-fixture.log" 2>&1 &
helper_pid=$!
helper_ready=false
for _ in $(seq 1 100); do
    if qdbus6 --session --literal org.freedesktop.DBus /org/freedesktop/DBus         org.freedesktop.DBus.NameHasOwner org.kde.KWMUnit6Probe 2>/dev/null | grep -q true; then
        helper_ready=true
        break
    fi
    sleep 0.1
done
test "$helper_ready" = true

script_id="$(qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.loadScript     "$WORK_ROOT/home/persistence-probe.js" unit6-persistence)"
qdbus6 org.kde.KWin "/Scripting/Script$script_id" org.kde.kwin.Script.run

completed=false
for _ in $(seq 1 100); do
    if grep -Eq '"phase":"complete"' "$WORK_ROOT/phase2.jsonl" 2>/dev/null; then
        completed=true
        break
    fi
    sleep 0.1
done
test "$completed" = true
wait "$helper_pid"
helper_pid=

kill -TERM "$kwin_pid"
if wait "$kwin_pid"; then
    kwin_exit=0
else
    kwin_exit=$?
fi
trap - EXIT
printf 'phase2_kwin_exit_after_sigterm=%s\n' "$kwin_exit" > "$WORK_ROOT/phase2-exit.txt"
cp "$XDG_CONFIG_HOME/kwinrc" "$WORK_ROOT/kwinrc-after-phase2"
PHASE2

cp "$WORK_ROOT/phase1.jsonl" "$EVIDENCE_DIR/phase1-mutations.jsonl"
cp "$WORK_ROOT/phase2.jsonl" "$EVIDENCE_DIR/phase2-restart-cleanup.jsonl"
cp "$WORK_ROOT/phase1-kwin.log" "$EVIDENCE_DIR/phase1-kwin.log"
cp "$WORK_ROOT/phase2-kwin.log" "$EVIDENCE_DIR/phase2-kwin.log"
cp "$WORK_ROOT/phase1-fixture.log" "$EVIDENCE_DIR/phase1-fixture.log"
cp "$WORK_ROOT/phase2-fixture.log" "$EVIDENCE_DIR/phase2-fixture.log"
cp "$WORK_ROOT/kwinrc-after-phase1" "$EVIDENCE_DIR/kwinrc-after-phase1"
cp "$WORK_ROOT/kwinrc-after-phase2" "$EVIDENCE_DIR/kwinrc-after-phase2"
cp "$WORK_ROOT/phase1-exit.txt" "$EVIDENCE_DIR/phase1-exit.txt"
cp "$WORK_ROOT/phase2-exit.txt" "$EVIDENCE_DIR/phase2-exit.txt"

python3 - "$EVIDENCE_DIR" <<PY
import pathlib
import sys

directory = pathlib.Path(sys.argv[1])
for name in ("fixture-configure.log", "fixture-build.log", "run-metadata.txt"):
    path = directory / name
    content = path.read_text(encoding="utf-8")
    normalized = "\n".join(line.rstrip() for line in content.splitlines())
    path.write_text(normalized.rstrip() + "\n" if normalized else "", encoding="utf-8")
PY

python3 - "$EVIDENCE_DIR" <<'PY'
import configparser
import json
import pathlib
import sys

directory = pathlib.Path(sys.argv[1])
phase1 = json.loads((directory / "phase1-mutations.jsonl").read_text(encoding="utf-8").splitlines()[-1])
phase2 = json.loads((directory / "phase2-restart-cleanup.jsonl").read_text(encoding="utf-8").splitlines()[-1])
base_id = phase1["environment"]["originalActiveDesktopId"]
alpha_id = phase1["desktopCreationAndRename"]["alphaId"]
beta_id = phase1["desktopCreationAndRename"]["betaId"]

raw_config = configparser.ConfigParser()
raw_config.optionxform = str
raw_config.read(directory / "kwinrc-after-phase2", encoding="utf-8")
stale_sections = [
    section for section in raw_config.sections()
    if section.startswith(f"Tiling][{alpha_id}]") or section.startswith(f"Tiling][{beta_id}]")
]
for section in stale_sections:
    raw_config.remove_section(section)
with (directory / "kwinrc-after-final-cleanup").open("w", encoding="utf-8") as output:
    raw_config.write(output)

config = configparser.ConfigParser()
config.optionxform = str
config.read(directory / "kwinrc-after-final-cleanup", encoding="utf-8")
desktop_count = config.getint("Desktops", "Number", fallback=-1)
config_base_id = config.get("Desktops", "Id_1", fallback="")
remaining_stale_sections = [
    section for section in config.sections()
    if section.startswith(f"Tiling][{alpha_id}]") or section.startswith(f"Tiling][{beta_id}]")
]
final_config_text = (directory / "kwinrc-after-final-cleanup").read_text(encoding="utf-8")
order = [item["name"] for item in phase1["desktopCreationAndRename"]["orderedDesktops"]]
membership_single = phase1["membershipSingle"]
membership_multiple = phase1["membershipMultiple"]
geometry_inactive = phase1["geometryOnInactiveDesktop"]["delayedReadback"]
geometry_active = phase1["geometryOnActiveDesktop"]["delayedReadback"]
fractional = phase1["fractionalGeometry"]["delayedReadback"]
out_of_bounds = phase1["outOfBoundsGeometry"]["delayedReadback"]
fixed = phase1["fixedSizeGeometryAttempt"]
rule_locked = phase1["environment"]["ruleLockedWindow"]
rule_locked_transitions = phase1["ruleLockedWindow"]
rule_locked_move = rule_locked_transitions["scriptedMoveAttempt"]
checks = {
    "phase1_completed": phase1.get("phase") == "complete",
    "desktop_creation_order_and_rename": order == ["Desktop 1", "KWM Unit 6 Beta Renamed", "KWM Unit 6 Alpha"],
    "single_and_multiple_desktop_membership": membership_single["actual"] == membership_single["requested"] and membership_multiple["actual"] == membership_multiple["requested"],
    "all_desktop_membership": phase1["membershipAll"]["onAllDesktops"] is True and phase1["membershipAll"]["actualDesktopIds"] == [],
    "inactive_geometry_requires_activation_for_full_size": geometry_inactive == {"x": 150, "y": 160, "width": 420, "height": 328},
    "active_geometry_applied": geometry_active == {"x": 180, "y": 190, "width": 520, "height": 360},
    "fractional_position_preserved_and_size_rounded": fractional == {"x": 180.25, "y": 190.5, "width": 521, "height": 361},
    "out_of_bounds_geometry_clamping_recorded": out_of_bounds == {"x": -200, "y": 0, "width": 1800, "height": 1200},
    "maximize_modes": [phase1["maximizeNone"], phase1["maximizeVertical"], phase1["maximizeHorizontal"], phase1["maximizeFull"]] == [0, 1, 2, 3],
    "fullscreen_geometry_is_discarded_after_fullscreen_exit": phase1["fullscreenEnabled"]["actual"] is True and phase1["fullscreenDisabled"]["actual"] is False and phase1["fullscreenDisabled"]["frameGeometryAfterExit"] == phase1["environment"]["mainWindow"]["frameGeometry"],
    "fullscreen_capabilities_are_state_dependent": phase1["fullscreenEnabled"]["capabilities"] == {"moveable": False, "resizeable": False, "maximizable": False, "fullScreenable": True} and phase1["fullscreenDisabled"]["capabilitiesAfterExit"]["moveable"] is True and phase1["fullscreenDisabled"]["capabilitiesAfterExit"]["resizeable"] is True,
    "maximized_and_minimized_capabilities_remain_available": all(phase1["maximizeVerticalCapabilities"].values()) and all(phase1["maximizeHorizontalCapabilities"].values()) and all(phase1["maximizeFullCapabilities"].values()) and all(phase1["minimizedEnabled"]["capabilities"].values()),
    "minimize_and_maximize_state_transitions": phase1["minimizedEnabled"]["minimized"] is True and phase1["minimizedWhileVerticallyMaximized"] == {"minimized": True, "maximizeMode": 1} and phase1["unminimizedRetainedMaximize"] == {"minimized": False, "maximizeMode": 1},
    "fixed_size_scripted_resize_observed": fixed["capabilities"]["resizeable"] is False and fixed["delayedReadback"]["width"] == fixed["requested"]["width"] and fixed["delayedReadback"]["height"] == fixed["requested"]["height"],
    "rule_locked_window_is_normal_and_non_movable": rule_locked["caption"] == "KWM Unit 6 Feasibility Fixture Rule-Locked" and rule_locked["resourceClass"] == "org.example.kwm-unit6-fixture" and rule_locked["frameGeometry"]["x"] == 80 and rule_locked["frameGeometry"]["y"] == 80 and rule_locked["specialWindow"] is False and rule_locked["popupWindow"] is False and rule_locked["transient"] is False and rule_locked["fullScreen"] is False and rule_locked["moveable"] is False and rule_locked["moveableAcrossScreens"] is False and rule_locked["resizeable"] is True and rule_locked["maximizable"] is True and rule_locked["fullScreenable"] is True,
    "rule_locked_window_remains_non_movable_after_fullscreen_exit": rule_locked_transitions["fullscreenEnabled"]["actual"] is True and rule_locked_transitions["fullscreenEnabled"]["moveable"] is False and rule_locked_transitions["fullscreenDisabled"]["actual"] is False and rule_locked_transitions["fullscreenDisabled"]["moveable"] is False and rule_locked_transitions["fullscreenDisabled"]["moveableAcrossScreens"] is False and rule_locked_transitions["fullscreenDisabled"]["resizeable"] is True and rule_locked_transitions["fullscreenDisabled"]["maximizable"] is True,
    "rule_locked_scripted_move_is_accepted_despite_non_movable_flag": rule_locked_move["accepted"] is True and rule_locked_move["delayedReadback"] == rule_locked_move["requested"],
    "original_active_desktop_restored": phase1["activeDesktopRestoration"]["actual"] == base_id,
    "beta_was_active_before_restart": phase1.get("activeDesktopBeforeRestart") == phase1["desktopCreationAndRename"]["betaId"],
    "desktop_uuid_persistence": phase2.get("uuidPersistence") is True,
    "active_desktop_reset_to_first_after_restart": phase2.get("activeDesktopPersistence", {}).get("resetToFirst") is True,
    "isolated_desktop_cleanup": phase2.get("cleanupComplete") is True,
    "kwinrc_restored_to_one_baseline_desktop": desktop_count == 1 and config_base_id == base_id,
    "stale_test_desktop_tiling_sections_removed_from_isolated_config": len(stale_sections) == 2 and not remaining_stale_sections,
    "test_desktop_uuids_absent_from_final_isolated_config": alpha_id not in final_config_text and beta_id not in final_config_text,
}
summary = {
    "checks": checks,
    "all_checks_passed": all(checks.values()),
    "phase1": phase1,
    "phase2": phase2,
    "phase2_desktop_count": desktop_count,
    "phase2_baseline_id": config_base_id,
    "stale_tiling_sections_in_raw_kwinrc": stale_sections,
    "remaining_stale_tiling_sections_after_isolated_cleanup": remaining_stale_sections,
}
(directory / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
for name, value in checks.items():
    print(f"{name}={'PASS' if value else 'FAIL'}")
if not all(checks.values()):
    raise SystemExit("One or more isolated KWin feasibility checks failed.")
PY

python3 -c 'import pathlib,sys; p=pathlib.Path(sys.argv[1]); s=p.read_text(encoding="utf-8"); lines=s.splitlines(); p.write_text("\n".join(line.rstrip() for line in lines).rstrip()+"\n", encoding="utf-8")' "$EVIDENCE_DIR/kwinrc-after-final-cleanup"

printf 'Evidence retained in: %s\n' "$EVIDENCE_DIR"
