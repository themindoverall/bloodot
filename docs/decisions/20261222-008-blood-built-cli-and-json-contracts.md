# ADR 20261222-008: Blood-Built `bloodot` CLI (`bloodot.toml`, Machine-First `--json`, CLI Before MCP)

- **Date:** 2026-12-22
- **Status:** Accepted
- **Related:** [DevEx & Full-Stack Architecture Design](../designs/devex-architecture.md)

## Context
Blood ships first-party `cli` (`@derive(cli.Command)`), `toml`, `watch`, `walk`, `image`, `jsonrpc`, `diff`, `std.json`, and `std.sys.Process`. TOML can be parsed and comment-preservingly edited even when Blood game code fails to compile, whereas there is no public parser for Blood record literals.

## Decision
1. Implement the `bloodot` binary in **pure Blood** using first-party Blood packages, shelling out to `blood --json` for compilation and metadata (never writing a duplicate Blood parser).
2. Use `bloodot.toml` + `bloodot.lock` as the single project manifest, keeping Blood's `workspace.blood` and `package.blood` intact.
3. Provide machine-first `--json` (one JSON object on stdout, child logs captured) and `--jsonl` (streaming events) across every verb, with sorted diagnostics carrying stable `code` and `fix` fields, deterministic exit codes (`0/1/2/3/4/101`), and `--expect-build <hash>` staleness protection.
4. Ship the CLI as the primary product; add an optional thin `bloodot mcp` stdio proxy over the same JSON-RPC bridge only in Phase 3 (enforcing build-hash verification on every call and exposing zero privileged capabilities).

## Alternatives Considered
- Writing the CLI in Python/Rust: rejected to dogfood Blood and avoid adding a second toolchain dependency.
- Making MCP the primary interface: rejected because humans and CI must be able to run and reproduce the exact same commands from a terminal.

## Consequences
- Humans, AI agents, and CI share one uniform command surface and JSON contract.
- `bloodot` itself can be unit-tested using Blood's `MemFs` and process mock layers.
