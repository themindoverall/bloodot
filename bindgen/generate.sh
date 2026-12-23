#!/usr/bin/env bash
# Writes the `gd` package for the installed Godot to .bloodot/gd. The workspace lists that folder,
# so nothing in this repository loads before the first run. Later runs rewrite only what changed.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
api=".bloodot/api/$(godot --version | tail -n 1)"
if [[ ! -s "$api/extension_api.json" ]]; then
    mkdir -p "$api"
    (cd "$api" && timeout 120 godot --headless --quit-after 100 --dump-extension-api-with-docs > dump.log 2>&1)
fi
# The generator needs no other package. Building it in a workspace of its own works when this one
# does not load, because `gd` is missing or older than the code that uses it.
alone=.bloodot/bindgen_workspace
mkdir -p "$alone"
rm -rf "$alone/bindgen"
cp -r bindgen "$alone/bindgen"
echo 'Workspace { members: ["bindgen"] }' > "$alone/workspace.blood"
root="$PWD"
exe=""
case "$(uname -s)" in MINGW* | MSYS*) exe=.exe ;; esac
(cd "$alone" && blood build bloodot_bindgen.main -o "$root/.bloodot/bindgen$exe")
.bloodot/bindgen "$api/extension_api.json" -o .bloodot/gd | head -n 1
