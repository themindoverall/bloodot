# ADR 20261222-018: Input, Drawing, Peers, and the Demo as a Project

- **Date:** 2026-12-22
- **Status:** Accepted
- **Amends:** [004](20261222-004-derive-driven-opt-in-authoring.md), [013](20261222-013-spine-contract-as-built.md), [015](20261222-015-bloodot-bridge.md)

## Context
The Phase 1 gate asks for the whole interactive demo in Blood. Its input, drawing and on-screen text were still GDScript, because three things were missing: hooks for input and drawing, a way for one Blood class to use another, and a way for a test to press a key.

## Decision

### Hooks
1. **`input` and `unhandled_input` take `(mut s, me, event: gd.InputEvent)`.** `gd.cast` gives the kind of event. The handle is weak: using it after the hook traps, unless something else keeps the event alive. Like ticks, input hooks do not run in the editor.
2. **`draw` takes `(s, me)`, with `s` read-only.** Godot draws again only when asked, so a state change made while drawing would show at some later time or never. `draw` does run in the editor.
3. They use slots 10 to 12, which ADR-013 left free.

### Peers
4. **`gd.peer_at(node, "Orbiter")` is a `bloodot.Peer<Orbiter>`: another node of the game's own class, reached through its state.** `peer.read()` copies the state, and `peer.with { mut o => o.boost(1.25) }` runs a closure on it. The compiler checks names and types, and no value passes through Godot.
5. **Both give an `Option`.** `None` means the node is gone, has another class, was disabled by a trap, or is in the middle of a call. A node is always in the middle of its own.
6. **A trap inside `with` disables both nodes**, because the borrowed state is lost with the call. The runtime reports the second one too.
7. **A peer has no `Me`.** Methods that take one can be called from Godot but not through a peer. State that a tick shows does not need one.
8. **Signals between Blood classes need nothing new.** The scene file connects them to `@derive(bloodot.Method)` functions.

### The bridge
9. **Two new requests, `input.key` and `input.pointer`,** go through Godot's `Input` like a person's, and are handled before the answer. A held game is let go for the event. An unknown key is the error `no_key`.

### The demo
10. **`demo/` is an ordinary project** with its own `workspace.blood`, tested by `bloodot test`. `demo_ext/`, `demo_glue/` and all of the demo's GDScript are gone.
11. **It does not commit `bloodot.lock`**, which holds the hash of the runtime and would change with every edit here.

## Gate result
- `demo/` has no `@export`, no `std.Unsafe`, no `CallCtx` and no GDScript. `Spring.trail` is an owned `Vec`.
- The checks of `verify_headless.gd` are Blood tests now, with new ones for the mouse and the keys.
- The old and the new demo were rendered with the same clicks and keys for 260 frames. Below the line with Godot's version, 259 are equal pixel for pixel. In the other, after R, the new one shows the spring in its new place one frame later.

## Consequences
- `read` copies the whole state, also its lists. For a large state, use `with` and return only what is needed.
- `Scene` has three more functions, so a test layer for it must provide them.
- The text shows Godot's version as `4.8.0`, not `4.8-stable (official)`: `Engine.get_version_info` returns a `Dictionary`, which `gd` does not generate.
- A signal that reaches a node in the middle of a call is still refused and reported (ADR-013).

## Alternatives considered
- **`gd.call(node, "boost", [..])`:** rejected for Blood classes, because a misspelled name would fail only while playing. Calling GDScript from Blood still needs something like it.
- **Typed proxies derived from each method:** rejected. Reading the state and running a closure on it covers the same uses without new names for every method.
