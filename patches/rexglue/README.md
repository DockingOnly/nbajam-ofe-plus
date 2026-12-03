# ReXGlue patches

This port builds against the same patched ReXGlue v0.10.0 SDK as
[3on3NHL-recomp](../../../3on3NHL-recomp/patches/rexglue): apply that project's patches
(`0001`–`0015`) first, then the ones here. They are numbered to follow on from NHL's.

```
cd rexglue-sdk
git apply <path-to-this-repo>/patches/rexglue/0016-full-64-bit-arguments.patch
git apply <path-to-this-repo>/patches/rexglue/0017-guest-pointer-lookup.patch
git apply <path-to-this-repo>/patches/rexglue/0018-four-by-three-is-not-widescreen.patch
git apply <path-to-this-repo>/patches/rexglue/0019-guest-lr-on-access-violation.patch
git apply <path-to-this-repo>/patches/rexglue/0020-scaled-mip-copy-bounds.patch
git apply <path-to-this-repo>/patches/rexglue/0021-log-resolve-reads.patch
git apply <path-to-this-repo>/patches/rexglue/0022-hitch-log.patch
git apply <path-to-this-repo>/patches/rexglue/0023-waitable-swap-chain.patch
cmake --build out/build/win-amd64 --target install
```

Rebuild the game afterwards: the patches change SDK headers the generated code includes.

All 14 of NHL's patches are generic: none names NHL or its addresses, they fix the runtime
(input locking, codegen, resolves and readbacks, `WAIT_REG_MEM` waits, presenting, stencil,
texture watches, MSAA, overlays, the `[perf]` log). Ours are generic too. So one patched SDK at
`E:\Dev\rexglue-sdk` builds both ports, and a patch made for either goes into it for both.

| Patch | Symptom without it | Cause |
|---|---|---|
| `0016-full-64-bit-arguments.patch` | Progress never carries over: every launch shows the first-run autosave notice and writes a new `PROGRESS <timestamp>` / `REAL_AI <timestamp>` pair beside the old saves. | System calls read each integer argument as the low 32 bits of its register, 64-bit ones included. The game lists its saves with `XamContentAggregateCreateEnumerator(xuid, ...)`, so the player id `B13EBABEBABEBABE` arrived as `BABEBABE` and the runtime looked for saves of a player that doesn't exist. Arguments are now read whole (8-byte stack slots too); parameters of 32 bits or fewer, pointers included, still see only the low word, as on the console. Affects every import that takes a 64-bit value in a register, mostly XUIDs. |
| `0017-guest-pointer-lookup.patch` | From the main menu, Online Arena (OK) and then Xbox LIVE Party Session, the profile reload brings up "Disc Read Error" (`XamShowDirtyDiscErrorUI`), and OK quits the game. | `ObDereferenceObject` finds an object from a guest pointer by a handle the runtime stores in the object's dispatch header. A content enumerator has no dispatch header, and its own fields (`close_message`, `user_index`) overwrite that stored handle, so the runtime took the enumerator for a new event: it built one over it, wrote the event's handle into the enumerator, and freed the event at once. The game's save task (`sub_8254CBB0`) references and dereferences its enumerator, so its next dereference released whatever object had reused that handle; here a menu file (`mainlogo3.ast`) being read, whose next `NtReadFile` failed with `STATUS_INVALID_HANDLE`. Before treating an unmarked pointer as a new event, the runtime now looks for the object whose guest structure it is. |
| `0018-four-by-three-is-not-widescreen.patch` | A 4:3 video mode (`--video_mode_width=1024 --video_mode_height=768`, or 640x480) still plays the widescreen game: the widescreen intro movie (`EASbrand_eng_HD_W.vp6`) and 1280x720 rendering. | `VdQueryVideoMode` set `is_widescreen` for width × 3 ≥ height × 4, which is true for 4:3 itself. Now it is strictly wider than 4:3. With it the game opens `EASbrand_eng_HD.vp6`, renders at 960x720 and uses its 4:3 layouts. |
| `0019-guest-lr-on-access-violation.patch` | (Diagnostics.) An unhandled guest access violation logs only the address and thread, which doesn't say where in the game it happened. | Also logs the guest `lr` and a few registers. Generated code sets `lr` before every call, so `lr` is the return address of the faulting function's last call: `tools/ppc_dis.py <lr>` shows the code. |
| `0020-scaled-mip-copy-bounds.patch` | With `resolution_scale` 2 or 3, the D3D12 device is removed (`0x887A0001 INVALID_CALL`) about a second into a match's loading screen and the game closes. Menus are fine. | Loading a resolution-scaled texture's mips copies each guest mip, scaled, into the host texture. The loaded mip is `(size >> level) * scale`, but the host texture's mips are halved from the scaled base, `(size * scale) >> level`, and these differ once a guest mip is 1 pixel wide or high: at 2x a 1-row mip is loaded as 2 rows while the host mip has 1. The `CopyTextureRegion` past the edge of the subresource makes the command list's `Close` fail, and executing it removes the device. Scaled mips are now copied with a source box of the host mip's size (as packed mips already were), clamped to what was loaded. Found with the D3D12 debug layer (`--d3d12_debug=true`, which needs Windows' optional Graphics Tools feature). |
| `0021-log-resolve-reads.patch` | (Diagnostics.) Nothing said whether the game reads any resolve result on the CPU, which decides whether `readback_resolve` can stay `none` and whether upscaling needs care with resolves. | With `readback_resolve = full` (deferred, on demand: 0008, 0011, 0014) each resolve result stays inaccessible to the CPU until first touched. `--log_resolve_reads=true` logs each one something on the CPU touches (read or write, the resolve's address and size, and the guest `lr`), and every 36,000 resolves a count of those made lazy, copied at once and touched. The memory data provider callback now says whether the access was a write. |
| `0022-hitch-log.patch` | (Diagnostics.) The `[perf]` log gave a window's worst frame but not what made it long, so the 80–170 ms stalls of the M5 soak couldn't be pinned on anything. | `--gpu_hitch_log_ms=N` logs every frame longer than N ms (`[hitch]`) with what happened during it: the GPU emulation thread's time working, waiting for the game and waiting for the GPU, draws; guest file reads (count, bytes, time, longest); shaders translated, pipelines created, textures loaded and created, render targets and their other pipelines created, shared-memory uploads (bytes and time); guest threads created; and the kernel calls (REX_HOOK imports) that took 0.5 ms or more, by name. The counters live in rexruntime (`rex/perf/hitch.h`) so every module adds to the same ones; kernel calls are timed only while the log is on. Off by default, and with it on a scripted match used the same CPU. |
| `0023-waitable-swap-chain.patch` | On a fixed refresh display (G-SYNC/FreeSync off, or a screen without it) a match runs at 20 fps at 60 Hz and 30 fps at 120 Hz; menus stay at 60. The `[perf]` log shows the GPU emulation thread 80–95% "working" while the host GPU is idle. | The UI repaints on every display refresh, because the SDK's overlays register their ImGui dialogs when created, even while hidden. With the swap chain's queue of presents full, each `Present` waited a whole refresh inside the kernel (`NtDxgkSubmitPresentToHwQueue`), and the emulation's own queue submissions (`ID3D12CommandQueue::Signal`) waited behind it there, separate present queue (`0007`) or not. With variable refresh the present returns at once, so it didn't show. The swap chain is now created with a frame latency waitable object (maximum latency 1) and painting waits on it before it starts, so `Present` no longer blocks. 60.0 fps at 60 Hz and 120 Hz after; unchanged with G-SYNC. |

`0016` was found with help from [openjam](https://github.com/gtteancum/openjam)'s `save_lookup.cpp`,
which works around the same bug inside the game instead.
