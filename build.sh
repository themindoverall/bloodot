#!/usr/bin/env bash
# Checks, builds and tests everything: ./build.sh [--release]
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

FLAGS=()
[[ "${1:-}" == "--release" ]] && FLAGS=(--release)
# What a program and a library are called here. Blood names a program just as `-o` says.
exe="" so=so
case "$(uname -s)" in MINGW* | MSYS*) exe=.exe so=dll ;; esac
mkdir -p .bloodot/release_game/bin testbed/godot/bin testbed/godot_dev/bin

echo "[1/5] Generating the Godot bindings and glue..."
bindgen/generate.sh
blood pkg fetch
blood build bloodot_cli.main -o ".bloodot/bloodot$exe"
.bloodot/bloodot gen fixtures -o testbed/fixtures_glue
.bloodot/bloodot gen fixtures -o testbed/fixtures_dev_glue --bridge --build-hash testbed-1

echo "[2/5] Checking..."
blood check

echo "[3/5] Running unit tests and building extensions..."
# The scene the bridge tests drive, with release glue: it must hold no bridge.
cp testbed/godot_dev/{project.godot,main.tscn,main.gd} testbed/godot/fixtures.gdextension .bloodot/release_game/
jobs=()
# These share one Blood store, where the newest writer wins and tells the others to start again.
retry() {
    local log out=0
    log="$(mktemp .bloodot/job.XXXXXX)"
    for _ in 1 2 3 4; do
        out=0
        "$@" > "$log" 2>&1 || out=$?
        [[ $out != 0 ]] && grep -q "superseded by a newer owner" "$log" || break
    done
    cat "$log"
    rm "$log"
    return "$out"
}
retry blood test & jobs+=($!)
retry blood build fixtures_glue "${FLAGS[@]}" --emit cdylib -o testbed/godot/bin/libfixtures.$so & jobs+=($!)
retry blood build fixtures_dev_glue --emit cdylib -o testbed/godot_dev/bin/libfixtures_dev.$so & jobs+=($!)
retry blood build fixtures_glue --release --emit cdylib -o .bloodot/release_game/bin/libfixtures.$so & jobs+=($!)
retry blood build bridge_check.main -o ".bloodot/bridge_check$exe" & jobs+=($!)
failed=0
for job in "${jobs[@]}"; do wait "$job" || failed=1; done
[[ $failed == 0 ]] || exit 1

echo "[4/5] Checking that release glue holds no bridge..."
# Long texts only: a compiler may turn a comparison with a short one into plain numbers.
for token in BLOODOT_BRIDGE BloodotBridge bloodot_bridge "send session.hello" "nothing was restored" jsonrpc; do
    grep -qaF "$token" testbed/godot_dev/bin/libfixtures_dev.$so || { echo "dev glue lacks $token, so its absence proves nothing"; exit 1; }
    if grep -qaF "$token" .bloodot/release_game/bin/libfixtures.$so; then echo "release glue contains $token"; exit 1; fi
done

echo "[5/5] Testing in Godot, the bridge, the command line end to end, and the generated bindings..."
# Godot only loads an extension it has listed.
list_extension() { # project extension
    mkdir -p "$1/.godot"
    echo "res://$2" > "$1/.godot/extension_list.cfg"
}
# --quit-after stops a run whose script never quits.
in_godot() { # project extension script
    list_extension "$1" "$2"
    timeout 60 godot --headless --quit-after 3000 --path "$1" --script "res://$3"
}
in_godot testbed/godot fixtures.gdextension verify_runtime.gd > .bloodot/runtime.log 2>&1 &
runtime=$!
in_godot testbed/godot fixtures.gdextension verify_wires.gd > .bloodot/wires.log 2>&1 &
wires=$!
# The demo is a project like any other: test it, play it for two seconds, and build what would ship.
demo() {
    cd demo
    ../.bloodot/bloodot test
    ../.bloodot/bloodot run --headless --timeout 60 -- --quit-after 120
    ../.bloodot/bloodot build "${FLAGS[@]}"
    echo "DEMO TESTS PASSED"
}
(set -e; demo) > .bloodot/demo.log 2>&1 &
demo=$!
list_extension testbed/godot_dev fixtures_dev.gdextension
list_extension .bloodot/release_game fixtures.gdextension
timeout 60 .bloodot/bridge_check testbed/godot_dev .bloodot/release_game > .bloodot/bridge.log 2>&1 &
bridge=$!
cli/e2e.sh .bloodot/bloodot > .bloodot/e2e.log 2>&1 &
e2e=$!
# Nothing else uses this workspace's Blood store now; the bindings check their own copy.
bindgen/verify.sh > .bloodot/gd-verify.log 2>&1 &
gd=$!
status=0
wait "$runtime" || status=1
wait "$wires" || status=1
wait "$demo" || status=1
wait "$bridge" || status=1
wait "$e2e" || status=1
wait "$gd" || status=1
echo "--- runtime tests (the errors are the ones under test)"
cat .bloodot/runtime.log
echo "--- signals, calls and arguments (the errors are the ones under test)"
cat .bloodot/wires.log
echo "--- demo tests"
cat .bloodot/demo.log
echo "--- bridge tests"
cat .bloodot/bridge.log
echo "--- command line tests"
cat .bloodot/e2e.log
echo "--- generated bindings tests"
cat .bloodot/gd-verify.log
# --quit-after exits 0, so a pass needs each suite's own last line.
grep -q "RUNTIME TESTS PASSED" .bloodot/runtime.log || status=1
grep -q "WIRES TESTS PASSED" .bloodot/wires.log || status=1
grep -q "DEMO TESTS PASSED" .bloodot/demo.log || status=1
grep -q "BRIDGE TESTS PASSED" .bloodot/bridge.log || status=1
grep -q "END-TO-END TESTS PASSED" .bloodot/e2e.log || status=1
grep -q "GD TESTS PASSED" .bloodot/gd-verify.log || status=1
exit "$status"
