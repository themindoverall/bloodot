# Bloodot Architecture Decision Records (ADRs)

One file per decision, named `YYYYMMDD-NNN-short-slug.md`.
When a decision is replaced, mark its `Status` as `Superseded by <filename>` and create a new dated ADR rather than rewriting history.

See also: [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md).

## Index

| ID | Date | Status | Decision |
|---|---|---|---|
| [20261222-001](20261222-001-three-ring-architecture.md) | 2026-12-22 | Accepted | Three-ring capability isolation (`sim` / `game` / generated `glue`) |
| [20261222-002](20261222-002-std-hot-instance-state.md) | 2026-12-22 | Accepted | Owned non-`Copy` instance state via `std.hot` typed boxes |
| [20261222-003](20261222-003-two-symbol-trampoline-and-trap-firewall.md) | 2026-12-22 | Accepted | Two-symbol single-trampoline FFI boundary & C trap firewall |
| [20261222-004](20261222-004-derive-driven-opt-in-authoring.md) | 2026-12-22 | Accepted | Derive-driven opt-in authoring (`Class`, `Signals`, `Msg`, `Method`) |
| [20261222-005](20261222-005-godot-handle-taxonomy-and-reentrancy.md) | 2026-12-22 | Accepted | Honest Godot handle taxonomy (`Fresh`, `Ref`, weak `gd.*`) & reentrancy policy |
| [20261222-006](20261222-006-full-api-locked-bindgen.md) | 2026-12-22 | Accepted (gated) | Full-API locked Godot bindgen (`gd` package) with Phase 1 benchmark gate |
| [20261222-007](20261222-007-directory-based-godot-ownership.md) | 2026-12-22 | Accepted | Directory-based Godot project ownership (`godot/` committed, `godot/_gen/` generated) |
| [20261222-008](20261222-008-blood-built-cli-and-json-contracts.md) | 2026-12-22 | Accepted | Blood-built `bloodot` CLI (`bloodot.toml`, `--json`/`--jsonl`, CLI before MCP) |
| [20261222-009](20261222-009-four-tier-typed-testing-and-freshness.md) | 2026-12-22 | Accepted | Four-tier test pyramid with typed Blood tests, 3-way build hash & verdict-cache bypass |
| [20261222-010](20261222-010-two-mode-stepping-and-offscreen-rendering.md) | 2026-12-22 | Accepted | Two-mode honest stepping & auto-selected offscreen rendering backends |
| [20261222-011](20261222-011-warm-restart-restore-reload.md) | 2026-12-22 | Accepted | Warm restart-and-restore reload first (in-process swap deferred to Phase 3) |
| [20261222-012](20261222-012-soa-thin-shell-and-procedural-assets.md) | 2026-12-22 | Accepted | Shared contract for multi-node & `SoA` thin-shell games + optional build-time procedural assets |
| [20261222-013](20261222-013-spine-contract-as-built.md) | 2026-12-22 | Accepted | Spine contract as built (amends 002, 003, 004, 005) |
| [20261222-014](20261222-014-generated-gd-package-and-gate-result.md) | 2026-12-22 | Accepted | Generated `gd` package and the Phase 1 gate result (amends 005, 006) |
| [20261222-015](20261222-015-bloodot-bridge.md) | 2026-12-22 | Accepted | BloodotBridge: dev and test channel, exact stepping, state snapshots (amends 010, 013) |
| [20261222-016](20261222-016-games-use-gd.md) | 2026-12-22 | Accepted | Games use the generated `gd` package (amends 007, 008, 013, 014) |
| [20261222-017](20261222-017-test-and-dev-verbs.md) | 2026-12-22 | Accepted | `bloodot test` and `bloodot dev` as built (amends 008, 009, 011, 015) |
| [20261222-018](20261222-018-input-drawing-peers-and-the-demo.md) | 2026-12-22 | Accepted | Input and draw hooks, peers, simulated input, and the demo as a project (amends 004, 013, 015) |
| [20261222-019](20261222-019-whole-api-signals-and-calls-by-name.md) | 2026-12-22 | Accepted | The whole API, typed signals, and calls by name (amends 005, 006, 013, 014, 018) |
| [20261222-020](20261222-020-short-path-for-plain-calls.md) | 2026-12-22 | Accepted | A short path for calls with plain arguments and results (amends 014, 019) |
| [20261222-021](20261222-021-windows.md) | 2026-12-22 | Accepted | Windows: loopback bridge, junctions, and libraries in use (amends 015, 017) |
