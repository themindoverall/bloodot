# ADR 20261222-020: A Short Path for Plain Calls

- **Date:** 2026-12-22
- **Status:** Accepted
- **Amends:** [014](20261222-014-generated-gd-package-and-gate-result.md), [019](20261222-019-whole-api-signals-and-calls-by-name.md)

## Context
A game that reads and pushes a few hundred physics bodies makes over a thousand engine calls in each tick. An earlier benchmark used 330 Jolt bodies with four calls each: `get_contact_count`, `get_transform`, `get_linear_velocity` and `body_apply_central_impulse`. Bloodot took 45 µs per pass and optimized C# took 18 µs. Both reach Godot through the same `MethodBind::ptrcall`, so the difference was ours: every call went through one general routine that is ready for text, objects, lists and a result of any kind. ADR-019 made that routine slower.

That benchmark also showed that a C function for each of the four methods closes most of the gap. But the cold check is at its limit (ADR-019), so code for each method cannot be generated for the whole API.

## Decision
1. **A method takes the short path if its arguments and result are only plain words:** bool, int, float, enum, flags, the math types and `Rid`, or no result. The generator decides from the signature. There is no list of methods. This covers **11,219 of 15,750** generated methods.
2. **One C function serves them all.** `bloodot_ptrcall_plain` uses the same table of methods as the general call. It passes Godot pointers into Blood's own argument array, and Godot writes the result straight into Blood's array.
3. **`gd.Godot` has three new operations,** by the size of the result: `word` (one word or none), `pair` (two, such as `Vector3`) and `words` (up to eight). They take a `gd.PlainCall`, which only `gd` can build. `call` stays for everything else.
4. **The object is still looked up by its id on every call,** and a freed one still traps. Leaving this check out gained about 3 µs per pass. That is not worth a stale pointer.
5. **A plain result carries no call id.** ADR-014 added the id because an answer to another call could be read as an object. A plain result never holds an object, so a wrong answer from a game's own layer is wrong but not dangerous.

## Measured
Old and new code on the same Ryzen 9 7950X, in turn, with the same benchmark: release glue, headless Godot 4.8, CPUs 0 to 7, 3 processes of 7 rounds of 500 passes.

| | before | now |
|---|---|---|
| 330 bodies, four calls each | 51 µs | 16 µs |
| `set_position` | 43 ns | 20 ns |
| `get_position` | 27 ns | 9 ns |
| cold check, 4 CPUs (lowest of 3) | 3.8 s | 3.7 s |
| library of the benchmark | 387,224 bytes | 387,224 bytes |

This is a loop of calls only, not a game's frame, and it runs without pause, unlike the earlier benchmark. So its times do not compare with the 45 and 18 µs above. C# was not measured again.

`bindgen/verify.sh --timing` repeats the two `position` rows. It also checks that a freed object traps on the short path, both for a write and for a read, and that a layer can record both paths.

## Consequences
- Game code does not change. A project gets this when it upgrades bloodot and generates `gd` again.
- **A layer that implements `gd.Godot` must add the three operations.** To record calls, it forwards all four; `PlainCall.describe` names the method. `Recorded` in `bindgen/probe/game` is an example. No such layer existed in this repository.
- One object or text argument puts a method on the general path. About 1,200 more methods would fit if objects were allowed as arguments.

## Alternatives considered
- **A C function and a service operation for each method:** rejected. In a prototype it took 14 µs per pass where the short path took 16, and each method adds generated code to check.
- **The same for a chosen list of physics methods:** rejected. The next game needs other methods, and someone must keep the list.
- **Only `word` and `words`:** tried. It took about 2 µs more per pass, because reading a `Vector3` moved eight words.
- **One call that reads a body's contacts, transform and velocity:** not tried. It would look the object up once, not three times, but it is an API that Godot does not have.
