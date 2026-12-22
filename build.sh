#!/usr/bin/env bash
# Checks, builds and tests everything: ./build.sh [--release]
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

FLAGS=()
[[ "${1:-}" == "--release" ]] && FLAGS=(--release)
mkdir -p .bloodot demo/bin testbed/godot/bin

echo "[1/5] Generating glue..."
blood build bloodot_cli.main -o .bloodot/bloodot
.bloodot/bloodot gen demo_ext -o demo_glue
.bloodot/bloodot gen fixtures -o testbed/fixtures_glue

echo "[2/5] Checking..."
blood check

echo "[3/5] Running unit tests..."
blood test

echo "[4/5] Building extensions..."
blood build demo_glue "${FLAGS[@]}" --emit cdylib -o demo/bin/libbloodot_demo.so
blood build fixtures_glue "${FLAGS[@]}" --emit cdylib -o testbed/godot/bin/libfixtures.so

echo "[5/5] Testing in Godot, the command line end to end, and the generated bindings..."
# Godot only loads an extension it has listed. --quit-after stops a run whose script never quits.
in_godot() { # project extension script
    mkdir -p "$1/.godot"
    echo "res://$2" > "$1/.godot/extension_list.cfg"
    timeout 60 godot --headless --quit-after 3000 --path "$1" --script "res://$3"
}
in_godot testbed/godot fixtures.gdextension verify_runtime.gd > .bloodot/runtime.log 2>&1 &
runtime=$!
in_godot demo bloodot_demo.gdextension scripts/verify_headless.gd > .bloodot/demo.log 2>&1 &
demo=$!
cli/e2e.sh .bloodot/bloodot > .bloodot/e2e.log 2>&1 &
e2e=$!
# Nothing else uses this workspace's Blood store now; the bindings check their own copy.
bindgen/verify.sh > .bloodot/gd-verify.log 2>&1 &
gd=$!
status=0
wait "$runtime" || status=1
wait "$demo" || status=1
wait "$e2e" || status=1
wait "$gd" || status=1
echo "--- runtime tests (the errors are the ones under test)"
cat .bloodot/runtime.log
echo "--- demo tests"
cat .bloodot/demo.log
echo "--- command line tests"
cat .bloodot/e2e.log
echo "--- generated bindings tests"
cat .bloodot/gd-verify.log
# --quit-after exits 0, so a pass needs each suite's own last line.
grep -q "RUNTIME TESTS PASSED" .bloodot/runtime.log || status=1
grep -q "INTEGRATION TESTS PASSED" .bloodot/demo.log || status=1
grep -q "END-TO-END TESTS PASSED" .bloodot/e2e.log || status=1
grep -q "GD TESTS PASSED" .bloodot/gd-verify.log || status=1
exit "$status"
