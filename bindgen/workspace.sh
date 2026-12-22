#!/usr/bin/env bash
# Assembles a scratch workspace around the generated package: bindgen/workspace.sh DIR [GD_DIR]
# It keeps the probe game, and what the checks do to it, out of the repository's own workspace.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
dir="$1"
gd="${2:-$root/.bloodot/gd}"
mkdir -p "$dir/godot/bin" "$dir/godot/.godot"
for member in bloodot gd game glue; do rm -rf "${dir:?}/$member"; done
cp -r "$root/bloodot" "$dir/bloodot"
cp -r "$gd" "$dir/gd"
cp -r "$root/bindgen/probe/game" "$dir/game"
cp -r "$root/bindgen/probe/glue" "$dir/glue"
cp "$root"/bindgen/probe/godot/* "$dir/godot/"
echo "res://gd_probe.gdextension" > "$dir/godot/.godot/extension_list.cfg"
echo 'Workspace { members: ["bloodot", "gd", "game", "glue"] }' > "$dir/workspace.blood"
