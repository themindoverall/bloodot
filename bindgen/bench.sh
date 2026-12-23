#!/usr/bin/env bash
# Measures ADR-006's gate: bindgen/bench.sh [RUNS]. Run bindgen/verify.sh first; it generates `gd`.
# Everything happens in new scratch workspaces with their own store and object cache. Set
# CORES=4 to pin Blood to that many CPUs, GD=DIR to measure another generated package, and
# PART=check or PART=build for half of it. Runs are sequential on purpose: they compete for CPUs.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
root="$PWD"
runs="${1:-5}"
part="${PART:-all}"
gd="${GD:-$PWD/.bloodot/gd}"
work="$(mktemp -d "$PWD/.bloodot/bench.XXXXXX")"
trap 'rm -rf "$work"' EXIT
export BLOOD_OBJ_CACHE="$work/objects"
pin=()
[[ -n "${CORES:-}" ]] && pin=(taskset -c "0-$((CORES - 1))")

# Runs a command and appends its wall time in milliseconds to `times`.
times=()
timed() {
    local start end
    start=$(date +%s%N)
    timeout 120 "${pin[@]}" "$@" > "$work/log" 2>&1 || { cat "$work/log"; exit 1; }
    end=$(date +%s%N)
    times+=($(((end - start) / 1000000)))
}
report() { # label
    local sorted
    mapfile -t sorted < <(printf '%s\n' "${times[@]}" | sort -n)
    printf '%-46s median %5d ms   (%s)\n' "$1" "${sorted[$((${#sorted[@]} / 2))]}" "${times[*]}"
    times=()
}

# A game and glue that call COUNT generated methods, in workspace DIR.
calls=(
    'node.set_position(bloodot.Vector2.new(1.0f32, 2.0f32))'
    'node.set_rotation(1.0)' 'node.set_scale(node.get_scale())' 'node.rotate(node.get_rotation())'
    'node.translate(node.get_position())' 'node.as_canvas_item().set_visible(true)'
    'node.as_canvas_item().set_z_index(node.as_canvas_item().get_z_index())'
    'node.as_canvas_item().set_modulate(node.as_canvas_item().get_modulate())'
    'node.as_node().set_name(node.as_node().get_name())'
    'node.as_node().set_process_mode(node.as_node().get_process_mode())'
    'node.as_node().add_to_group("a", false)' 'node.as_node().queue_free()'
)
shape() { # dir lines
    local body
    cp "$root"/bindgen/probe/glue/src/glue.blood "$1/glue/src/glue.blood"
    printf -v body '    %s\n' "${calls[@]:0:$2}"
    printf 'namespace gd_game\n\npub fn run(node: gd.Node2D) needs { gd.Godot } {\n%s}\n' "$body" > "$1/game/src/game.blood"
    sed -i '/^priv fn call(/,/^}/d; s/ctx_raw }.ret(bloodot.variant(call(slot, gd.handle(object))))/ctx_raw }.ret(.Nil)\n            play(gd.handle(object))/' "$1/glue/src/glue.blood"
    printf '\npriv fn play(node: gd.Node2D) needs { gd.Godot } { gd_game.run(node) }\n' >> "$1/glue/src/glue.blood"
}

echo "blood $(blood --version | cut -d' ' -f2), ${CORES:-$(nproc)} CPUs, load $(cut -d' ' -f1 /proc/loadavg), $(cat "$gd"/src/*.blood "$gd"/src/classes/*.blood | wc -c) source bytes"

if [[ $part != build ]]; then
for ((i = 0; i < runs; i++)); do bindgen/workspace.sh "$work/cold$i" "$gd"; done
for ((i = 0; i < runs; i++)); do cd "$work/cold$i"; timed blood check; done
report "check, cold"

cd "$work/cold0"
for ((i = 0; i < runs; i++)); do timed blood check; done
report "check, no change"
for ((i = 0; i < runs; i++)); do
    sed -i "s/node.set_rotation(.*)/node.set_rotation(0.5$i)/" game/src/game.blood
    timed blood check
done
report "check, one line of the game edited"
for ((i = 0; i < runs; i++)); do
    sed -i "s/^pub fn Node2D.rotate(this: Node2D, radians[^:]*:/pub fn Node2D.rotate(this: Node2D, radians$i:/; s/m Node2D rotate \(.*\)w_f64(radians[^)]*)/m Node2D rotate \1w_f64(radians$i)/" gd/src/classes/node2d.blood
    timed blood check
done
report "check, one gd method edited"
du -sh .blood | awk '{print "store size: " $1}'
fi
[[ $part == check ]] && exit

# Each new build starts from a workspace that has only been checked, with an empty object cache.
# `--release` is not measured: it produces the same bytes as the default.
for lines in 1 12; do
    label=$([[ $lines == 1 ]] && echo "1 method" || echo "19 methods")
    for mode in "" --dev; do
        rebuilds=()
        for ((i = 0; i < runs; i++)); do
            ws="$work/build$lines$mode$i"
            "$root/bindgen/workspace.sh" "$ws" "$gd"
            cd "$ws"
            shape "$PWD" "$lines"
            blood check > /dev/null
            export BLOOD_OBJ_CACHE="$ws/objects"
            timed blood build glue $mode --emit cdylib -o out.so
            first=("${times[@]}")
            times=()
            sed -i "s/Vector2.new(.*f32, 2.0f32)/Vector2.new(9.5f32, 2.0f32)/" game/src/game.blood
            timed blood build glue $mode --emit cdylib -o out.so
            rebuilds+=("${times[@]}")
            times=("${first[@]}")
            size=$(stat -c %s out.so)
            cd "$root"
            rm -rf "$ws"
        done
        report "build ${mode:-default}, $label, first"
        times=("${rebuilds[@]}")
        report "build ${mode:-default}, $label, one line edited"
        echo "    $size bytes"
    done
done
