# ReXGlue patches

This port builds against the same patched ReXGlue v0.10.0 SDK as
[3on3NHL-recomp](../../../3on3NHL-recomp/patches/rexglue): apply that project's patches
(`0001`–`0015`) first, then the ones here. They are numbered to follow on from NHL's.

```
cd rexglue-sdk
git apply <path-to-this-repo>/patches/rexglue/0016-full-64-bit-arguments.patch
cmake --build out/build/win-amd64 --target install
```

Rebuild the game afterwards: the patches change SDK headers the generated code includes.

| Patch | Symptom without it | Cause |
|---|---|---|
| `0016-full-64-bit-arguments.patch` | Progress never carries over: every launch shows the first-run autosave notice and writes a new `PROGRESS <timestamp>` / `REAL_AI <timestamp>` pair beside the old saves. | System calls read each integer argument as the low 32 bits of its register, 64-bit ones included. The game lists its saves with `XamContentAggregateCreateEnumerator(xuid, ...)`, so the player id `B13EBABEBABEBABE` arrived as `BABEBABE` and the runtime looked for saves of a player that doesn't exist. Arguments are now read whole (8-byte stack slots too); parameters of 32 bits or fewer, pointers included, still see only the low word, as on the console. Affects every import that takes a 64-bit value in a register, mostly XUIDs. |

Found with help from [openjam](https://github.com/gtteancum/openjam)'s `save_lookup.cpp`, which
works around the same bug inside the game instead.
