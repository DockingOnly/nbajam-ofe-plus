# ReXGlue patches

This port builds against the same patched ReXGlue v0.10.0 SDK as
[3on3NHL-recomp](../../../3on3NHL-recomp/patches/rexglue): apply that project's patches
(`0001`–`0015`) first, then the ones here. They are numbered to follow on from NHL's.

```
cd rexglue-sdk
git apply <path-to-this-repo>/patches/rexglue/0016-full-64-bit-arguments.patch
git apply <path-to-this-repo>/patches/rexglue/0017-guest-pointer-lookup.patch
cmake --build out/build/win-amd64 --target install
```

Rebuild the game afterwards: the patches change SDK headers the generated code includes.

| Patch | Symptom without it | Cause |
|---|---|---|
| `0016-full-64-bit-arguments.patch` | Progress never carries over: every launch shows the first-run autosave notice and writes a new `PROGRESS <timestamp>` / `REAL_AI <timestamp>` pair beside the old saves. | System calls read each integer argument as the low 32 bits of its register, 64-bit ones included. The game lists its saves with `XamContentAggregateCreateEnumerator(xuid, ...)`, so the player id `B13EBABEBABEBABE` arrived as `BABEBABE` and the runtime looked for saves of a player that doesn't exist. Arguments are now read whole (8-byte stack slots too); parameters of 32 bits or fewer, pointers included, still see only the low word, as on the console. Affects every import that takes a 64-bit value in a register, mostly XUIDs. |
| `0017-guest-pointer-lookup.patch` | From the main menu, Online Arena (OK) and then Xbox LIVE Party Session, the profile reload brings up "Disc Read Error" (`XamShowDirtyDiscErrorUI`), and OK quits the game. | `ObDereferenceObject` finds an object from a guest pointer by a handle the runtime stores in the object's dispatch header. A content enumerator has no dispatch header, and its own fields (`close_message`, `user_index`) overwrite that stored handle, so the runtime took the enumerator for a new event: it built one over it, wrote the event's handle into the enumerator, and freed the event at once. The game's save task (`sub_8254CBB0`) references and dereferences its enumerator, so its next dereference released whatever object had reused that handle; here a menu file (`mainlogo3.ast`) being read, whose next `NtReadFile` failed with `STATUS_INVALID_HANDLE`. Before treating an unmarked pointer as a new event, the runtime now looks for the object whose guest structure it is. |

`0016` was found with help from [openjam](https://github.com/gtteancum/openjam)'s `save_lookup.cpp`,
which works around the same bug inside the game instead.
