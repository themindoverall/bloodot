# ADR 20261222-001: Three-Ring Capability Isolation (`sim` / `game` / `glue`)

- **Date:** 2026-12-22
- **Status:** Accepted
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
Treating Bloodot as a bare GDExtension binding library forces game authors and AI agents into manual C-style FFI (`@export`, `std.Unsafe`, `CallCtx`), hand-maintained `project.godot`/`.gdextension`/`.tscn` files, and the Godot Editor for routine meta-development.

## Decision
Structure Bloodot as a Blood-native game toolchain organized into three compiler-enforced rings:
- **Ring 0 (`sim/`):** Pure Blood simulation with zero `needs` and zero FFI.
- **Ring 1 (`game/`):** Effectful Blood nodes and scenes declaring explicit `needs { bloodot.*, std.sys.Clock, std.sys.Random, std.Log }` with **no `ffi` block in `package.blood`**.
- **Ring 2 (`glue/`):** Generated thin `cdylib` root holding the only `@export`, `provide { gd.Live }`, and `std.Unsafe` boundary.

## Alternatives Considered
- Keeping `allow_ffi: true` and `ffi.symbols` directly in user game packages: rejected because it weakens Blood's capability isolation and turns every gameplay author into an FFI programmer.

## Consequences
- The Blood compiler statically proves gameplay code cannot reach raw C pointers or `std.Unsafe`.
- Pure simulation packages compile and test in milliseconds under `blood test` without linking or launching Godot.
- Reusing `std.sys.Clock`, `std.sys.Random`, and `std.Log` lets existing Blood libraries work deterministically inside a game.
