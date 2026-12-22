# ADR 20261222-012: Shared Contract for Multi-Node & `SoA` Thin-Shell Games + Optional Build-Time Procedural Assets

- **Date:** 2026-12-22
- **Status:** Accepted
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
High-density games (thousands of entities) cannot afford one Godot node and one `std.hot` box per entity (65,536 native hot-box slot cap plus per-node FFI overhead). Meanwhile, AI agents building games without DCC tools benefit strongly from reproducible, code-generated sprites, icons, noise textures, and SFX—which Blood's first-party ecosystem (`image`, `svg`, `noise`, `audio.sfx`) already supports.

## Decision
1. **Unified multi-node & thin-shell model:** Support both classic multi-node scenes and pure-Blood `@derive(std.SoA)` worlds (one root node owning the world) through the same `(State, InputFrame, dt) -> Frame` + `present` contract, adding three thin-shell library helpers:
   - Tick-boundary `InputFrame` snapshot (replayable in Tier 0 pure tests).
   - Single-copy bulk `[f32]` → `PackedFloat32Array` bridge.
   - SoA-to-AoS interleaving writer for `RenderingServer.multimesh_set_buffer`.
2. **Optional build-time procedural assets:** Support Blood asset-generator hooks under `bloodot assets` outputting content-hash-cached files + `.import` sidecars + deterministic `.uid`s into `godot/_gen/assets/`. Keep media/audio packages strictly outside the core `bloodot` runtime.

## Alternatives Considered
- Creating a separate ECS framework parallel to Bloodot nodes: rejected to avoid splitting tooling, testing, and input infrastructure.
- Bundling media/shader packages into core `bloodot`: rejected to keep core build footprint lean.

## Consequences
- One clean mental model scales from simple 2D tools to 10,000+ entity simulations.
- AI agents can generate deterministic placeholder and procedural assets from Blood code without leaving the toolchain.
