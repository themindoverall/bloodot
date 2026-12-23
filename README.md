# Bloodot — Godot 4.8 games in Blood

`bloodot` lets you write Godot 4.8 classes in **Blood** with no FFI in your game code. See the [architecture design](docs/designs/devex-architecture.md) and the [decision log](docs/decisions/README.md).

## Workspace layout

```text
bloodot/        Runtime library: C shim, engine services, `@derive(bloodot.Class | Signals | Method)`
bridge/         Dev bridge: lets another process inspect, step and restore a running game
client/         The bridge's client, and `play`, with which a test plays the game
cli/            The `bloodot` command, and `e2e.sh`, which tests it on a new project
bindgen/        Generates typed bindings for the whole Godot API, and `verify.sh`, which tests them
demo/           A demo game, laid out like any project: input, drawing and rules in Blood
testbed/        Fixture extensions, Godot projects and the bridge's test driver
```

## Make a game

You need Blood 0.0.19, Clang and Godot 4.8 on your PATH. Build the command once with `blood build bloodot_cli.main -o .bloodot/bloodot`, and put that `.bloodot` folder on your PATH. Then, in any folder:

```bash
bloodot doctor         # what this machine lacks, and what that blocks
bloodot new my-game
cd my-game
bloodot run            # sync, build, import assets, start Godot
```

**On Windows,** build it as `.bloodot/bloodot.exe`, and name Godot's program `godot.exe`: a `.cmd` or `.bat` on the PATH is not found. The verbs work in any shell; this repository's scripts need Git Bash. [ADR-021](docs/decisions/20261222-021-windows.md) says what differs.

| Verb | Does |
|---|---|
| `new <path>` | Creates a project: `sim/` (pure rules), `game/` (Godot classes, no FFI), `tests/` (tests that play the game), `godot/` (yours and the editor's) |
| `sync [--upgrade]` | Writes the glue, the runtime copy, the extension file, and four settings in `project.godot`. A second run changes nothing |
| `check` | `sync`, then `blood check`, then Bloodot's own rules |
| `build [--release]` | `sync`, then builds the library Godot loads |
| `run [--scene S] [--headless] [--timeout SECONDS] [-- GODOT ARGS]` | `build`, then runs the game |
| `test [-k TEXT]` | Builds the game with the dev bridge, then runs every test, also those that play the game |
| `dev [--scene S] [--headless]` | Runs the game, and after each edit restarts it in the same state |
| `doctor`, `guide [topic]` | Checks the machine; prints short topics |
| `gen <game> -o <glue>` | Writes one glue package. `sync` does this for a project |

Every verb but `dev` takes `--json` and then prints one JSON object. Exit codes: `0` success, `1` the game is wrong, `2` the command line or `bloodot.toml` is wrong, `3` a tool is missing or not the locked version, `4` Godot crashed or timed out, `101` Blood code trapped. See `bloodot guide json`.

**After a fresh clone, run `bloodot sync` before any `blood` command.** The glue, the Godot bindings and the runtime packages are not in version control, and Blood does not load a workspace with a missing member.

**Three packages are copied into each project**: the runtime library, the dev bridge and its client, at `.bloodot/bloodot`, `.bloodot/bridge` and `.bloodot/client`. Blood accepts only workspace members inside the project, so a path to this repository is refused. A Git dependency loads, but only if the game package sets `allow_ffi`, which would let game code reach C. `bloodot` finds them next to its own program or in a folder above it, or at `$BLOODOT_HOME`. `bloodot.lock` holds their hash.

## Work on Bloodot

```bash
./build.sh             # generate bindings and glue, check, unit test, build, test in Godot
./build.sh --release
cd demo && ../.bloodot/bloodot run    # play the demo; `test` and `dev` work too
```

**On a fresh clone, run `./build.sh` before any `blood` command.** It writes the Godot bindings, without which Blood cannot load this workspace.

**Demo controls:** left click moves the spring's target, right click pushes it, Space speeds up the orbiter, B reverses it, R resets both.

## Writing a class

Give each class its own namespace:

```blood
namespace game.door

@derive(bloodot.Signals)
pub enum Signals { Opened { by: str } }

@derive(bloodot.Class)
@bloodot.Class(name: "Door", base: "Node2D")
pub struct Door {
    @bloodot.Class(export, hint: "range:0,10,0.1")
    pub speed: f32 = 2.0f32
    pub visitors: Vec<str> = []
}

@derive(bloodot.Method)
pub fn Door.open(mut s: Door, me: bloodot.Me<gd.Node2D, Signals>, by: str) needs { bloodot.Scene, gd.Godot } {
    s.visitors.push(by.clone())
    me.emit(.Opened { by: by.clone() })
}
```

- **Fields** can hold any owned Blood data. Each needs a default. Only fields marked `export` reach Godot.
- **Hooks** are found by name: `enter_tree`, `ready`, `process`, `physics_process`, `exit_tree`, `input`, `unhandled_input`, `draw`. All take `(mut s, me)`; the two `process` hooks also take `delta: f64`, and the two input hooks `event: gd.InputEvent`. `draw` takes `(s, me)`, because drawing cannot change the state.
- **Pure ticks:** if you also write `present(me, frame)` or `present_physics(me, frame)`, the matching tick takes only `(mut s, delta)` and returns the frame. You can then test it without Godot.
- **Properties backed by code** mark the state parameter: `fn Door.get_hp(@bloodot.Method(get: "hp") s: Door) -> i64`.

The game package depends on `bloodot` without `allow_ffi`. After you add or rename a class, hook, method or signal, `bloodot run` updates the glue.

## Calling Godot

`me.node()` is the class's own node. The generated `gd` package holds typed calls for the whole Godot API, with its documentation and default values:

```blood
let node = me.node()
node.set_rotation(0.5)
node.as_node().set_name("door")                      // a method of an ancestor
let editing = gd.Engine.singleton().is_editor_hint()
```

- **Handles** such as `gd.Node2D` do not keep the object alive. Using one whose object is gone traps.
- **`gd.Sprite2D.new()`** returns a node you must add to a parent (`.add_to(..)`) or free. The compiler refuses to forget it.
- **Lists** are `Vec`s: `polygon.set_polygon(points)` takes a `Vec<bloodot.Vector2>`, and `node.get_children()` returns a `Vec<gd.Node>`.
- **A `RefCounted` result** is a `gd.Ref`, which you must release. `gd.hold(event)` takes a reference to an object you only have a handle to.
- **To find a method,** search the source: `grep -rn 'fn Timer\.' .bloodot/gd/src`.

`sync` writes `gd` for the Godot on your machine. In this repository `bindgen/generate.sh` does, and `build.sh` runs it.

## Signals

Every engine signal has a function. Connect it to a derived method of your class:

```blood
pub fn Door.ready(mut s: Door, me: bloodot.Me<gd.Area2D, Signals>) needs { bloodot.Scene, gd.Godot } {
    me.node().signal_body_entered().connect(me.node(), Door.on_body_slot())
}

@derive(bloodot.Method)
pub fn Door.on_body(mut s: Door, me: bloodot.Me<gd.Area2D, Signals>, body: gd.Node2D) needs { bloodot.Scene, gd.Godot } {
    me.emit(.Opened { by: body.as_node().get_name() })
}
```

The derive makes `on_body_slot()`. If the method's arguments are not the signal's, the game does not compile. `gd.signal<(i64, str)>(node, "custom")` names a signal that GDScript declares; those types are checked when it is sent.

A method that returns nothing may be called while its node is busy, for example by a signal the node caused itself. It then runs right after the current call. A method that returns a value is refused in that case, and Godot reports it.

## Calling GDScript

`call`, `get` and `set` reach anything by name, and exchange `bloodot.Variant`s:

```blood
let left = enemy.as_object().call("hit", [bloodot.variant(10i64)]).to<i64>() ?? 0
```

- `bloodot.variant(x)` takes numbers, text, math types, handles, lists and `bloodot.Dict`. `.to<T>()` gives `None` if the value is something else.
- Calling a method that does not exist traps. Ask `has_method` first if you are not sure.
- `gd.object(value)` turns an object inside a `Variant` into a handle, and `gd.cast` finds its class.
- Derived methods, exported fields and signals can use all these types too. For a parameter like `gd.Node2D`, Godot refuses null and objects of other classes; `Option<gd.Node2D>` allows null.

## Using another Blood node

A peer is another node of one of your own classes. You reach its state directly, and the compiler checks every name:

```blood
let orbiter: bloodot.Peer<game.orbiter.Orbiter> = gd.peer_at(me.node().as_node(), "Orbiter")
let _ = orbiter.with { mut o => o.boost(1.25) }      // change it
let .Some(o) = orbiter.read() else { return }        // or copy it
```

Both give `None` if the node is gone, is of another class, was disabled by a trap, or is in the middle of a call. To hear another node's signals, connect them in the scene, or with `gd.signal`. [demo/game/src/demo.blood](demo/game/src/demo.blood) does all of this.

## When Blood code traps

The trap is reported as a Godot error with the Blood source line, and `bloodot run` ends with exit code 101. Signals emitted during that call are dropped, and that node stops responding. Everything else keeps running.

## Controlling a running game

A test can play the real game, step by exact step:

```blood
@tag("godot")
test "the ball bounces off the right wall" {
    provide { std.sys.Host } {
        bloodot_client.play { mut g =>
            let _ = g.client.step_ticks(60u64)?
            let ball: game.ball.Ball = g.client.state("/root/Main/Ball")?
            assert ball.mover.bounces == 1
        }?
    }
}
```

`bloodot test` builds the game from the code as it is now and runs such tests with all others. Each has a Godot of its own. It also fails if Blood code trapped or objects leaked. `bloodot dev` uses the same bridge to carry the state of the game over a restart. See `bloodot guide testing`, `bloodot guide dev` and [ADR-017](docs/decisions/20261222-017-test-and-dev-verbs.md).

Outside a project, `bloodot gen <game> -o <dev glue folder> --bridge --build-hash <hash>` writes glue that includes the dev bridge. Never ship it: a client can call any method in the game. Release glue, made without `--bridge`, contains none of it.

The bridge starts only when the environment names a socket in a private folder and a nonce. `client/` starts a game with a bridge and talks to it:

```blood
let ticks = bloodot_client.with_game(bloodot_client.Launch { project: "path/to/godot" }) { mut g =>
    g.client.step_ticks(60u64)?.physics_ticks    // exactly 60
}?
```

To let tests and `dev` read and restore a class's private state, derive `std.Json` too: `@derive(bloodot.Class, std.Json)`. [ADR-015](docs/decisions/20261222-015-bloodot-bridge.md) has the protocol, the security rules and the limits.

## License

[MIT](LICENSE). `bloodot/csrc/gdextension_interface.h` is from Godot Engine, also MIT, and keeps its own notice.
