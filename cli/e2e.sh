#!/usr/bin/env bash
# Scaffolds a project outside this repository with the built `bloodot`, builds it and runs it
# headless in Godot. Then breaks copies of it, one way each, and checks what bloodot reports.
# Usage: cli/e2e.sh [path to bloodot]; needs blood, clang, godot, git and python3.
set -euo pipefail
bloodot="$(realpath "${1:-$(dirname "${BASH_SOURCE[0]}")/../.bloodot/bloodot}")"
work="$(mktemp -d "${TMPDIR:-/tmp}/bloodot-e2e.XXXXXX")"
trap 'rm -rf "$work"' EXIT

die() { echo "FAIL: $*" >&2; exit 1; }

# expect EXIT EXPRESSION ARGS..: runs `bloodot ARGS.. --json`, which must print one JSON object `r`
# that satisfies the Python EXPRESSION.
expect() {
    local want="$1" expression="$2" got=0 out
    shift 2
    out="$(timeout 150 "$bloodot" "$1" --json "${@:2}" 2> stderr.txt)" || got=$?
    [[ "$got" == "$want" ]] || die "bloodot $*: exit $got, not $want: $out $(cat stderr.txt)"
    python3 -c '
import json, sys
r = json.loads(sys.argv[1])
codes = [d["code"] for d in r["diagnostics"]]
assert r["ok"] == (sys.argv[3] == "0"), "ok does not match the exit code"
assert eval(sys.argv[2]), sys.argv[2]
' "$out" "$expression" "$want" || die "bloodot $*: $out"
}

scaffolds_and_runs() {
    cd "$work"
    expect 0 '"glue/src/glue.blood" in r["changed"]' new pong
    cd pong
    ! grep -RIn --include=package.blood 'ffi:' sim game || die "game packages set ffi"
    expect 0 'r["changed"] == []' sync
    expect 0 'r["classes"] == ["game.ball.Ball"]' check
    timeout 60 blood test > test.txt 2>&1 || die "the scaffold's own tests: $(cat test.txt)"
    rm test.txt stderr.txt
    git init -q . && git add -A
    git -c user.name=e2e -c user.email=e2e@example.invalid commit -qm scaffold
    [[ -z "$(git ls-files glue godot/_gen .bloodot .blood godot/.godot)" ]] || die "generated files are committed"

    cat > "$work/verify.gd" <<'GD'
extends SceneTree
var counts: Array[int] = []
func _initialize() -> void:
	var main: Node = load("res://scenes/main.tscn").instantiate()
	root.add_child(main)
	var ball: Node2D = main.get_node("Ball")
	ball.connect("bounced", func(count: int) -> void: counts.append(count))
	for _i in range(600):
		await process_frame
		if counts.size() == 2:
			break
	print("VERIFIED class=%s bounces=%s method=%d y=%d" % [ball.get_class(), counts, ball.call("get_bounces"), int(ball.position.y)])
	quit(0)
GD
    cp "$work/verify.gd" godot/verify.gd
    # Fixed steps make the ball's path the same on every machine.
    expect 0 '"[Ball] ready" in r["output"] and "VERIFIED class=Ball bounces=[1, 2] method=2 y=324" in r["output"]' \
        run --headless --timeout 60 -- --fixed-fps 60 --script res://verify.gd
    rm godot/verify.gd stderr.txt
    expect 0 'r["changed"] == []' sync
    rm stderr.txt
    [[ -z "$(git status --porcelain | grep -v '\.uid$')" ]] || die "running changed committed files: $(git status --porcelain)"
}

# Each case below starts from its own copy of the built project.
fresh() { cp -r "$work/pong" "$work/$1"; cd "$work/$1"; }

clean_clone() {
    git clone -q "$work/pong" "$work/clone" && cd "$work/clone"
    expect 0 '"[Ball] ready" in r["output"] and "ERROR" not in r["output"]' run --headless --timeout 60 -- --quit-after 5
}

compile_error() {
    fresh compile_error
    sed -i 's/{ s.mover.bounces }/{ "many" }/' game/src/ball.blood
    expect 1 'any(d["path"] == "game/src/ball.blood" and d["line"] for d in r["diagnostics"])' check
    expect 1 'r["artifact"] is None and any(c.startswith("blood:") for c in codes)' build
    echo 'pub fn oops( {' >> game/src/ball.blood
    expect 1 'codes[0] == "blood:syntax_error" and all(d["path"].startswith("game/") for d in r["diagnostics"])' check
}

missing_godot() {
    fresh missing_godot
    local path="" dir
    while read -r dir; do [[ -e "$dir/godot" ]] || path+="${path:+:}$dir"; done < <(tr ':' '\n' <<< "$PATH")
    # Blood may share a folder with Godot, so it gets one of its own.
    mkdir "$work/tools" && ln -s "$(command -v blood)" "$work/tools/blood"
    export PATH="$work/tools:$path"
    expect 3 'codes == ["no_godot"] and [p["status"] for p in r["probes"] if p["name"] == "godot"] == ["missing"]' doctor
    expect 3 'codes == ["no_godot"] and r["diagnostics"][0]["fix"]' run --headless
    expect 0 'r["changed"] == []' check
}

bad_toml() {
    fresh bad_toml
    echo 'colour = "red"' >> bloodot.toml
    expect 2 'codes == ["unknown_key"] and "width, height" in r["diagnostics"][0]["fix"]' check
    echo 'x = ' >> bloodot.toml
    expect 2 'codes == ["bad_toml"] and r["diagnostics"][0]["line"] == 13' check
    expect 2 'codes == ["usage"]' check --no-such-flag
    mkdir "$work/outside" && cd "$work/outside"
    expect 2 'codes == ["no_project"]' check
}

trap_and_timeout() {
    fresh trap_and_timeout
    expect 4 'codes == ["godot_timeout"] and "[Ball] ready" in r["output"]' run --headless --timeout 3
    sed -i 's/^    let before = s.mover.bounces$/    let none: Vec<i64> = []\n    let before = none[7]/' game/src/ball.blood
    expect 101 'codes[0] == "blood_trap" and r["diagnostics"][0]["path"] == "game/src/ball.blood" and r["diagnostics"][0]["line"]' \
        run --headless --timeout 60 -- --quit-after 5
}

user_edits_survive() {
    fresh user_edits_survive
    printf '\n[input]\n\njump={\n"deadzone": 0.5,\n"events": []\n}\n; a note\n' >> godot/project.godot
    sed -i 's/^name = .*/name = "Renamed"/' bloodot.toml
    sed 's/^config\/name=.*/config\/name="Renamed"/' godot/project.godot > want.txt
    expect 0 'r["changed"] == ["godot/project.godot"]' sync
    cmp godot/project.godot want.txt || die "sync changed more than the name"
    expect 0 'r["artifact"].startswith("godot/_gen/bin/")' build --release
}

linked_runtime() {
    fresh linked_runtime
    mv .bloodot/runtime "$work/linked" && ln -s "$work/linked" .bloodot/runtime
    touch "$work/linked/mine.txt"
    expect 2 'codes == ["runtime_is_link"]' sync
    [[ -e "$work/linked/mine.txt" ]] || die "sync deleted a file through a link"
}

scaffolds_and_runs
echo "ok: scaffolds_and_runs"
cases=(clean_clone compile_error missing_godot bad_toml trap_and_timeout user_edits_survive linked_runtime)
pids=()
for c in "${cases[@]}"; do (set -e; "$c") > "$work/$c.log" 2>&1 & pids+=($!); done
status=0
for i in "${!cases[@]}"; do
    if wait "${pids[$i]}"; then echo "ok: ${cases[$i]}"; else status=1; cat "$work/${cases[$i]}.log" >&2; fi
done
[[ "$status" == 0 ]] && echo "END-TO-END TESTS PASSED"
exit "$status"
