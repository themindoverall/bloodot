# ADR 20261222-015: BloodotBridge, the Dev and Test Channel

- **Date:** 2026-12-22
- **Status:** Accepted
- **Amends:** [010](20261222-010-two-mode-stepping-and-offscreen-rendering.md), [013](20261222-013-spine-contract-as-built.md)
- **Builds on:** [003](20261222-003-two-symbol-trampoline-and-trap-firewall.md), [009](20261222-009-four-tier-typed-testing-and-freshness.md), [011](20261222-011-warm-restart-restore-reload.md)

## Context
`bloodot test` and `bloodot dev` need another process to inspect a running game, step it exactly, and save and restore its state. The design names the methods and the two modes. It leaves open where the server lives, how it stays out of release builds, how a class offers its state, and how values and errors look on the wire.

## Decision

### Where it lives
1. **The server is Blood, in its own package, `bridge/` (`bloodot_bridge`).** Parsing hostile input in Blood cannot corrupt memory, and `jsonrpc`, `std.json`, `std.sys.Unix` and `std.hot` already do most of the work. `bridge_c.c` holds only what Blood cannot say: variant calls, the main-loop callbacks, and the event log, which Godot's logger writes from any thread.
2. **Only dev glue depends on it.** `bloodot gen --bridge` adds the dependency, two calls, and the state arms. Without the flag the glue names nothing of the bridge, so the linker never sees it. **A release verb must run `gen` without `--bridge`; `blood build --release` on dev glue still contains the bridge.** `build.sh` proves the absence: it looks for six strings in both libraries, and runs the same scene with release glue and the bridge's variables set.
3. **The runtime has a small host seam**: an observer for traps and signals, a list of live instances, and a way to run a state slot. Nothing in the runtime calls it. The instance header of ADR-013 grew the two list links.

### Starting
4. **It starts only when the environment asks**, with `BLOODOT_BRIDGE_SOCKET` (absolute) and `BLOODOT_BRIDGE_NONCE` (16 or more characters). `BLOODOT_BRIDGE_MODE` is `interactive` (default) or `deterministic`, and `BLOODOT_BRIDGE_LEASE_MS` defaults to 30000. Without the first two, no class, callback or logger is registered. A bad value ends the game with `bridge_config`, because whoever set it is waiting for a socket. The editor never starts it.
5. **The socket's folder must deny group and others**, the socket is 0600, and it is removed on exit. One client is served at a time; others wait.
6. **`session.hello` with the nonce comes first.** Anything else, or a wrong nonce, is answered `-32001` and hung up on. Before hello a client may send 4 KiB and has 5 seconds. After it, a request may have 8 MiB; a longer one is answered `-32002` and hung up on. Batches are refused.

### Stepping
7. **Deterministic mode parks in Godot's main-loop frame callback**, not at `SceneTree.process_frame` as ADR-010 says. That signal fires before the frame's `_process` calls, so a game parked there has run half a frame. The callback runs after a whole iteration.
8. **The fixed step is checked by its effect.** Godot does not show `--fixed-fps` in `OS.get_cmdline_args()`. After the first frame the bridge compares the frame's delta with the physics rate, and ends the game with `bridge_not_deterministic` if they differ. A step that runs any other number of ticks is an error, `not_exact`.
9. **The first park is after one tick.** `session.hello` reports the counters, so a client counts from there.
10. **The lease counts from the last answered request**, or from the first park, whether or not a client is connected. When it ends, the game prints `bridge_orphaned` and exits with 4 (ADR-008).
11. **Interactive mode polls from a hidden node** (`PROCESS_MODE_ALWAYS`, internal, last in `_process`, first in `_physics_process`) for at most 4 ms per frame. The library adds the node itself, so the project needs no autoload. A step unpauses the tree, counts, and pauses it again. The game then stays held until `time.resume` or until the client leaves, and gets its own `paused` value back. A step of 0 only holds it. Steps report `"exact": false`.

### State
12. **A class opts in with `@derive(bloodot.Class, std.Json)`.** The generator looks for the definition `Json_for_<T>`, so a hand-written `std.Json` impl is not seen. Dev glue then handles three more slots: get, check and set. Each converts a copy, so a trap in one loses no state and does not disable the node.
13. **A snapshot is `{format, version, build_hash, nodes, skipped}`**, with a node's path, class and state. It never holds a pointer, handle or box id. Every live Blood node is in one of the two lists. The reasons for `skipped` are `state_not_supported`, `node_disabled`, `busy`, `not_in_tree`, `trap` and `not_restorable` (the state does not decode again, as with infinity).
14. **A restore checks everything before it sets anything**: version, duplicates, paths, classes, and that every state decodes. It lists all problems in one error. A snapshot from another build is allowed, because warm restart needs it. The answer has `same_build`, the nodes whose fields changed (`adapted`), and the Blood nodes it left alone (`untouched`).

### On the wire
15. **Godot values:** `null`, booleans, numbers, strings and arrays are plain JSON. Anything else is an object with one key, its type: `{"Vector2":[1.0,2.0]}`, `{"Node":"/root/Main"}`, `{"Dictionary":[["key",1]]}`. Types without a short form use Godot's own text. Objects that are not nodes are only `{"Object":"Class"}`.
16. **Errors from the game have code `-32000` and a stable `data.code`**, such as `no_node`, `trap` or `restore_refused`. A trap during `scene.call` or `scene.set` is an error, though Godot itself reports such a call as a success.
17. **Events** (`log`, `trap`, `signal`) are numbered. The last 4096 are kept, and `events.read` says how many were lost. Signals are those that Blood code emits.

## Consequences
- Whoever knows the nonce can call any method of any node, and so can run code as the user. The nonce and the private folder are the boundary, and they protect against other users, not against the same user.
- A snapshot holds Blood state only. Engine properties such as `position`, GDScript variables, physics bodies and random seeds are not in it, so a game that keeps state there continues differently after a restore.
- A field the class marks to be left out of its JSON is reset by a restore, and nothing reports it.
- If the server itself traps, a deterministic game exits with 1 and `bridge_trapped`; an interactive game plays on without a bridge.
- The C shim uses POSIX calls. Windows has another transport: see [021](20261222-021-windows.md).
- `bloodot test` owns the three-way check of ADR-009. This ADR only carries the hash: `gen --build-hash` puts it in the glue, and `session.hello` returns it.

## Alternatives considered
- **Server in C:** rejected, because it would parse untrusted input by hand for no gain in speed.
- **Bridge code inside `bloodot`, switched off in release:** rejected, because a switch can be on by mistake.
- **An autoload in the project:** rejected, because the project would then name a class that release builds lack.
- **Refusing snapshots from another build:** rejected, because `bloodot dev` restores into a new build by design.
