# ADR 20261222-011: Warm Restart-and-Restore Reload First (In-Process Swap Deferred)

- **Date:** 2026-12-22
- **Status:** Accepted
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
Godot's `.gdextension` `reloadable = true` only operates inside the Godot Editor, not in standalone game runs. Blood's `--emit dylib --state-type` hot-reload path depends on a host built with `--export-rt`, which is not currently listed by `blood build -h`, and `std.hot` notes that values may reference constants from their originating image.

## Decision
Implement `bloodot dev` reload in Phases 1–2 as **warm restart-and-restore**:
1. Watch workspace sources and rebuild a fresh `cdylib`. (Keep the running game alive if compilation fails.)
2. Request a versioned `std.Json` `state.snapshot` at a safe frame boundary (never serializing raw handles, pointers, or connections).
3. Launch the replacement Godot process, restore state via `state.restore`, verify `session.hello` build hash, and retire the previous process.

Defer experimental in-process dynamic library swap (for body-only edits) to Phase 3.

## Alternatives Considered
- Relying on Godot Editor reload: rejected because Bloodot must not require launching the editor.
- Building custom `dlopen` state-migration machinery in Phase 1: rejected as high risk before the vertical slice is proven.

## Consequences
- Delivers a fast (~1–2s), reliable edit→rebuild→restore loop with zero pointer/ABI corruption across structural edits.
