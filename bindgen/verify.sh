#!/usr/bin/env bash
# Generates `gd` from the installed Godot, checks it, proves game code cannot reach the raw layer,
# and runs generated calls in headless Godot.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
root="$PWD"
ws="$root/.bloodot/gd_workspace"
mkdir -p .bloodot/api

echo "[1/4] Generating gd..."
if [[ ! -s .bloodot/api/extension_api.json ]]; then
    (cd .bloodot/api && timeout 120 godot --headless --quit-after 100 --dump-extension-api-with-docs > dump.log 2>&1)
fi
blood build bloodot_bindgen.main -o .bloodot/bindgen
.bloodot/bindgen .bloodot/api/extension_api.json -o .bloodot/gd

echo "[2/4] Checking it with a game..."
bindgen/workspace.sh "$ws"
cd "$ws"
timeout 120 blood check

echo "[3/4] Checking that a game cannot reach the raw layer..."
refused() { # diagnostic-code description source
    printf 'namespace gd_game\n\n%s\n' "$3" > game/src/probe.blood
    if timeout 120 blood check > "$root/.bloodot/isolation.log" 2>&1; then
        echo "  FAIL: accepted: $2"
        exit 1
    fi
    grep -q "$1" "$root/.bloodot/isolation.log" || { echo "  FAIL: $2, but not for $1:"; cat "$root/.bloodot/isolation.log"; exit 1; }
    echo "  PASS: $1: $2"
}
while IFS='|' read -r code what source; do refused "$code" "$what" "$source"; done < "$root/bindgen/probe/refused.txt"
rm game/src/probe.blood

# A game may write `needs { bloodot.Ptrcall }`, so the refusal has to come from the glue.
cp game/src/game.blood "$root/.bloodot/game.blood"
sed -i 's/^pub fn run(node: gd.Node2D) -> str needs { gd.Godot }/pub fn run(node: gd.Node2D) -> str needs { gd.Godot, bloodot.Ptrcall }/' game/src/game.blood
if timeout 120 blood check > "$root/.bloodot/isolation.log" 2>&1; then echo "  FAIL: glue satisfied bloodot.Ptrcall"; exit 1; fi
grep -q 'service_wiring.*bloodot.Ptrcall.*gd_glue.call' "$root/.bloodot/isolation.log"
echo "  PASS: service_wiring: glue does not hand bloodot.Ptrcall to a game that asks for it"
cp "$root/.bloodot/game.blood" game/src/game.blood

echo "[4/4] Running generated calls in Godot..."
blood build glue --emit cdylib -o godot/bin/libgd_probe.so
log="$root/.bloodot/gd.log"
timeout 60 godot --headless --quit-after 3000 --path godot --script res://verify.gd -- "$@" > "$log" 2>&1 || true
cat "$log"
# --quit-after exits 0, so a pass needs the suite's own last line.
grep -q "GD TESTS PASSED" "$log"
