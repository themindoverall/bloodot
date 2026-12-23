#!/usr/bin/env bash
# Scaffolds a project outside this repository with the built `bloodot`, builds it and runs it
# headless in Godot. Then breaks copies of it, one way each, and checks what bloodot reports.
# Usage: cli/e2e.sh [path to bloodot]; needs blood, clang, godot, git and python3.
# On Windows, run it in Git Bash; there `python` will do.
# `cli/e2e.sh PATH CASE..` runs only those cases, after the first one.
set -euo pipefail
bloodot="$(realpath "${1:-$(dirname "${BASH_SOURCE[0]}")/../.bloodot/bloodot}")"
work="$(mktemp -d "${TMPDIR:-/tmp}/bloodot-e2e.XXXXXX")"
trap 'rm -rf "$work"' EXIT

windows=false python=python3
case "$(uname -s)" in MINGW* | MSYS*) windows=true python=python ;; esac

# link TARGET LINK: links a folder. Git Bash's own `ln -s` copies.
link() {
    if $windows; then MSYS_NO_PATHCONV=1 cmd /c mklink /J "$(cygpath -w "$2")" "$(cygpath -w "$1")" > /dev/null; else ln -s "$1" "$2"; fi
}

# Lists the games that have this folder on their command line.
games_here() {
    if $windows; then
        HERE="path $(cygpath -m "$PWD")/" powershell -NoProfile -Command \
            'Get-CimInstance Win32_Process | Where-Object { $_.Name -like "godot*" -and "$($_.CommandLine)".Replace([string][char]34, "").Contains($env:HERE) } | ForEach-Object { "$($_.ProcessId) $($_.CommandLine)" }'
    else
        pgrep -af "path $PWD/" || true
    fi
}

die() { echo "FAIL: $*" >&2; exit 1; }

# expect EXIT EXPRESSION ARGS..: runs `bloodot ARGS.. --json`, which must print one JSON object `r`
# that satisfies the Python EXPRESSION.
expect() {
    local want="$1" expression="$2" got=0 out
    shift 2
    out="$(timeout 150 "$bloodot" "$1" --json "${@:2}" 2> stderr.txt)" || got=$?
    [[ "$got" == "$want" ]] || die "bloodot $*: exit $got, not $want: $out $(cat stderr.txt)"
    "$python" -c '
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
    expect 0 '[t["status"] for t in r["tests"]] == ["passed"] * 3' test
    rm stderr.txt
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

# The examples of this topic are not in the files `new` writes.
guide_examples() {
    fresh guide_examples
    "$bloodot" guide godot | sed -n '/^```blood$/,/^```$/{/^```/d;p}' > examples.txt
    [[ "$(grep -c '^pub fn' examples.txt)" == 3 ]] || die "examples: $(cat examples.txt)"
    cat examples.txt >> game/src/ball.blood
    cat > godot/enemy.gd <<'GD'
extends Node
var armor := 0
func hit(damage: int, by: Node2D) -> int:
	return 100 - damage + armor if by.name == "Ball" else 0
GD
    sed -i 's|^\[gd_scene format=3\]|[gd_scene format=3]\n\n[ext_resource type="Script" path="res://enemy.gd" id="1"]|' godot/scenes/main.tscn
    printf '\n[node name="Enemy" type="Node" parent="."]\nscript = ExtResource("1")\n' >> godot/scenes/main.tscn
    sed -i 's/^    s.start_at(me.node().get_position())$/&\n    Ball.start_timer(me)\n    if me.node().as_node().get_node("..\/Enemy") is .Some(enemy) { bloodot.Scene.print("left ${hit(enemy, me.node())}") }/' game/src/ball.blood
    expect 0 '"left 93" in r["output"] and "[Ball] 0 bounces" in r["output"] and "ERROR" not in r["output"]' \
        run --headless --timeout 60 -- --fixed-fps 60 --quit-after 45
}

# The glue made before still names the old class.
renamed_class() {
    fresh renamed_class
    sed -i 's/\bBall\b/Orb/g' game/src/*.blood tests/src/*.blood
    expect 0 'r["classes"] == ["game.ball.Orb"] and "glue/src/glue.blood" in r["changed"]' check
}

compile_error() {
    fresh compile_error
    sed -i 's/{ s.mover.bounces }/{ "many" }/' game/src/ball.blood
    expect 1 'any(d["path"] == "game/src/ball.blood" and d["line"] for d in r["diagnostics"])' check
    expect 1 'r["artifact"] is None and any(c.startswith("blood:") for c in codes)' build
    echo 'pub fn oops( {' >> game/src/ball.blood
    expect 1 'codes[0] == "blood:syntax_error" and all(d["path"].startswith(("game/", "tests/")) for d in r["diagnostics"])' check
}

missing_godot() {
    fresh missing_godot
    local path="" dir
    while read -r dir; do [[ -e "$dir/godot" ]] || path+="${path:+:}$dir"; done < <(tr ':' '\n' <<< "$PATH")
    # Blood may share a folder with Godot, so it gets one of its own.
    mkdir "$work/tools"
    if $windows; then path="$(dirname "$(command -v blood)"):$path"; else ln -s "$(command -v blood)" "$work/tools/blood"; fi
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
    mv .bloodot/bloodot "$work/linked" && link "$work/linked" .bloodot/bloodot
    touch "$work/linked/mine.txt"
    expect 2 'codes == ["runtime_is_link"]' sync
    [[ -e "$work/linked/mine.txt" ]] || die "sync deleted a file through a link"
}

# Succeeds once no process has this folder on its command line.
no_game_left() {
    for _ in {1..50}; do [[ -n "$(games_here)" ]] || return 0; sleep 0.1; done
    die "a game still runs: $(games_here)"
}

failing_game_tests() {
    fresh failing_game_tests
    # An image inside a linked folder has to be imported for the dev project too.
    mkdir godot/art
    base64 -d > godot/art/dot.png <<< iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==
    cat >> game/src/ball.blood <<'BLOOD'

@derive(bloodot.Method)
pub fn Ball.trap(s: Ball) -> i64 {
    let none: Vec<i64> = []
    none[s.mover.bounces.to_u64() + 7u64]
}

@derive(bloodot.Method)
pub fn Ball.hang(s: Ball) -> i64 {
    let n = s.mover.bounces
    while n >= 0 { n = (n + 1) % 1000 }
    n
}
BLOOD
    cat > tests/src/more_tests.blood <<'BLOOD'
namespace tests.more

const BALL: str = "/root/Main/Ball"
const LOADER: str = "/root/Main/Loader"

test "assertion" {
    provide { std.sys.Host } {
        bloodot_client.play { mut g =>
            let ticks = g.client.step_ticks(3u64)?.physics_ticks
            assert ticks == 4u64
        }?
    }
}

test "missing node" {
    provide { std.sys.Host } {
        bloodot_client.play { mut g =>
            let _: game.ball.Ball = g.client.state("/root/Main/Bat")?
        }?
    }
}

test "trapped" {
    provide { std.sys.Host } {
        bloodot_client.play { mut g =>
            let _ = try { g.client.call(BALL, "trap", [])? } catch { bloodot_client.BridgeError { .. } => std.json.Value.Null }
        }
    }
}

test "leaked" {
    provide { std.sys.Host } {
        bloodot_client.play { mut g => let _ = g.client.call(LOADER, "leak", [])? }?
    }
}

test "leak allowed" {
    provide { std.sys.Host } {
        bloodot_client.play_with(bloodot_client.Play { allow_leaks: true }) { mut g => let _ = g.client.call(LOADER, "leak", [])? }?
    }
}

@timeout(ms: 3000)
test "hung" {
    provide { std.sys.Host } {
        bloodot_client.play { mut g => let _ = g.client.call(BALL, "hang", [])? }?
    }
}

test "image" {
    provide { std.sys.Host } {
        bloodot_client.play { mut g =>
            let args = [std.json.Value.parse("\"res://art/dot.png\"")?]
            let found = g.client.call(LOADER, "found", args)?
            assert found.as_bool() == Option.Some(true)
        }?
    }
}
BLOOD
    cat > godot/loader.gd <<'GD'
extends Node
func found(path: String) -> bool:
	return load(path) is Texture2D
func leak() -> void:
	Timer.new()
GD
    cat >> godot/scenes/main.tscn <<'TSCN'

[node name="Loader" type="Node" parent="."]
TSCN
    sed -i 's|^\[gd_scene format=3\]|[gd_scene format=3]\n\n[ext_resource type="Script" path="res://loader.gd" id="1"]|; $a script = ExtResource("1")' godot/scenes/main.tscn
    cat > "$work/failures.py" <<'PY'
import os
def ok(r):
    status = {t["name"]: t["status"] for t in r["tests"]}
    told = {d["message"].split("\n")[0]: d for d in r["diagnostics"]}
    want = {"assertion": "3 != 4", "missing node": "no_node: ", "trapped": "blood_trap: ", "leaked": "leak: still alive when the game ended: Timer:"}
    for name, text in want.items():
        d = told["tests.more." + name]
        assert text in d["message"], d["message"]
        assert name == "missing node" or os.path.exists(d["message"].split("game log: ")[1].split("\n")[0]), "no log"
        assert d["path"] is None or d["path"].startswith("tests/"), d
    d = told["tests.more.assertion"]
    assert (d["path"], d["line"]) == ("tests/src/more_tests.blood", 10), d
    passed = sorted(n for n, s in status.items() if s == "passed" and n.startswith("tests"))
    assert passed == ["tests.more.image", "tests.more.leak allowed", "tests.the ball bounces off the right wall"], status
    assert status["tests.more.hung"] == "failed", status
    return True
PY
    before="$(sha256sum godot/_gen/bin/*)"
    expect 1 '(sys.path.insert(0, "..") or __import__("failures").ok(r))' test
    no_game_left
    [[ "$(sha256sum godot/_gen/bin/*)" == "$before" ]] || die "test changed the library that build made"
    ! grep -qa BLOODOT_BRIDGE godot/_gen/bin/* || die "the game's own library holds a bridge"
    grep -qa BLOODOT_BRIDGE .bloodot/dev/godot/_gen/bin/* || die "the dev library holds no bridge"
    # It passed a moment ago, and must not pass from Blood's cache without a fresh build.
    ! blood test -k "right wall" > plain.txt 2>&1 || die "plain blood test passed"
    grep -q 'no_build: .*`bloodot test`' plain.txt || die "plain blood test: $(cat plain.txt)"
    expect 0 'len(r["tests"]) == 1' test -k "right wall"
    expect 2 'codes == ["no_tests"]' test -k "no such test"
    echo 'pub fn oops( {' >> tests/src/more_tests.blood
    expect 1 'codes[0] == "blood:syntax_error"' test
}

# Runs `dev` until the file `stop` appears, and then ends it the way a user would: with Ctrl-C.
# On Windows only a program in the same console can press that, and it reaches every program
# there, so this one gets a console of its own.
dev_until_stopped() {
    if $windows; then
        cat > "$work/console.py" <<'PY'
import os, signal, subprocess, sys, time

if sys.argv[1] == "own":
    hidden = subprocess.STARTUPINFO(dwFlags=subprocess.STARTF_USESHOWWINDOW, wShowWindow=0)
    args = [sys.executable, sys.argv[0], *sys.argv[2:]]
    sys.exit(subprocess.run(args, creationflags=subprocess.CREATE_NEW_CONSOLE, startupinfo=hidden).returncode)
signal.signal(signal.SIGINT, lambda *_: None)
with open("dev.txt", "wb") as out:
    dev = subprocess.Popen([sys.argv[1], "dev", "--headless"], stdout=out, stderr=subprocess.STDOUT)
while dev.poll() is None and not os.path.exists("stop"):
    time.sleep(0.1)
if dev.poll() is None:
    os.kill(0, signal.CTRL_C_EVENT)
try:
    sys.exit(dev.wait(20))
except subprocess.TimeoutExpired:
    dev.kill()
    sys.exit("dev did not end after Ctrl-C")
PY
        "$python" "$(cygpath -m "$work/console.py")" own "$(cygpath -m "$bloodot")"
        return
    fi
    "$bloodot" dev --headless > dev.txt 2>&1 &
    local dev=$!
    while [[ ! -e stop ]] && kill -0 "$dev" 2> /dev/null; do sleep 0.1; done
    kill -TERM "$dev" 2> /dev/null || true
    wait "$dev"
}

dev_keeps_state() {
    fresh dev_keeps_state
    sed -i 's/= 600.0f32/= 9000.0f32/; s/me.emit(.Bounced { count }) }/me.emit(.Bounced { count }); bloodot.Scene.print("A ${count}") }/' game/src/ball.blood
    touch dev.txt
    dev_until_stopped &
    local dev=$!
    trap 'touch stop; wait $dev || true' EXIT
    # saw COUNT PATTERN: waits until that many lines match.
    saw() {
        for _ in {1..300}; do [[ "$(grep -c "$2" dev.txt)" -ge "$1" ]] && return 0; sleep 0.1; done
        die "no $1 x $2: $(grep -v '^[AB] ' dev.txt)"
    }
    saw 1 "running build"
    saw 9 "^A "
    sed -i 's/"A \${count}"/"B ${count}"/' game/src/ball.blood
    saw 1 "kept the state of 1 nodes"
    saw 3 "^B "
    local last_a first_b
    last_a="$(grep '^A ' dev.txt | tail -1 | cut -c3-)"
    first_b="$(grep '^B ' dev.txt | sed -n 2p | cut -c3-)"
    ((first_b > 9 && first_b <= last_a + 3)) || die "the count went from $last_a to $first_b"
    # A mistake leaves the game running, and correcting it goes on from there.
    cp game/src/ball.blood good.txt
    echo 'pub fn oops( {' >> game/src/ball.blood
    saw 1 "the last good build plays on"
    local count
    count="$(grep -c '^B ' dev.txt)"
    saw $((count + 3)) "^B "
    cp good.txt game/src/ball.blood
    saw 2 "kept the state of 1 nodes"
    # A scene counts as an edit; a test does not.
    echo >> tests/src/main_tests.blood
    sed -i 's/Vector2(576, 324)/Vector2(576, 300)/' godot/scenes/main.tscn
    saw 3 "kept the state of 1 nodes"
    sleep 1
    [[ "$(grep -c "running build" dev.txt)" == 4 ]] || die "restarts: $(grep bloodot dev.txt)"
    touch stop
    wait "$dev" || die "dev ended with $?"
    trap - EXIT
    no_game_left
}

scaffolds_and_runs
echo "ok: scaffolds_and_runs"
cases=(clean_clone guide_examples renamed_class compile_error missing_godot bad_toml trap_and_timeout user_edits_survive linked_runtime
    failing_game_tests dev_keeps_state)
[[ $# -lt 2 ]] || cases=("${@:2}")
pids=()
for c in "${cases[@]}"; do (set -e; "$c") > "$work/$c.log" 2>&1 & pids+=($!); done
status=0
for i in "${!cases[@]}"; do
    if wait "${pids[$i]}"; then echo "ok: ${cases[$i]}"; else status=1; cat "$work/${cases[$i]}.log" >&2; fi
done
[[ "$status" == 0 ]] && echo "END-TO-END TESTS PASSED"
exit "$status"
