# ADR 20261222-017: `bloodot test` and `bloodot dev` as Built

- **Date:** 2026-12-22
- **Status:** Accepted
- **Amends:** [008](20261222-008-blood-built-cli-and-json-contracts.md), [009](20261222-009-four-tier-typed-testing-and-freshness.md), [011](20261222-011-warm-restart-restore-reload.md), [015](20261222-015-bloodot-bridge.md)

## Context
ADR-009 and ADR-011 say what the two verbs must guarantee. Building them settled where the dev build lives, how a test reaches it, and three points where the plan did not fit how Blood and Godot behave.

## Decision

### The dev build
1. **Each project has a second glue package, `.bloodot/dev_glue`, with the bridge in it.** `sync` writes both from one reading of the game. `build` and `run` never compile the dev one.
2. **The dev build runs in a Godot project of its own, `.bloodot/dev/godot`**: links to every entry of `godot/`, with its own `_gen/` and import cache. A test therefore cannot put a library with a bridge where `build` puts the one to ship, and cannot disturb an open editor.
3. **The library's name contains the build hash**, so a new build never overwrites a library that a running game uses.
4. **Every project holds copies of three packages**: `bloodot`, `bridge` and `client`. The client moved out of the CLI into `client/`, because a project's tests need it. The bridge and the client use Blood's `jsonrpc`, so projects have a `package.lock`; `sync` has Blood write it.
5. **`version_drift` ignores the runtime when bloodot runs from a Git checkout.** Whoever works on Bloodot changes it with every edit.

### Freshness
6. **The build hash covers** the lock (Blood, Godot, runtime), the `bloodot` program, and the project's Blood and C files. It leaves out tests and `godot/`, which are not in the library.
7. **The three-way check is:** the hash computed from the sources, computed again after the build, must be the hash that the running game reports from its glue. An edit during the build stops it with `sources_changed`. A game that reports another hash fails the test with `stale_build`.
8. **A game test fails without `bloodot test`** (`no_build`), also if it passed a moment ago.

### Tests
9. **`bloodot test` runs all of the project's tests**, with and without Godot, in one `blood test`. There is no `--tier`. The tag `godot` lets `blood test --skip-tag godot` run the quick ones alone.
10. **Each test has a Godot process of its own**, not a shared one as ADR-009 says. A headless Godot starts in about 0.15 s, tests run in parallel, and no test can spoil another. `--isolate` is not needed.
11. **The leak check is Godot's own.** The game quits, and any object still alive at exit fails the test. This finds nodes, resources and Blood instances alike. Blood code can hardly cause it, since new nodes are linear; GDScript can.
12. **A trap in the game fails the test**, even if every assertion passed.
13. **A failed `assert` ends the test's process at once, without `defer`.** So the bridge has a new variable, `BLOODOT_BRIDGE_ONCE=1`: the game ends itself when its client leaves. A game that hangs cannot do that, so `bloodot test` also kills what is left after the run.
14. **Each game has an empty `user://`**, so tests neither see nor change the player's saves.

### Dev
15. **The old game plays on until the new build is ready.** Then it is held still, its state is read, the new game starts and gets the state, and the old one ends. If the build or the start fails, the old game goes on.
16. **The new game opens the scene the old one was in**: the last child of the root that came from a scene file.
17. **`dev` compares file sizes and times ten times a second** instead of using Blood's `watch`, which would need a grant for FFI, handling of lost events, and care not to react to bloodot's own writes.
18. **Work that would change nothing is skipped.** `sync` reads the game's definitions again only if the build hash or the glue changed. Godot's importer does not run for an edited scene or script, unless the script's class line changed.
19. **`dev` has no `--json`.** It never ends by itself, so one JSON object at the end helps nobody. It needs the `--jsonl` of ADR-008, which does not exist yet.

## Consequences
- On the scaffold, `dev` takes 0.4 s after an edited scene and 2.7 s after edited code, above the 1 to 2 s of ADR-011. Nearly all of the 2.7 s is `blood map` (0.7 s) and `blood build` (1.5 s).
- A project made before this needs the new folders in `workspace.blood`. `sync` stops with `missing_member` and names them.
- The first `bloodot test` or `dev` of a project compiles the bridge and Blood checks more code, which takes some seconds.
- State that Godot holds is not carried over: positions, GDScript variables, nodes added while playing. If a node in the snapshot is missing from the new game, nothing is restored and `dev` says so.
- `ready` runs in the new game before its state is restored.
- If `dev` is killed with SIGKILL, its game stays open.
- Windows needs other links and another socket: see [021](20261222-021-windows.md).

## Alternatives considered
- **Replacing `godot/_gen/bin/libgame.so` for a test and putting it back:** rejected, because a killed test would leave a bridge in the library to ship.
- **Copying `godot/` instead of linking:** rejected. Assets can be large, and an import would not write its settings files back beside them.
- **Counting live objects through the bridge before and after each test:** rejected, because Godot's exit report needs no baseline and names the objects.
