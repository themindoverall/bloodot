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
if [[ ! -e .bloodot/gd/package.blood ]]; then
    # An empty package lets the workspace load, so the generator can be built.
    mkdir -p .bloodot/gd/src
    echo 'Package { name: "gd", version: "0.1.0" }' > .bloodot/gd/package.blood
    echo 'namespace gd' > .bloodot/gd/src/engine.blood
fi
blood build bloodot_bindgen.main -o .bloodot/bindgen
.bloodot/bindgen "$api/extension_api.json" -o .bloodot/gd | head -n 1
