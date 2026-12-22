# ADR 20261222-002: Owned Non-`Copy` Instance State via `std.hot` Typed Boxes

- **Date:** 2026-12-22
- **Status:** Accepted
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
The baseline runtime stores `@repr(C) @derive(Copy)` state inline inside Godot's `BloodotInstance` allocation via `std.ffi.Ptr.read<T: std.Copy>`, forbidding `str`, `Vec`, `Map`, `Option`, and owned collections and forcing manual `_pad` fields. `std.Box<T>` in Blood `0.0.19` does not expose `into_raw`.

Live verification in Blood `0.0.19` confirmed that `std.hot.try_box_new<T: std.Storable>(move value: T) -> Result<u64, T>` (with `box_take`, `box_put`, `try_box_lease`, `box_restore`, and `box_drop`) works in both tests and C-driven `cdylib`s.

## Decision
Store a 64-bit generation-tagged, type-checked `std.hot` handle inside a 24-byte C `BloodotInstance` header `{ state_box, object_id, class_id, flags }`. Acquire state via `box_take`/`box_put` (or `try_box_lease`/`box_restore` on hot paths if benchmarks justify it) and destroy state once on `free_instance` via `try_box_into_inner`/`box_drop`.

*(Note: Blood `0.0.19` rejects closures calling trait methods inside generic `with_box_mut` with `block_expand`; `box_take`/`box_put` works cleanly.)*

## Alternatives Considered
- Keeping POD-only inline state: rejected as unidiomatic Blood that blocks normal data structures.
- Building a custom global `Shared<Mutex<Slab<T>>>` registry: rejected because it duplicates verified `std.hot` generation-tagged, type-checked box machinery.

## Consequences
- Custom Godot nodes can hold ordinary owned Blood structs (`str`, `Vec`, `Map`, `Option`, `@derive(std.SoA)`) with zero `@repr(C)` and zero `std.Unsafe` in user code.
- `std.hot`'s native slot table has **65,536 slots**. Bulk populations (thousands of bullets/particles) must live inside one node's `@derive(std.SoA)` world rather than one Godot node per entity.
