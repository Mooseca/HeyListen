<!-- Copyright (C) 2026 Sacrappy -->
<!-- Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md -->

# The game's own CPU frame outside physics: where it goes, and what was cut (GAMECPU1, 2 December 2026)

Worktree `HeyListen-wt\gamecpu`, branch `refactor/game-cpu` (from `refactor/wp3-main`), scratch `E:\OOT\scratch-gamecpu`.
Physics (`engine/native/src/math`, `hl_math.c`, the Havok functions) belongs to the PHYS branch and is only named here to be
left out. No translated code is quoted; functions are named by their guest address and described in words.

## Evidence

- **One all-thread sample of the Market on this PC** (build rf1f, `market-mid` save, scene `market-spin`, map line
  `Market_Child` confirmed, 102 fps, `HOS_SAMPLE_ALL`, 4,277 rounds of every game thread): `gc-s1-mkt.samples.txt`. The three older
  samples of the same build (`rf-s2..s4-mkt`) agree within a point on every figure below; they are pooled where a figure needs
  many samples (the hot-function list). Tools (scratch, not in the repository): `an.py` (reader), `mainsplit.py`, `leaf.py`,
  `hotlist.py`, `order.py`.
- **Times in ms come from the 3050's records** (`chain-gpu-3050.md`: Market, 17.9 ms a frame under the job trace): the main
  thread waits 7.86 ms for the staged fan-outs, 2.66 for the 84-job run, 1.10 for the 8-job pass, sleeps 1.59 in the culling
  loop, runs 4.72 itself. This PC is much faster, so only **shares** of samples are transferable; a share is not a ms on
  the 3050 and the table says which is which.
- The sampler sees a stack 16 frames deep, innermost first: the job of a deep stack is unknown (21 % of the executors' running
  samples), and a leaf in inlined code (write marks, polls, the context's loads) cannot be told from the function around it.

## What the threads do (shares of each thread group's samples, Market)

**Main thread** (all samples, waiting or not): 50.4 % blocked in the staged wait (`Stages::wait`, an event wait) - the 7.86 ms;
8.9 % blocked in the last stage's `await_done` - the 84-job run; 13.8 % running a module job itself while it waits (almost all of
it the graphics module's job 0x80083960: the invalidate / readback wait and the recording copies); 9.6 % in the guest's sleep
poll inside that job (the "culling sleeps"); 7.7 % running other job-group work; **6.0 % its own work outside the job group**
(the 4.7 ms: 2.5 % one frame-level function 0x81222ce0 and the callees under it, 1.1 % 0x809667b0, the rest small); 3.5 % blocked
outside. Of the main thread's own work 40 % is `memcpy` (ucrtbase) inside our command-recording copies
(`nvnCommandBufferEndRecording` flattens a recording, `CallCommands` copies it again into the caller): the main thread's own work is
flat game logic plus these copies; no function other than those holds more than 2.5 % of its samples.

**Executors** (six, 40 % of their samples running): 77 % of running time is translated game code, 5.2 % `spin_until_set`
(the 20 us spin before a queue or event sleep), 2.1 % the native dispatcher's own loop, 1.2 % `obj` (nn handle lookup), then
physics leaves. Jobs by share of running samples: Havok cloth worlds 0x80166100 16.5 %, cloth 0x8016b320 3.5 %, task runner
0x8004fe90 8.0 %, world step 0x803749e0 2.0 % (**physics: 30 %**); **outside physics**: the last stage's jobs 0x800b73d0 13.8 %,
actor stage job 0x800b3ce0 10.0 % (the player's is one instance), late actor stage job 0x83af59c0 6.5 %, 0x800aff80 5.4 %,
0x800c0920 2.7 %, 0x802ca820 2.5 %, the sub-runner 0x80049280 2.5 %, 0x8042b0c0 1.3 %; unknown 21 %.

**Module workers** (five): 72.7 % of their running samples are under the graphics module's job 0x80083960 (readback wait and recording
copies), of which **23 % is the guest's sleep poll** (`sleep_away`); the rest are 0x83b78d80 4.4 %, 0x80435300, 0x83b02960.

**Host leaves under all game threads, outside the physics math** (share of the executors' running samples; ms from the 3050 where
a record exists): floating-point helpers `a64_vfpx_*` and `recomp_fp_estimate` 4.3 % - **but 93 % of those samples are inside the
Havok functions** (callers 0x81c7f880, 0x81c86720, 0x81c7d2e0, 0x81b8c000...), so they are the physics agent's; the non-physics
remainder is 0.1 %. `a64_lookup` (indirect call lookups) 0.5 %, `site_call` 0.3 %, `hos_now_ns` 0.4 %, `mutex_lock` 0.3 %,
`___chkstk_ms` 0.2-0.4 %, vcore waits (`vc_acquire`) 0.5 % (the host counts 75,000 waits of 20-80 us in 5 s, spread over every
thread). Write marks and polls are inline in the translated code and do not show as leaves.

## The ranked table

"Chain" = on the main thread's critical path (ms a frame on the 3050). "Exact" = same results by construction or by check.

| # | What | Size | Cut | Exact | Effort | State |
|---|---|---|---|---|---|---|
| 1 | The staged fan-outs: a chain of barriers, six executors busy 3.82 on average (a stage's width, the dependent jobs), one executor alone for 1.71 ms of the 7.86 ms | 7.86 ms chain | none without changing the game's job graph; the pieces are physics (0.9 ms alone) and the player's job (0.36 ms) | - | large | list scheduling measured nothing (`HL_JOB_LPT`, CHAIN1); the barrier cannot be moved without game semantics. Not done |
| 2 | Translated game code of the non-physics jobs (0x800b73d0, 0x800b3ce0, 0x83af59c0, 0x800aff80, 0x800c0920, 0x802ca820...): 77 % of executor time, flat (no function over 3 %) | every job on the chain scales with it: 5 % faster code is about 0.3 ms of the 7.86 | cheaper code for all of it (table below) | yes | medium | **cuts 1-3 below** |
| 3 | 18.4 % of the running samples sit in functions outside the hot list (compiled at O1, no blocks, no profile); the list is from 10 Nov and the game's hot set moved | 11.5 % of samples are in functions that run often enough to add | hot list refreshed (+877 functions, none named by a patch or gate, none in the physics families) | yes (lifter choice proven by the block lift's own tests) | small | **cut 2** |
| 4 | The 4,500 hottest functions are not packed by the link order of 10 Nov | instruction cache and TLB, unmeasured | link order refreshed from the samples | yes (link order) | small | **cut 3** |
| 5 | The optimiser stops following the context pointer after 5,000 uses; the biggest hot functions use it 10,000-64,000 times (context loads 2,134 against 328 in one) | unmeasured on the chain | limit raised for the hot pieces (`RX_HOT_CAPTURE`, 100000) | yes (compile only) | tiny | **cut 1** |
| 6 | Graphics module job 0x80083960: readback/invalidate wait, 23 % of the module workers' running samples in a 100 us sleep poll, the main thread's culling sleeps 1.59 ms and 8-job pass 1.06 ms | 2.6 ms of the main thread's waits, but spent waiting for the replay | the renderer's pace, not game code | - | - | closed in `memory-classes.md` (1 Dec); not touched |
| 7 | memcpy in recordings: `EndRecording` flattens, `CallCommands` copies again (2.6 % of main thread samples, 3.6 % of module workers') | about 0.4 ms of the main thread's own 4.7 | pass called recordings by reference | exact by the ownership proof below (reference count, expansion at the submit) | medium | **done behind `HOS_NVN_CALL_REF`** (gc2a), 3050 not measured yet |
| 8 | `spin_until_set` 5.2 % of executor running time, `sleep_away` 23 % of module workers | processor time, not chain time | `HOS_SPIN_US` (existing switch) as an A/B arm | yes | none | arm of the 3050 request |
| 9 | Floating-point helpers `a64_vfpx_*`, slow paths | 4.3 % of executors | - | - | - | 93 % inside Havok: the physics agent's |
| 10 | Host overheads in translated code: `a64_lookup` 0.5 %, `hos_now_ns` 0.4 %, `obj` 1.2 %, `mutex_lock` 0.3 %, vcore waits 0.5 % | about 3 % of executor time together | none worth a switch | - | - | looked at, not worth it (below) |

## What was cut (build gc1a)

1. **`RX_HOT_CAPTURE`** (default 100000, was 5000): `nx2/build.py` replaces clang's capture-tracking limit for the hot pieces.
   Compile time only; the earlier experiment (`docs/research/codegen-experiments.patch`, 1) showed 2,134 -> 328 context loads in the
   biggest hot function and was never kept because the chain then was held by the replay. `RX_HOT_CAPTURE=5000` restores the old build.
2. **Hot list refreshed** (`profile/hot_funcs.txt`: 849 -> 1,726 functions): every translated function that is the innermost one of at
   least two running samples of the executors, module workers, main thread or nav-mesh workers, pooled over four Market samples, outside
   the physics roots and families, and not one a patch, gate or native unit names (32 removed). These are lifted as the hot
   functions are (floating-point runs as blocks, context kept) and compiled at O2 together; the profile has no data for them yet.
3. **Link order refreshed** (`profile/hot_order.txt`, `RX_HOT_ORDER` to point a build at another file): the sampled functions
   hottest first, then the old order.

None of the three changes what the game computes; a lift with a bigger hot list changes the text of the functions added, so the gate
hashes of units whose function is now hot would move: no gated function was added (the filter above); the mkg log of the build says which
gates were installed (see the report).

## Looked at and not worth it

- **Floating-point helpers**: outside Havok they are 0.1 % of the executors' running samples.
- **Indirect call lookups, `hos_now_ns`, nn handle lookups, vcore waits**: together about 3 % of executor processor time, spread, none on
  its own over 1.2 %; `obj` already has an index.
- **More virtual cores**: the guest keys per-core data on `GetCurrentCoreNumber` without locks, so two threads on one core number would
  race (#1929); and vcore waits are 0.5 % of executor time.
- **Write marks**: grouped already (155k shared marks for 689k stores), `RX_MARK_BITMAP` measured neutral on the main PC; the marks are inline
  and the sampler cannot see them; not retried without a way to count their cost on the 3050.
- **The recording copy (row 7)**: a recording called into another is copied because the game retires recordings before the caller is
  submitted; referencing it needs a reference count on the flattened copy and the sweep (`sweep_overwritten_copies`). A candidate for a next step,
  worth about 0.4 ms of the main thread's own work.
- **Preserve-none calling convention, polls without the context**: measured neutral in sprint 5 (the chain was held by the replay then); not
  re-measured here.

## Parallelism: why 3.82 of 6

Read from the 3050's trace and the code: the stage is a chain of nine barriers; a fan-out cannot start before the previous one ended
(the Havok stages, then the actor stage jobs, then the cloth worlds, then the late actor jobs), so the width of each fan-out and its longest
job set the time: 12 jobs of 0x800b3ce0 in parallel, then the player's alone with one other (1.3 ms), four cloth worlds of 1-2 ms, then 16 jobs of
0x83af59c0. The virtual cores are not the limit (six vcores for six executors, and a thread that blocks gives its core up; vcore waits are 0.5 %
of executor time). The jobs are not serialised by a lock the samples show (`mutex_lock` 0.3 %). More parallelism needs the game's own job
graph split (the cloth worlds, the player's job) or a stage overlapped with the next, which changes what the game computes in an order the game did not
write: not attempted.

## State at the end of the first session

- Builds: `gc1a` (the three cuts) and `gc0a` (control: the same tree with the old hot list, old order and `RX_HOT_CAPTURE=5000`), both on this PC, about 20 and 13 minutes. Gate lines of the two mkg logs and of the earlier build rf1f are identical (155 lines, 21 functions not gated in all three): no gate hash moved.
- Run on this PC in the Market (windowed, scripted, `Market_Child` map line): both builds play, 95 fps, no crash. A picture comparison could not be made: headless shots of this scene depend on timing, so frames of two runs differ whatever the build; the exactness rests on the cuts being compile-time and lifter-choice only (the block lift is the one already proven for the hot functions).
- Tests (`run_all`): only the known failures plus `tests/test_wb_stamp.py` (a `vk_api.h` / `rx_backend.c` member check in files this branch does not touch).
- Request 01 sent to the 3050 session (A/B gc0a against gc1a, `HOS_SPIN_US=0` third arm, traced rounds); result not read yet.
- Next step: read `C:\OOT\pc3050s-out\gamecpu\01\RESULT.txt`; if gc1a is not slower, keep the cuts; then the recording copy (row 7) or a profile refresh for the new hot functions (RX_PGO=gen build, Market + Field runs, merge).

# Second session (GAMECPU2, 2 December 2026)

## What the executors' samples say about the translated code itself

All figures from the same Market sample (rf1f build, 4,277 rounds), non-physics translated code only: the innermost frame of a running
sample of an executor, module worker or the main thread is in a translated function (8,694 samples of 51,324), and the instruction it
sits on is read in that build's disassembly (the instruction before the sampled address: a sample lands after the one that stalled).
Scripts (scratch): `ipclass.py`, `perjob.py`, `top.py`.

| class of the instruction | share of the samples |
|---|---|
| loads from guest memory (movq / movl / movzbl through the guest base) | **46.4 %** |
| other integer work, prologue pushes | 11.6 % |
| floating-point / vector work | 8.5 % |
| loads of the guest registers from the context (after calls, at entries) | 8.4 % |
| compares and tests | 7.3 % |
| stores to guest memory | 6.2 % |
| stores of guest registers to the context | 3.7 % |
| flag stores (`sete` into the context) | 2.3 % |
| write marks (the store of 1 to a64_dirty, and the shift before it) | 2.7 % |
| calls, jumps, conditional branches, vzeroupper, cmov | about 3 % |

The translated code of the game's CPU frame is **bound by loads from guest memory**: half of the samples wait on a load (the pointer chains of
actors, the job descriptions, the cloth and skeleton data), where everything our lifter adds around them (context stores 3.7 %, flag stores 2.3 %,
context loads 8.4 %, write marks 2.7 %) is 17 % of the samples at the very most, and not a part of it can be removed without a change of
meaning. A perfect elimination of the whole 17 % would be 5 % faster translated code at best: 0.3 ms of the 7.86 ms wait.
(The guest heap is in 4 KiB pages: the data-TLB reach is the obvious second suspect; large pages need the "Lock pages in memory" right, the
owner's decision, see `memory-boundary.md` HOS_LARGE_PAGES.)

### The four jobs, from their samples (share of the job's running samples)

- **0x800b73d0** (13.8 % of executor running time; the last stage's job): a flat list of the game's own objects' update functions
  (0x814f9460 7.3 %, 0x802b9900 5.3 %, 0x814f0620 5.2 %, 0x814efe40 3.6 %, 0x80195aa0 3.0 %...), under a function 0x82c3d740 (96 %) and the
  group runner 0x80df2680 (53 %). No function over 7.3 %.
- **0x800b3ce0** (10.0 %; the actors' job, the player's is one instance): 29.4 % in 0x801d99a0 (the player's body update, with its 36 % inclusive),
  5.7 % in 0x801d7ac0, then a tail under 3.5 % each.
- **0x83af59c0** (6.5 %): 32 % of it is the native math of the physics branch (`model_sphere` 19.0 %, `affine_box` 12.9 %), 27.5 % the native
  dispatcher's loop, 11.9 % in 0x80ba37a0: not ours to cut.
- **0x800aff80** (5.4 %): 14.9 % in the function itself (a 2,228-line function), 6.9 % 0x800cdbe0, 5.7 % 0x800d43d0, 5.3 % 0x800bf7d0, 3.4 % `obj`
  (handle lookups), the rest under 3 %.

### Patterns the lifter could remove, counted in the hot pieces (52 of the hottest functions, 969,000 instructions, build gc1a)

| pattern | share of the instructions | share of the samples | verdict |
|---|---|---|---|
| guest registers stored to the context where the next instruction overwrites them or the ABI says they are dead (x9-x15, flags at a return) | 3.2 % (+ 0.4 % flags) | 3.7 % + 2.3 % | the removal rests on the Arm ABI (caller-saved temporaries are dead at a return), not on a proof: a hand-written helper could return a value in x9; the lifter's own LOCAL_VREGS already trusts it for v16-v31, but the hot functions are lifted with the context text on purpose (the block lift and the profile's shapes). Not done |
| write marks of stores through SP that the kit's rule misses (the pair stores of vector registers: `stp s/d/q` with an SP base, 2,597 sites of 22,000 marked sites in the hot pieces) | 0.8 % all marks | 2.7 % all marks, a tenth of them these | exact (SP is the stack, which the GPU never reads) but about 0.3 % of the time, and it changes the text of every function that has such a store, which moves their gate hashes. Not worth it |
| `vzeroupper` before every call | 0.7 % | 0.0 % | none seen in the samples |
| indirect call lookups (`a64_lookup`) | 2 % of the instructions are calls | 0.3 % | a lookup is a hash probe and a compare; not worth a change |
| the guest base added to every address, 64-bit operations in pieces, switch tables as lookups, tail calls as calls | read in the disassembly of the first job and the samples of the 52 functions: the guest base is folded into the addressing mode (`(%rdi,%rax)`), no sample sits on a piecewise operation or a lookup | - | nothing to remove that the samples show |

No lifter change was made: the table above is the reason, and the gate hashes did not move (the lift of this session is the lift of gc1a).

## The fresh profile (build gc2gen, runs, merge, build gc2a)

- `gc2gen`: `RX_PGO=gen` build of the lift of gc1a (hot list of 1,726 functions; 809 s, the lift 494 s). The gate lines of its mkg log are the 155 of gc1a
  and rf1f: no gate hash moved.
- Four scripted runs on slot leases, keyboard-deaf, each with its save and its map line confirmed: Market (`market-mid`, `market-spin`, Market_Child, 31 fps
  instrumented), Hyrule Field (`hyrule-field`, `hyrule-walk`, HyruleField_Child, 39 fps), Kokiri (`kokiri-village`, `kokiri-idle`, KokiriForest_Child, 51 fps),
  Kakariko (`kakariko-village`, `castle-move`, KakarikoVillage_Child, 42 fps). Counters reset 15 s after play began, written 150 s later (`HOS_PGO`).
- Merged with `llvm-profdata merge -weighted-input` Market 5, Field 4, Kokiri 3, Kakariko 3 (about as many frames each) and the old
  `hookshot_pieces.prof` at 1 (3 of its functions, `f_804f5030` and `f_804e48c0` among them, have another control flow now: their old counters are dropped, the new
  ones kept). Result `profile/hookshot_pieces_gc2.prof`: 4,635 functions (the old: 2,673); the old file is kept and stays the default: a build takes the new one
  with `mkg -Pgo <file>` (`RX_PGO=<file>`).
- gc2a: the same tree as gc1a with that profile.

## The recording copy (HOS_NVN_CALL_REF)

Where the bytes go today: a recording (the records between `BeginRecording` and `EndRecording`) is written into the command buffer's own segment;
`EndRecording` makes a flat copy of it (`flatten`, a prefix and the records; the prefix is 64 bytes now, it was 32) and hands its address to the game as the handle. A
`CallCommands` / `CopyCommands` of a handle copies that copy's records (all but its BEGIN and END) into the caller's segment (`inline_recording`), so the caller's
`EndRecording` copies them again into the caller's own flat copy, and a caller called from a third recording copies them a third time. The
submit (`QueueSubmitCommands`) resolves the deferred binds in the submitted copy in place and gives the handle to the replay, which reads the copy.
Sample of the Market: the memcpy under `CallCommands` is 77 samples of the main thread's 4,277 rounds and 174 of the module workers', under
`EndRecording` 99 and 261: with the rest of the main thread's own work this is the 0.4 ms of the 4.7 ms.

### Who can read or free a flat copy, and until when (the proof the switch rests on)

1. A copy is created only by `EndRecording` (and, with the switch, by the expansion at a submit, below). Its address is the handle; the set of live
   handles (`live_handles`) holds it from `EndRecording` until `release_copies` or the sweep let it go.
2. A copy is let go (`release_copies`: the game added the control memory it was recorded in again; `sweep_overwritten_copies`: the game reused that memory)
   by moving it to the dead list with `after` = the number of submits pushed or held at that time; `free_dead_copies` frees it once the replay has passed `after`.
   Before that point its memory is valid and unchanged for every reader: the replay (which reads copies named by a submit made before the release), the
   callers' `inline_recording` (which runs after `check_handle` found it live), the submit's `resolve_deferred`.
3. The only writer of a flat copy after its creation is `resolve_deferred` (the deferred binds' handle arrays and the UBO check records), at the submit of the
   copy itself. A copy the game only calls is never written; one it also submits has its deferred bind records rewritten at that submit, and those are the
   records the caller's own submit resolves again in its expansion (the old inline copy had them rewritten the same way by the caller's submit).
4. A recording called by reference is read at two moments: the caller's `EndRecording` (it is not read: the 32-byte record is copied, the called records are
   not) and each submit of the caller (the expansion). Between them the called copy can be retired by the game (the console's own rule: a recording may
   be retired before the recording that calls it is submitted; this is why the old code copied at the call).
   The reference count makes that safe: the caller's copy holds one reference per called copy (a table of handles at the end of its allocation); the called
   copy is not freed while its count is not zero, even when it was let go and `after` has passed; it waits in the dead list, outside the scan's first-`after`
   bookkeeping, and the free of the last caller copy that names it (`copy_refs_drop`, in the same pass, repeated until nothing more is freed) releases it.
   A recording begun again or finalised before its End drops the references it took (`refs_abandon`).
5. The expansion allocates its own flat copy (prefix with the bytes and class, the records of the caller with every reference replaced by the called copy's
   records, recursively), puts it on the dead list with `after` = pushed + held + 2 (the submit's own job and one more), and gives its address to the replay in
   place of the caller's handle (also for held submits, whose handle array holds it). Nobody else knows that copy: it is never in the live set.
6. What the replay sees is byte for byte what the old inline copies made (same records, same order, BEGIN, the caller's records with each called
   recording's records between its BEGIN and END, END), except that the called records are read at the submit instead of at the call. The only records
   that can differ between those two moments are the deferred binds, which the submit resolves again anyway (3).
7. The game's accounting (GetCommandMemoryUsed and the control memory used) is the same: the caller adds `pre->inl` of the called copy (its counted bytes,
   with its own references' counted bytes) where the old code added `n - extra`; the 32-byte reference is uncounted (as the draw capture's call marker is).
   `inl` = counted own bytes + the references' `inl`, which for a copy without references is `bytes - 16 - extra`, the old figure.

Held out of the switch (the copies carry records the reference would hide): `RX_VK_DRAW_CAPTURE_LISTS` (its markers sit before the copied records) and
`HL_UBO_CHECK`: with either on, `HOS_NVN_CALL_REF` does nothing.

### What is checked, and what that shows

- `tests/test_nvn_copy_lock.py` (new part): the copy tables' own functions, `flatten`, `expand_into` and `copy_refs_drop` cut out of the source and compiled with
  stubs: three nested recordings (a callee called twice, a caller of callers) made both ways; the expansion is the old stream byte for byte, `xlen` and the
  accounting equal the old figures; a callee kept by a reference outlives the replay's passing and goes with its last caller in the same pass.
- `HOS_NVN_CALL_REF_CHECK=1`: every copy carries a hash of its expanded records computed from its pieces' hashes (own records byte by byte, each
  reference by the called copy's hash and length), and each expansion at a submit is hashed byte by byte and compared. Market on this PC (`market-mid`,
  `market-spin`, `Market_Child` confirmed, gc2a, 80 s): 14,000 expansions made at the submit, 0 differ, no violation line, no crash.

## Request 01 (gc0a against gc1a), read from runs.txt of the 3050 on 2 Dec (RESULT.txt not written yet when this was read)

Market, 4 interleaved rounds, fps: gc0a 50.64 / 50.56 / 50.76 / 50.38, gc1a 51.62 / 51.89 / 51.38 / 51.02: gc1a is above gc0a in every pair (+0.9 on average). Field, 3
rounds: gc0a 42.8 (a cold first run) / 57.4 / 56.1, gc1a 57.8 / 57.7 / 56.1: equal. `HOS_SPIN_US=0` on gc1a, 3 Market rounds: 52.5 / 49.8 / 52.4 against 51.6 / 51.9 / 51.4 for
gc1a itself: inside the noise. gc1a is not slower, the three cuts stay. (The 3050 shows about 51 fps in the Market under this protocol, not the 58 of the earlier records.)

## State at the end of the second session

- Built: `gc2gen` (instrumented, 809 s), `gc2a` (profile `hookshot_pieces_gc2.prof` + the switch, 271 s, hot code only). Gate lines of gc2gen = gc1a = rf1f (155): no gate hash moved.
- Profile file not committed yet (23 MB, beside the old one in `profile/`): to commit if the 3050 finds gc2a not slower than gc1a.
- Run here with gc2a, Market and Field: `HOS_NVN_CALL_REF=1 HOS_NVN_CALL_REF_CHECK=1` 14,000 expansions each, 0 differ; Market fps off/on 105.9/107.0 and 102.8/90.4 (this PC shares its load: no conclusion).
- Request 02 (`E:\OOT\scratch-gamecpuequests.md`, gc2a already copied to `C:\OOT\pc3050s-kitin\gc2a`) was NOT sent: the 3050 session was not reachable by name from this session.
- Next step: send request 02; if gc2a >= gc1a commit the profile and make it the default of `mkg`/builds; if the switch is not slower, default it on after a Field and a Kokiri check round.
