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
owner's decision. Third session: `HOS_GUEST_LARGE`, section "Large pages for the guest window" below; the old `HOS_LARGE_PAGES` of `memory-boundary.md` asks for the whole 512 GB window at once and cannot work any more.)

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


# Third session (GAMECPU3, 2 Dec): large pages for the guest window, and the spin wait

The branch was merged with `origin/main` (render and physics branches; the generated switch documents were regenerated, not merged by hand). Build `gc3a` (the lease wait and the build
took 1,002 s; the lift was not redone by this session: no lifter change, so no gate hash can have moved by anything done here).

## Large pages for the guest window (`HOS_GUEST_LARGE`, off by default)

### How the window is reserved and committed today (read in `engine/host`)

- `reserve_guest` (`hos_main.c`): one reservation of 512 GB (`HOS_GUEST_SPACE`, `MEM_RESERVE`, `PAGE_NOACCESS`) at the fixed host address `A64_HOST_BASE` (16 TB); the default build
  tracks guest stores in software (`A64_WRITE_TRACK`), so the window is not write-watched by Windows. `HOS_GUEST_PAGES=1` (off) instead puts the heap and the address regions over a
  placeholder so that 64 KB granules can be dropped (`hos_guestpages.c`); it needs `HL_MEM_DROP` (off) to drop anything.
- Committed: the system region (`0x01000000`-`0x07000000`, 96 MB) whole at start (`hos_mem_init`, `hos_commit`); the image (`hos_image_base`..`hos_image_end`, 96 MB) at its load; the heap
  (`0x1000000000`, 6,894 MB) and the address regions only where first touched, 64 KB at a time (`HOS_LAZY_COMMIT`, on: `commit_on_touch`, `mkw_glue.c`); and `hos_commit` for what a system
  call is given (a file read, `MapPhysicalMemory`, `AllocateMemoryPages`).
- What reprotects, decommits or discards guest pages, and whether it is on by default. **On**: the cold-page passes of `hl_mem.c` (`HL_MEM_COLD`: `VirtualUnlock` of pages unseen for 10 s,
  pools of flags 24 and 64 and the heaps); the zero-page decommit of pools without CPU access (`hos_memsplit.c` `discard_main`, `HOS_NOACCESS_RAM`); the freed-page discard (`hos_mem.c`
  `discard_pages`, `DiscardVirtualMemory`) and the decommit of `FreeMemoryPages` / `UnmapPhysicalMemory` (the game's own frees); the write-back guard (`vk_memory.cpp` `wbl_guard_arm`,
  `VirtualProtect` `PAGE_NOACCESS` of pages put off, with the lazy write-back). **Off**: `HOS_COLD_WATCH` (1 MB regions read-only), `HL_MEM_DROP` / `HOS_GUEST_PAGES` (granules given
  back), `HL_REGION_KEEP`, `HOS_POOL_TRAP`, `HOS_HEAP_SPLIT_COLD`.
- The Vulkan back end imports guest pages as host-pointer memory: it commits the range first (`vk_memory.cpp`: a `MEM_COMMIT` of the whole range, else a loop over the `MEM_RESERVE` pieces
  only) and the driver then locks them. That a driver accepts a host-pointer import of memory that is already locked and non-pageable is *(inference: not run, see below)*.

### What large pages can and cannot do

Windows large pages (`MEM_LARGE_PAGES`, 2 MB here) are allocated and committed in one call on free address space (not inside an existing reservation), are physical memory at once (commit
charge and RAM, locked, never trimmed), need 2 MB-aligned addresses and sizes, cannot be decommitted, discarded or reprotected in part, and need the account right "Lock pages in memory"
(`SeLockMemoryPrivilege`), enabled in the process token. So the large parts are allocated first and the rest of the window is reserved around them in pieces (a commit, a decommit or a
protect that crosses a piece is refused by Windows); every mechanism above must leave them alone.

What carries the game's loads: the image (the game's globals, singletons, read-only data), the system region (stacks, thread-local blocks) and the heap, whose objects (actors, job
descriptions, skeleton and cloth data) the jobs read. The pools (NVN memory pools) are the GPU's data, written once by the decoder and read by the GPU: not what the translated code loads.
The heap is a mix. The Market at 140 s (`HOS_MEM_SPLIT=140 HOS_MEM_SPLIT_MAP=1`, the map is new in this session; main PC, gc3a, scripted, `market-mid`, `Market_Child` confirmed):
**4,959 MB of the game in RAM, 2,104 MB of it outside pools; of the heap's 2,623 MB resident, 1,789 MB inside pools.** Resident heap pages outside pools, cumulative from the bottom of the
heap: 0 MB in the first 128 MB, 149 MB by +1 GB, 371 MB by +1.5 GB, 608 MB by +2 GB, 749 MB by +2.4 GB, 833 MB by +6.3 GB. The game's own objects are spread over the first 2.4 GB,
interleaved with pools (in about half of the 2 MB chunks of that range there is a pool page), and 90 % of them are below +2.4 GB. So the first 1 GB of the heap holds a fifth of them
(1 GB: 149 MB), 2 GB three fifths to four fifths (608-712 MB). Most of what a large heap part pins is cold or pool memory (94 % of the heap outside pools was not touched in 20 s,
`memory-boundary.md` section 10): the objects the jobs read each frame are a small part of those 833 MB, scattered, which is what makes a 4 KB-page TLB miss.

### The option

`HOS_GUEST_LARGE=1` (off by default; `hos_guestlarge.c`). Parts (`HOS_GUEST_LARGE_PARTS`, default `sys,image,heap`): the system region (96 MB), the image (96 MB) and the first
`HOS_GUEST_LARGE_MB` (default 1024) of the heap. Without the right, or on any failure (no 2 MB frames: error 1450; a part that does not fit; a piece of the window refused) whatever was
done is given back, **one line** says why, and the window is reserved exactly as without the option. `HOS_GUEST_PAGES=1`, `HOS_COLD_WATCH` and `HOS_POOL_TRAP` refuse it with a line (they
reprotect or split by 4 KB pages). With the option off, nothing of it runs: every added test is one load of a zero.
What steps aside for a range that takes in a large part (`hos_gl_overlap`): commits go piece by piece around it (`hos_gl_commit`, from `hos_commit` and the retry of a commit at the limit); the
freed-page discard returns; a freed range is zeroed (`memset`) instead of decommitted (`FreeMemoryPages`, `UnmapPhysicalMemory`, `HL_REGION_KEEP`); `HL_MEM_COLD` does not look at it; the
no-access zero-page thread skips pools that overlap it; the write-back guard does not protect pages of it (as if `VirtualProtect` had refused: those pages are not guarded). Costs: the parts are
resident from the start (192 MB + `HOS_GUEST_LARGE_MB`, locked, in the commit charge), and the cold-page and zero-page savings do not apply to them.
**Not proven, for lack of the right to try: that the driver accepts a host-pointer import of large-page memory** (if it refuses, the back end logs an import failure), and the success path
itself (large pages actually allocated).

### What was proven here (gc3a, main PC; `whoami /priv` lists no `SeLockMemoryPrivilege`; nothing was granted, no policy edited)

- Option **on, right absent**: the log says `mem: HOS_GUEST_LARGE: this account does not hold SeLockMemoryPrivilege ("Lock pages in memory", error 1300): normal pages, as without the option`;
  Market (`market-mid`, `market-spin`, `Market_Child` confirmed) ran 68.5 fps against 67.3 with the option off, 2,338 against 2,281 draws, submit 8.93 against 8.89 ms (this PC shares its
  load: no conclusion on speed, none wanted): the game runs as without the option. `HOS_SPIN_AUTO=1` was on in that run too.

### Check and A/B to run once the owner has granted the right

The right is granted in Local Security Policy > Local Policies > User Rights Assignment > "Lock pages in memory" (add the account), then **log off and on again** (a restart is the sure way: the
token is read at logon). Then, from Git Bash in the machine repository (`E:\OOT\HeyListen`): `bash tools/bench/guest_large_check.sh gc3a` (whoami /priv, then one Market run with the option and 140 s
of play; PASS needs the line `HOS_GUEST_LARGE: on`, play, no commit failure, no access violation; otherwise the log line says why, for instance error 1450 when RAM is too fragmented: restart and
try early). If it passes, the A/B on this PC, then on the 3050 (the right must be granted there too):

1. `bash tools/bench/guest_large_ab.sh gc3a g3 market-mid market-spin 4 - "HOS_GUEST_LARGE=1"`, then the same with `hyrule-field hyrule-walk` (env `GL_RUN=190` while a build is new:
   warm-up). Arms interleaved, each run traced (`HOS_JOBTRACE` at 95 s, 3 s) with the main thread's lines printed; read its three waits (lr `0x80706d40`, `0x802ead44`, `0x80070d5c`) per
   frame, off and on. Variants: `HOS_GUEST_LARGE_PARTS=sys,image` (no heap), `HOS_GUEST_LARGE_MB=2048`, `4096` (RAM-heavy).
2. One all-thread sample per arm (`samp.sh`: `HOS_SAMPLE_ALL`, 20 s in play, same scene and save), read with `ipclass.py` (scratch): the gain should show as a smaller share of samples on loads
   from guest memory (46.4 % today), not as fps on a noisy PC. With 2 MB pages the 1,536-entry second-level TLB of this CPU family covers 3 GB instead of 6 MB.
3. Pictures of the same scene off and on (`shot.sh`), and `HL_DISPATCH_CHECK=1 HL_JOBGROUP_CHECK=1` once: nothing of the game's results can depend on the page size.

## The spin wait (`HOS_SPIN_US`)

### What it does (`nn_os_sync.c` `spin_until_set` / `spin_until_free`, `hos_svc.c` `spin_for_release`)

Before a thread blocks on an nn::os object it looks for up to `HOS_SPIN_US` (default 20 us) at the word it waits for: 16 `_mm_pause` between looks at the clock. Callers: an event wait (and
try-wait), a semaphore acquire, a queue receive with a timeout, a mutex lock (`spin_until_free`: the owner field) and the kernel's mutex hand-over (`svcArbitrateLock`: the mutex word).
Adaptive per object (`spin_misses`: after 4 spins that ended with no change, one wait in 32 spins; per mutex slot in the kernel path). The spinner keeps its virtual core (a guest thread gives
it up only when it blocks, `hos_vcore_away`) and a logical processor for the whole spin. The job dispatcher's polling lane is not one of these (it sleeps ~100 us in a yield loop, `game-waits.md`).
Weight on record: `spin_until_set` is 5.2 % of the executors' running samples (the sample of 1 Dec). Earlier A/Bs: 66.4 fps default against 64.4 for `=0` on the main PC (castle-move, 2-3 runs), 73.8 /
72.9 against 71.9-73.7 (perf-audit, inside the spread), 3050 request 01: 52.5 / 49.8 / 52.4 against 51.6 / 51.9 / 51.4; the lead of 2 Dec on the 3050: 57.2 against 56.4 fps with the GPU time
12.4 -> 10.3 ms, one series.

### Why not spinning could shorten the frame on a 6-core CPU

The 3050's i5-10400F has 6 cores and 12 logical processors, one core kept for the replay (`hos_reserved_cpus`): 5 physical cores for the game's threads. At the frame's fan-outs six executors,
the main thread, module workers, the presenting thread and the renderer's order thread are busy together: more busy threads than physical cores, so a spinner sits on the sibling of a thread that
works and takes issue slots and cache ports from it (`_mm_pause` waits ~140 cycles on this core family but the loop still runs); it also keeps one of the six virtual cores (a runnable guest thread
waits for it) and delays the driver's and the renderer's threads that want the same logical processors. On a CPU with a free physical core per busy thread the same spin lands on an idle sibling and
costs nothing, which would be why the earlier A/Bs on the main PC show nothing. This is a reading, not a measurement: the job trace's `spin` and `vcore` columns (`jobtrace.py`) give the time
spun per thread and the waits for a core.

### The rule, behind a switch (`HOS_SPIN_AUTO=<n>`, off by default; `hos_spin_default_us`, `hos_thread.c`)

When `HOS_SPIN_US` is not set the default spin is 20 us as before. With `HOS_SPIN_AUTO=1` (n = 8) or `=<n>` it is **0 when the PC has fewer than n physical cores for the game** (the PC's physical cores
less the one kept for the replay), else 20 us. n = 8 stands for the game's busy threads that must each have a physical core: the six guest cores, the presenting thread, the order thread. One line in
the log (`threads: HOS_SPIN_AUTO=...: N physical cores for the game, 8 wanted for spinning: waits spin X us`). Seen in the game on this PC (8 cores, one reserved: 7 for the game): 0 us, so the rule
would turn the spin off here too. The 3050 (5 cores for the game) gets 0 us. The default stays 20 us until the 3050 says so: request 03 (`E:\OOT\scratch-gamecpu\requests\03.md`) measures 20 / 0 / 5 / 10 us,
Market and Field, 4 rounds, traced. Adopt the rule as a default if 0 is not worse than 20 in every round pair there and not worse on this PC; if an intermediate value beats both, change the rule's
value instead of 0.


# Fourth session (JOBS1, 2 December 2026): the player's actor job starts late, and a rule that starts it first

## What was measured (job-marked trace, Market, this PC; build ch1b, 336 frames; then jb1a)

- **0x800b3ce0 is a cluster of about 26 jobs a frame** (55 job objects over the window); one object, the same every frame, is the long one (847 us mean here against 140-160 us for the next two): the player's.
  In all 336 frames it **starts at +178 us (median; p10 146, p90 224) after the first of its cluster, with 15 other instances started before it** (p10 12, p90 18), runs 834 us, and ends the cluster. A cluster spans 1,121 us. Started first it would end about 180 us earlier: on the 3050 (job lengths there about 2.2 times these) that is the 0.36-0.4 ms already recorded in `chain-gpu-3050.md`. This is a measurement of the order, not of the frame.
- The cloth worlds (0x80166100) show the same shape: 41 objects, the three longest 700 / 499 / 456 us, the first of them started at +160 us behind 7 others.
- **The wake-ups of the module workers' job 0x83b001c0** (measured here and on the 3050): 1,640 of its 2,014 ms in the window are event waits at the caller address 0x8007fe40 (not an event), each ended by a BaseProcExecutor after it finished a job; the job costs nothing itself.
- Where the player's job spends its samples (the Market sample of 1 Dec, all instances of 0x800b3ce0): 0x801d99a0 29.4 % self, 36.1 % inclusive (44.4 % with its caller 0x801d7ac0). Its samples are spread flat over a 1 MB lifted function (315 samples over 480 two-KB buckets, no bucket over 7 %): it is an interpreter of animation nodes, one path per call, not a loop. A native rewrite would be the whole of a 14,000-instruction function for a function bound by loads of the game's data: **not done, not worth it** against moving the job's start.

## The change (`HL_JOB_LPT`, off by default)

`HL_JOB_LPT` is now a bit field (the dispatcher's own clock keeps a running length for each job object, `JobLen.h`): bit 0 pushes the dependents a finished job readies longest first (the earlier lever, ch1c); **bit 1 pushes a job whose last runs took at least `HL_JOB_LPT_US` (250) us into its level's A ring**, which every executor looks at before the B ring, when it has one runner and may run on any executor (the take from an A ring skips the lane test, so tied jobs are never promoted). The game's rule is kept: a job is pushed only when ready; only which ready job an idle executor takes first changes. `HOS_JOBTRACE` now carries a mark (kind 40) for each job the native dispatcher makes ready, and the dispatcher's report line has `promoted`.

Result in build jb1a (Market, `market-mid`, `market-spin`, `Market_Child` confirmed, runs 2-3 of 4 per arm, 3-second traces): with `HL_JOB_LPT=3` the player's job starts at **+0 us, first of its cluster** in 170, 132 (and 15) frames, against +311 / +364 / +332 us and 14th in the control runs. The stage wait (lr 0x80706d40, ms a frame): control 6.97 / 7.95 / 9.54, `=3` 5.28 / 8.02: **inside this PC's noise** (it ran with other games and a build; fps of the arms 51 / 67 / 66 / 91 / 43: the load moved more than the arms), so the effect on the wait is **not proven here**; the change of the order is. Round 1 of each arm is a cold run, and run B4 never reached play (36 draws), both left out.

Not run: the whole Windows suite after this change (the native dispatch test, `engine/native/tests/dispatch_test.cpp`, was not built here), the four-scene replay check (nothing in this change touches what a job computes; the check that matters is the dispatcher's own `HL_DISPATCH_CHECK`, not run), the Field.
Request for the 3050: `E:\OOT\scratch-jobs\requests\01.md`.

# Fifth session (JOBS2, 3 December 2026): what holds the phases after the player's, and what the barriers cost

Tools: `tools/bench/jobphase.py <trace>` (hand-over stretches, the executors' wake-ups, a phase's span / work / executors busy / ready-to-start, the player's job and the job it waits for). Build jb2a (merge of origin/main 7a6871172 into this branch; the generated switch documents were taken from our side and regenerated). Market (`market-mid`, `market-spin`, `Market_Child` confirmed), this PC, 3-second job traces at 95 s, round 2 of each arm (round 1 is a cold run); the earlier traces of jb1a (`E:\OOT\scratch-jobs\jt-gl-j2-*`) are used where said.

## 1. The player's job and its cloth child (measured)

The job the player's actor job (0x800b3ce0, the longest object) waits for at the event wait of the cloth start (lr 0x80169ee0) is **job function 0x8007f6c0, an object run by 4 to 5 executors at once**; 0x8016b320 is the cloth step the runners execute (the earlier documents name the step, not the job function). Control runs (jb1a 134 runs; jb2a 256 runs, in brackets), medians:

| | us |
|---|---:|
| the player's job, start to end | 988 (776) |
| its cloth job's first runner starts after the player's start | 465 (421) |
| runners (the job's instances) | 4 (5) |
| longest runner / second longest / all together | 393 / 212 / 919 (277 / 161 / 751) |
| the player works after the start, then waits | 160, 247 (110, 168) |
| then works to its end | 105 (66) |

What it shows: **the cloth job does not start late.** All its runners begin within about 10 us of each other, the longest runner starts first or within a few us of it (3 us after the first, median), and the player spends 420-465 us of its own work before the job exists. The wait is, to within the runners' start spread, the longest runner (277-393 us, about 1.7 times the second) minus the 110-160 us the player works meanwhile: 168-247 us a frame. The push of this job is made by the translated code (the push of the job group inside the player's job), which writes no mark, so the exact push time is **not measured**; the start of five executors within 10 us says the push-to-start delay is small (inferred).
So no scheduling rule shortens it: an earlier start would need the player to reach the cloth start earlier (its first 420-465 us are the animation it computes first: inferred from the earlier sample), and the long runner is one world's operators in sequence (inferred, `critical-jobs.md`). Only a faster long runner (a native cloth step: the physics branch) or a different split of the world's work helps. Nothing implemented for this step.

## 2. The phases after it

- **0x80166100 (cloth worlds).** HL_JOB_LPT bit 1 covers it: the three longest objects start at +0 / +6 / +10 us (jb1a, `=3`) against +285 / +208 / +32 us in the control (median, 170 and 144 phases). That the phase ends earlier is **not proven**: the span of the phase per frame is 709-755 us (`=3`) against 802-825 us (control) and 859-868 us (`HL_JOB_HOT` alone) in jb2a, but one arm of two runs each, with the phases cut differently when the long job starts first. What else holds it: after the long worlds (700 / 584 / 529 us of work in the control) the phase has a tail of short dependents (the last-ending object of a phase has 222 us of work and starts at +821 us in the `=3` run).
- **0x8004fe90 (twice a frame, 42-44 pieces).** Measured with the new marks (hooked jobs are now marked when pushed): **a piece starts 3 us after it is made ready (median; p90 17 us)**. The phase spans 664 us for 1,295 us of work, the longest piece 272 us, 0.32 of the six executors busy: so it is not bound by the number of executors, nor by a slow wake-up, nor (as far as the marks show) by a producer: it is bound by the order of its pieces, a dependency chain of pieces 100-270 us long whose length I did not extract (inferred from the idle executors and the immediate starts).
- **0x800aff80 (the 84-job run).** 62,600 marked starts in 3 s; median ready-to-start 27 us, but 30 % wait over 300 us. At the ready time of those, the other executors are in a job (4 of 5 on average), 0.23 per job in the dispatcher's event wait and 0.20 in a queue wait: they wait behind other work, not behind a sleeping executor (measured). What orders them is the A / B rings' first-ready-first order; HL_JOB_LPT does not touch them (one-runner jobs of 30 us). A rule for them would need a length for each, which is in JobLen already; not tried.

## 3. Wake-up latency at the barriers (measured), and the switch `HL_JOB_HOT`

On the control trace: the stretches in which no executor ran a job, 3 to 400 us, total 40 ms of 3 s (1.34 % of the window; 20 a frame, median 5 us, p90 8-9 us, 0.127 ms a frame); the largest pair 0x806a4570 to 0x83ad04e0 (31 us median, 0.04 ms a frame). Longer stretches (the main thread's own work) are 1.26-1.49 s of the 3 s. **The hand-over between phases costs about 0.13 ms a frame here, not tens of us per barrier**; the executors that sleep return within 0.1-7 us of the signal (median). Executors do sleep a lot: 272 blocked event waits a frame.
`HL_JOB_HOT=<us>` (off by default, at most 1000): an executor that finds nothing to take looks at the rings that long (a `_mm_pause` loop, bounded, from its first empty look, again after each sleep) before it sleeps on its wake event; the polling lane is untouched. It changes only when an executor sleeps, not which job runs: the order of jobs is the same rule. Effect in the trace (Market, jb2a, 30 us): blocked event waits **272 a frame (control) to 62-66**, hand-over 0.117-0.123 ms a frame against 0.127-0.149 (control, `HL_JOB_LPT=3`), main thread's stage wait 4.17 (`=3` + HOT), 4.44 (HOT) against 4.23 and 4.26 ms a frame: **inside this PC's noise (305-318 frames in 3 s).** So here it does what it says and gains nothing visible; on the 3050 (5 physical cores for the game) the same spinning may cost, see "the spin wait": request `E:\OOT\scratch-jobs\requests\02.md` decides.

## What was not done

The Windows suite ran after the change (see the commit). Not run: the dispatcher's `HL_DISPATCH_CHECK`, the four-scene replay check (neither switch changes what a job computes: HOT only delays a sleep, the new mark is a trace record), the Field on this PC.
Next step: (1) the 3050's reading of request 02 (HOT, LPT, the hand-over on its traces); (2) for 0x8004fe90, extract the dependency chain (job objects readied by the end of which job) from the marks, now that hooked pushes are marked, and see whether its long pieces wait for a predecessor that could be started sooner; (3) for 0x800aff80, a length rule for its queue; (4) a faster cloth long runner belongs to the physics branch.


# Sixth session (JOBS3, 2 December 2026): what the cloth step is made of, and the first cut

Order: make the long cloth runners cheaper (the player's cloth job 0x8007f6c0 runs the cloth step 0x8016b320; the other worlds run under 0x80166100). Builds: jb3a (the tip plus timing gates and per-kind counters of 0x81b8c000), jb3b (jb3a plus change 1 below), jb3c (jb3b with the cloth timers' hashes fixed), jb3d (jb3c plus change 2). Market (`market-mid`, `market-spin`, `Market_Child` confirmed in every run), this PC (noisy: other games and builds ran beside), runs of 100 s.

## 1. The cloth step, mapped

One call of the player's job root 0x8016b320 steps about **3.3 cloth worlds** (Link's cloth: the world step 0x8016b620 runs 3.28 times a call; the other worlds' job 0x80166100 runs it 1.8 times a call). A world step is the simulate operator driver 0x81b47080, which runs the world's operators in order: the constraint solve 0x81b56de0 (it calls the constraint sets, then collide and solve), the integrate operator 0x81c66a60, skinning 0x81db9a40 and a few small ones.

**HL_MATH_TIME=1 now also times the cloth step's functions** (`cl_timer` in `engine/host/hl_math.c`: gates that call the translated function and count its ticks, inclusive of its callees, by the root that runs it; report lines `hl math time: cloth <root>: <function>: ...`; the gates are on only with HL_MATH_TIME=1 and add two time-stamp reads a call). Build jb3c, Market, one run (`E:\OOT\scratch-jobs\cltable.py` prints the table). Per root call (ticks of this PC's counter, timers included; shares are of the root's inclusive time, so rows nest):

| function (what it is) | calls per root call, player's root | ticks a call | share, player's root | share, other worlds' root |
|---|---:|---:|---:|---:|
| 0x8016b320, the player's cloth job step | 1 | 723,525 | 100 % | |
| world step 0x8016b620 | 3.29 | 216,498 | 98.3 % | 90.5 % |
| simulate operator driver 0x81b47080 | 3.28 | 173,040 | 78.6 % | 77.2 % |
| solve 0x81b56de0 (constraint sets and collide) | 3.28 | 97,895 | 44.4 % | 46.7 % |
| collide and solve 0x81b58720 (its 0x81b57a80 "iterate collidables" 27.3 %, its outer part 0x81b574bc 9.6 %) | 3.28 | 61,671 | 28.0 % | 21.1 % |
| integrate operator 0x81c66a60 | 3.28 | 45,284 | 20.6 % | 21.7 % |
| of it 0x8003d320 and **0x8003dac0** (one function of 3,026 instructions: 105 fused multiply-adds, 20 divisions, 120 compares, 33 indirect calls; 73 % of its samples are its own code) | 3.28 | 33,675 | **15.3 %** | 17.1 % |
| skinning 0x81db9a40 | 3.29 | 19,413 | 8.8 % | 6.6 % |
| 0x81b3a558 | 11.5 | 3,157 | 5.0 % | 3.3 % |
| 0x81cdff40 (under skinning) | 3.29 | 7,896 | 3.6 % | 1.7 % |
| the guard helper 0x85751760 | 44.7 | 384 | 2.4 % | 2.7 % |

(The other worlds' root also waits: 0x80168320, its start / wait of the world step, holds 99.6 % of it: a wait, not work.) The constraint sets (bend, link, bendlink, range, stretch: native since PHYS1 and PHYS2) are what is left of the solve's 44 % outside collide, about 16 % of the player's root.

**Samples** (all-thread, build jb2a, 20 s of play, `E:\OOT\scratch-jobs\clothleaf.py`; 193 samples under 0x8016b320 and 740 under 0x80166100: few, read the shares as plus or minus 4 points). Innermost guest function, share of the root's samples (player's root / other worlds): `0x81b8c000` 19.2 % / 14.5 %; the native constraint kernels (host leaves `run_pass` of bend, `link_apply`, `bendlink_apply`, `range_apply`, `stretch_apply`, the block estimate `Block::rsqrte`, which the sampler's frame walk charges to `0x81b56de0` and `0x81c7f880`) about 26 % / 36 %; `0x81b5a3c0` (collide, mode 1 and what stays translated) 13.0 % / 4.5 %; `0x8003dac0` 4.7 % / 7.2 %. The player's cloth leans on collision more than the other worlds (0x81b8c000 and 0x81b5a3c0 together 32 %), the other worlds on the constraint sets.

## 2. The leaves, ticks a call (HL_MATH_TIME=1, Market, builds jb3a / jb3d; calls of one run each)

| leaf | state | jb3a | jb3d |
|---|---|---:|---:|
| `0x81b8c000` (collide's kernel; **every call in every run is kind 0**, 11.4 candidates a call) | translated | 14,308 | 14,574 |
| bend `0x81c7f880` | native | 47,247 | 39,739 |
| link `0x81c86720` | native | 15,621 | 13,302 |
| bendlink `0x81c7d2e0` | native | 10,428 | 8,668 |
| range `0x81c7bd00` | native | 7,844 | 6,634 |
| stretch `0x81c88940` | native | 5,332 | 4,472 |
| clothbox `0x81b38800` | native, untouched | 3,799 | 4,143 |
| collide mode 0 `0x81b5a3c0`, whole / without `0x81b8c000` | native | 12,046 / 1,858 | 12,389 / 1,943 |
| collide mode 1 | translated | 20,667 | 20,583 |

Total ticks of the run by leaf (calls times ticks, jb3a): `0x81b8c000` 14.0 G, bend 8.7 G, link 6.3 G, collide mode 1 4.6 G, bendlink 3.6 G, collide mode 0 outside its kernel 2.6 G, range 2.6 G, stretch 1.8 G, clothbox 1.3 G. **`0x81b8c000` alone is 31 % of the identified cloth leaf time**, the five constraint kernels together 51 %.

## 3. The first cut: cheaper block checks for the cloth kernels (exact, native by default)

Two changes in what all five constraint units share (`hl/math/Vec.h`, `Cloth.cpp`); no unit is added or removed:

1. **`Block::nans` (NaN carried): Arm's NaN is built only for the lanes the operation uses, and only when there is one.** It used to build Arm's NaN result (about 20 SSE operations: the signalling test, the pick, the quieting) for every operation and select it in where a lane held a NaN; the cloths' particles hold a quiet NaN in their fourth lane, so every operation paid it. Now `n & l` (the lanes the operation is declared to use) is tested once and the work is skipped when it is empty. A NaN in a lane outside `l` keeps x86's result there: the kernels never read those lanes (their uses of the fourth lane are operations with the full mask, which still carry it); the replay check below is the proof. On a standalone benchmark of bend (600 constraints, a quiet NaN in every fourth lane): 202 ns a constraint to 164 ns, same output hash. In the game, ticks a call (jb3a against jb3b): bend 47,247 to 41,306, link 15,621 to 14,205, bendlink 10,428 to 9,186, range 7,844 to 6,889, stretch 5,332 to 4,781: **0.88 to 0.91**.
2. **`Block::rsqrte_b`: the broadcast estimate.** `vinv_sqrt` takes the reciprocal square root of a value broadcast to four equal lanes (every caller builds it from broadcast sums); the estimate used to be looked up four times (a scalar table read a lane, the function-local table's guard each time). Now one lookup, broadcast: exact by construction (the lanes are equal). A vectorised estimate (a gather) was measured and **rejected**: bit-exact over all 2,130,706,432 positive normal inputs, but 2.17 ns a four-lane call against 2.21 ns for the scalar loop (standalone): the lookup is not the cost, the repetition was.

Together (jb3a against jb3d; the untouched `0x81b8c000` reads 14,308 and 14,574 in the two runs, so this PC's speed did not move between them): bend **0.84**, link 0.85, bendlink 0.83, range 0.85, stretch 0.84 of their ticks a call.

**Exactness.** (a) `engine/native/tests/math_test.cpp` passes (the NaN, FZ and give-up cases of every cloth kernel and the fuzz of the block kernels against the scalar `Guard` ones; run with change 1, and again with change 2 before the commit). (b) The replay check (`HL_MATH_CHECK=1 HL_MATH_UNITS=bend,link,bendlink,range,stretch,clothbox`: the translation runs for real, the native result is compared with it, particles and FPSR) on the four scenes with their saves, maps confirmed. Counts below are calls compared, mismatches 0 and FPSR differences 0 and declined 0 everywhere:

| scene (map line) | build | bend | link | bendlink | range | stretch | clothbox |
|---|---|---:|---:|---:|---:|---:|---:|
| Kakariko (castle-move, kakariko-village) | jb3b | 95,152 | 254,855 | 166,070 | 199,270 | 199,270 | 199,457 |
| | jb3d | 21,754 | 58,424 | 39,918 | 45,776 | 45,773 | 45,949 |
| Kokiri village (kokiri-idle, kokiri-village) | jb3b | 90,390 | 203,070 | 134,695 | 149,465 | 149,462 | 149,815 |
| | jb3d | 24,180 | 54,480 | 35,532 | 39,318 | 39,316 | 39,669 |
| Hyrule Field (hyrule-walk, hyrule-field) | jb3b | 99,966 | 207,711 | 143,064 | 157,430 | 157,430 | 157,599 |
| | jb3d | 41,254 | 89,749 | 60,652 | 67,122 | 67,118 | 67,271 |
| Market (market-spin, market-mid) | jb3b | 166,339 | 364,801 | 308,289 | 302,299 | 310,456 | 310,848 |
| | jb3d | 163,936 | 360,469 | 304,346 | 298,870 | 306,868 | 307,261 |

(jb3b: change 1 only; jb3d: both changes. The last report of each run; the jb3d runs of the three first scenes were shorter, the checks' own cost slowing the game. Every call compared was equal: no particle, no FPSR bit differs; none declined.) Total over the eight runs: 0 mismatches in 4.8 million compared calls of the five constraint kernels and clothbox. The scenes' fps with the check on (it runs the translation too): 108 to 131 on this PC.

## 4. What is not done, and the next step

- **`0x81b8c000` (31 % of the leaf ticks, 14,300 ticks a call, translated) is the lever.** Read so far, in my own words: it is called by every mode 0 call of collide, with the collidable's 176-byte record, the candidate list (16-bit particle indices), the two float arrays and the byte the map gives for the collidable. Three bodies by that byte (0, 1, 2); **only 0 is ever taken** (counted: 0.98 to 1.03 million calls a run, none of kind 1, 2 or another), 11.4 candidates a call. A body does a short transform of the record (twelve vector operations), calls `0x81b50724` once, then works the candidates 16 at a time through an unrolled loop (a candidate index list, each index times 16 the particle's offset) and the remainder (n mod 16) through a 15-way jump table into the unrolled tail, one candidate after another. The first tail entry (one candidate) is two floating-point blocks of 22 and 18 operations: the particle minus a reference point, scaled by a vector, summed over the three lanes (a dot product), a difference with a scalar, the particle moved along the scale vector by that amount; then the particle's displacement against its position in the second array, a friction-like term with a factor kept on the frame (sp + 672) and the factor of the call, and the result stored back to the second array: that is a plane contact with friction, per candidate about 40 vector operations of multiply, add, subtract and lane shuffles, no square root, no division, no min / max, no compare. The 16-wide body does the same algebra on four-lane transposes (2,919 vector operations, 211 floating-point blocks in the whole kind 0 body). A native version should cost a few hundred ticks a candidate (the translation spends about 1,250: block entry and exit move 16 registers through the context each time). **Next step**: (1) read the prologue (the lifted lines 1 to 450 of the function in `E:\OOT\gamemap\gen-snapshot`, kind 0: the record transform, the frame slots it fills, `0x81b50724`) and the tail's first entry in full; (2) a driver, `sil`'s pattern (the frame laid out as the guest's, `0x81b50724` called as the guest calls it, declined before the first write for the 16-wide path when n >= 16 and for every kind but 0), the arithmetic on `Block` operations in the guest's order; (3) the replay check by the collide unit's capture (the arrays, the frame, FPSR) on the four scenes; (4) a histogram of n (candidates a call) first: it tells how much of the calls the tail-only version covers (the mean is 11.4, so most calls are below 16).
- **`0x8003dac0` (15 % of the player's root, inclusive; self 73 %)** is the second: one function, not a loop: a general routine under the integrate operator with divisions, conversions and 33 virtual calls: read it before judging (the timers say where, not what).
- Collide mode 1 (20,600 ticks a call, 6 % of the leaf ticks; the families `0x81b5b5c0`, `0x81b5c380`, the loop `0x81b5ace4`), written in `physics-loops.md` 14.4 and 16.4, is still the third.
- The lifter side: the 16-wide body spends 68 ticks a floating-point block, mostly the 16 vector registers each block loads from and stores back to the context (`a64_bk_ld` / `a64_bk_st`: 1,569 and 1,641 of them in the kind 0 body); hot functions keep their context by design (`keep_hot`: their blocks are made from the context's text and the PGO profile is recorded on it), so keeping vector registers in locals across blocks is a lifter project, not a unit. Not started.

## 5. The effect on the long runners (job-marked traces, Market, this PC)

Medians of 3-second job traces at 95 s (`tools/bench/jobphase.py`; `E:\OOT\scratch-jobs\sum.py`), no environment variable: jb3a 5 runs, jb3b 3 runs, jb3d 3 runs (runs that did not reach play, 105 draws a frame, were left out: two of jb3a's):

| | jb3a (control) | jb3b | jb3d |
|---|---:|---:|---:|
| the player's cloth job: longest runner, us | 346 (331 .. 407) | 321 (305 .. 358) | **322** (315 .. 329) |
| the player waits for it, us | 214 (196 .. 245) | 196 (190 .. 211) | **195** (188 .. 196) |
| the player's job, start to end, us | 895 | 851 | 852 |
| cloth phase 0x80166100: longest instance, us | 746 | 685 | 705 |
| cloth phase 0x80166100: span, us | 1,031 | 1,013 | 970 |

The direction is the one the ticks predict (the constraint kernels are about half of a cloth runner: 0.84 of half is 0.92), and the size too (about 7 % of the longest runner, 20 us of 340 on this PC), but **it is not proven**: the arms were not interleaved (the jb3a runs were made at three different times of the evening and the later two are the slowest), 3 against 5 runs, other games and a build ran beside. On the 3050 (request `E:\OOT\scratch-jobs\requests\03.md`, which interleaves A and B) the same ticks are a longer share of a longer runner.

Windows suite (`python -I -B tests/run_all.py`, llvm-mingw first in PATH): 602 passed, 3 failed (the three known: `nx2/test_nup_read_name`, `nx2/test_nup_paths`, `tests/test_renderer_new_handler`), 65 skipped.


# Seventh session (JOBS4, 2 December 2026): the collide step's capsule leaf `0x81b8c000` native

Order: make the cloth step's heaviest leaf native (JOBS3: 31 % of the identified cloth-leaf time, 14,300 ticks a call, a million calls a run, every call of kind 0), then read the integrate operator's `0x8003dac0`, then job-marked traces before and after. Builds: jb4a (the unit with the translated helper called from a frame of its own, switched off), jb4b (the helper's arithmetic native too, the version measured and checked below, switched off by default in that build), jb4c (the same with the unit native by default). Market (`market-mid`, `market-spin`, `Market_Child`), this PC (7800X3D), runs of 100 s; every game run through a slot lease, keyboard-deaf, with its save.

## 1. What the leaf is, and the histogram of its calls

`0x81b8c000` of kind 0 is the **capsule contact** of Havok Cloth's collide step: for each candidate particle in a list, push it out of a segment-with-radius and let its previous position follow the tangential motion with a friction factor (physics-loops.md 35.1 gives the whole specification, read from the instructions). JOBS3's reading ("about 40 vector operations a candidate, no square root, no compare, a jump table into an unrolled tail") was incomplete: the n mod 16 left run a plain loop with a compare and a reciprocal square root; the groups of sixteen compute all their distances first and then take each hit through one of 15 unrolled routines chosen by the hit mask.

Histogram of the candidates a call (the translated leaf, `HL_MATH_TIME=1`, Market, one run, 1.01 M calls, mean 11.5): 1 to 3: 319,801; 4 to 7: 250,690; 8 to 11: 142,941; 12 to 15: 80,270; 16 to 31: 127,764; 32 to 47: 49,183; 48 to 63: 25,042; 64 to 127: 16,553; none of 128 and more. **78 % of the calls have fewer than 16 candidates, but they hold only 31 % of the ticks**: the calls of 16 and more cost 27,900 / 56,700 / 69,200 / 82,300 ticks (by the buckets above) and hold 69 %. A version for n < 16 alone would have covered under a third of the time; the groups of sixteen are native as well.

## 2. The native unit `capsule` (exact, native by default)

`hl::math::capsule_apply` / `capsule_ends` / `capsule_frame` (`engine/native/src/math/Capsule.cpp`), the driver `cap_go` in the gate of `0x81b8c000` (`engine/host/hl_math.c`); the specification and the method are physics-loops.md 34. Bit for bit, by:

- a scalar twin written from the specification and a fuzz in `engine/native/tests/math_test.cpp` (`cloth_capsule`: 400 cases of 1 to 40 candidates, hits and multi-hit groups counted, declines, the end points and the helper's arithmetic);
- the instruction stream itself run on synthetic data by a small interpreter of the AArch64 subset the function uses (local tools in `E:\OOT\scratch-jobs`, not in the repository), against the kernel: about 3,000 cases, about 40,000 hits, no difference (this is how the 15 routines' behaviour for two hits or more was found: **the translated code adds the second hit's friction to the first hit's previous position and leaves the second's unchanged**; the native form does the same);
- the replay check on the four scenes with their saves (`HL_MATH_CHECK=1 HL_MATH_UNITS=capsule`, build jb4b): 345,380 (Kakariko), 286,624 (Kokiri village), 483,830 (Hyrule Field), 1,011,677 (Market) calls compared, **0 mismatches, 0 FPSR differences**, one call declined (a value outside the rules, Kakariko).

Cost (`HL_MATH_TIME=1`, Market, three runs a side interleaved, ticks a call of kind 0 inside the gate): **13,412 translated against 3,660 native, 0.273** (13,568 against 4,324 for jb4a). By size of call: 0.57 for 1 to 3 candidates, 0.40 for 12 to 15, 0.21 for 16 to 31, 0.16 for 32 and more. The whole mode 0 call of collide and solve: 11,895 against 4,857 ticks a call (0.41).

## 3. `0x8003dac0` (15 % of the player's cloth root): read, not rewritten

Scalar code, 3,000 instructions with the out-of-line blocks, called under the integrate operator `0x81c66a60` through `0x8003d320`. It starts with two class checks on its operands, walks an object's flag bytes, and then runs nested loops over a list whose entries it dispatches on a type word through a 12-way jump table: each case chooses one of three float components (negated or not), normalises the resulting vector (a square root, a compare with a threshold, a division, three multiplications) and stores three floats; 32 indirect calls and 27 pairs of calls to two tiny functions (a lock or reference pair) are interleaved. There is no lane structure, no tight loop to carry the time, and its calls are virtual: a native form would be a port of the whole routine with its callees left translated, for a function whose samples (73 % its own) are spread over about three hundred branches. **Not worth it as read**; the step before a decision is an instruction-level profile of where the 73 % sits (the all-thread sampler resolves guest functions, not blocks: it needs the lifted blocks' counters, which the lift's PGO instrumentation has). Not done.

## 4. The effect on the long runners (job-marked traces, interleaved, Market, this PC)

Medians of 3-second job traces at 95 s (`tools/bench/jobphase.py`, `E:\OOT\scratch-jobs\sum.py`), **interleaved A B A B A B on one slot lease** (build jb4b, same hour, Market in play at 2,200 to 2,600 draws a frame and 106 to 113 fps in all six runs, `map: Market_Child`; no `HL_MATH_TIME`, no check). A: every validated unit native except `capsule` (`HL_MATH_UNITS=u2,affine,u1,sphere,u3,sil,support,relxf,bend,link,clothbox,bendlink,range,stretch,collide,subint,solver,rows,rows7,tailcopy,defscan`: the tip before this session); B: the same list with `capsule`.

| | A, capsule translated (3 runs) | B, capsule native (3 runs) | change (medians) |
|---|---:|---:|---:|
| the player's cloth job: longest runner, us | 276.2 / 264.9 / 262.2 (**264.9**) | 212.0 / 210.2 / 210.2 (**210.2**) | **-54.7 us (-21 %)** |
| the player waits for it, us | 169.9 / 165.3 / 161.9 (**165.3**) | 118.4 / 121.6 / 112.4 (**118.4**) | **-46.9 us (-28 %)** |
| the player's job, start to end, us | 784 / 732 / 756 (**756**) | 692 / 654 / 701 (**692**) | -64 us (-8 %) |
| cloth phase 0x80166100: span, us | 748 / 777 / 770 (**770**) | 690 / 690 / 647 (**690**) | -80 us (-10 %) |
| cloth phase 0x80166100: longest instance, us | 584 / 542 / 583 (**583**) | 474 / 512 / 478 (**478**) | -105 us (-18 %) |
| cloth phase 0x80166100: work, us | 2,132 / 2,308 / 2,296 | 1,992 / 2,054 / 1,928 | about -250 us |

Every pair (A1 B1, A2 B2, A3 B3) goes the same way on every row, and no B value is above its A neighbours on the first two rows: the longest runner and the player's cloth wait fall by about a fifth and a quarter on this PC. That is more than the leaf's ticks alone predict (the leaf was about 19 % of the player's root samples: 0.73 of 19 % is 14 % of the root, and the runner is shorter than the root), an inference, not measured: the cache side. The translated leaf touches the guest's particle memory through the register file's loads and stores; the native one reads each particle once. JOBS3's earlier jb3a / jb3d comparison of the constraint kernels (not interleaved) read a 7 % cut of the longest runner; this one is interleaved. **Measured on this PC, 3 pairs, not yet on the PC 3050** (request `E:\OOT\scratch-jobs
equests.md`: one build, the unit off against on, interleaved).

## 5. What is not done, and the next step

- What is saved: (13,412 - 3,660) ticks a call times 1.03 M calls is about 10.0 G ticks of this PC's counter a Market run (the leaf was 14.0 G of JOBS3's 45 G of identified cloth-leaf ticks). Collide mode 1 (about 20,000 ticks a call, translated, 4.6 G a run) and the five constraint kernels (about 19 G a run after JOBS3's cut) are what is left of the cloth leaves, in that order of effort per unit.
- The fixed cost of the capsule leaf (about 1,200 ticks a call, a third of an average call): the gate's two probes and the timers' counters under `HL_MATH_TIME` are part of it; the helper `0x81b50724` is now native inside the driver.
- `0x8003dac0`: an instruction-level profile first.
- Request `E:\OOT\scratch-jobs\requests\04.md` is for the PC 3050 (one build, the unit off against on).

# Eighth session (JOBS6, 3 December 2026): the stage's structure, and a switch that overlaps two phases

Order: find what makes the barriers of the main thread's stage wait (lr 0x80706d40), which phases could run together, and a switch for it. Builds ph1a (edge marks in the job trace), ph1b to ph1e (the switch `HL_PHASE_OVERLAP`). Market (`market-mid`, `market-spin`, `Market_Child` confirmed), this PC, 100 s runs, 3-second job traces at 95 s, every run through a slot lease, keyboard-deaf. No game code is quoted; guest addresses are named and the structure is described.

## 1. Who makes the barriers (measured: 87 frames of edges, build ph1a; and the structures)

- The wait at 0x80706d40 is the module system's job group of the frame function (`0x80706be0`): graph made by `0x80070ea0` from the 54-job description, waited for by `0x80070b20`. One of its jobs runs the actors' stage job `0x83aff1f0` on a module worker; that job makes and runs a second graph (the actors' graph) on the six executors with the stage functions of jobs-boundary.md.
- **The game writes the barriers into the graph itself as sync jobs ("fences", job function `0x83ad04e0`, one job object each, 0x50 bytes apart).** A phase is the set of jobs between two fences: every job of the phase depends on the fence before it, the fence after it depends on every job of the phase, and each fence depends on the fence before it. The stage's order is a total chain of fences with a fan-out of work between each pair. Measured with the new edge records (`JT_EDGE`: the native dispatcher records a finished job's object and each dependent's object): the frame graph has 24 fences (one scheduler's record array, the same 24 records every time, 346 jobs in play); the edges are fence to fence, fence to phase job, phase job to fence, and a few job to job edges inside a phase (a piece readying a later piece).
- **There is no "may run with the previous stage" field.** A job record holds an object, a level, a kind, a lane, an identifier, a hook, a list of dependents, a runner word and a waiting count; a dependent node holds a job and a next. Nothing says a stage may overlap another (read from the structures, checked on the live records by `HL_PHASE_LOG`).

## 2. The stage table (frame graph; fences in address order = time order; counts a frame, Market)

| fences | phase (jobs between) | jobs | what |
|---|---|---|---|
| 1 | 0x800aff80 | 1 | a small helper job between most fence pairs |
| 2 to 3 | actors 0x800b3ce0 | 18, then 7 | two waves; the player's job is in the first |
| 5 to 6 | 0x8074bfc0, 0x82bcf340, 0x805b8be0, 0x80140700 | 6 each | per-lane list runners, short |
| 7 to 8 | cloth 0x80166100 (19), 0x82bcfae0 (6), 0x806a4140; the second physics graph's pieces (0x8004fe90, 0x80048090) run in the same stretch | 56 dependents of fence 7 | the cloth and Havok stretch, about 1.9 to 2 ms here |
| 10 to 12 | late actors 0x83af59c0 | 35, then 8 | 2.3 ms of work, 0.43 to 0.5 ms alone here |
| 13 to 14 | 0x80038b40, 0x82bd0090, 0x80117320 | 6 each | per-lane list runners |
| 18 to 20 | tail 0x83af6150 | 11, then 8 | |
| 23 | end | | |

Around it: the frame starts with a graph holding 0x802ca820 (127 tiny jobs) and the physics graph type A (0x80048090 / 0x8004fe90); a 9-fence graph holds 0x800b73d0 (36, then 7). The physics graphs chain through the 0x80048090 driver jobs on their own scheduler (edge counts in 3 s: 0x80048090 to itself 15,907, 0x8004fe90 to 0x80048090 5,070, 0x80048090 to 0x8004fe90 870), which agrees with the 3050's finding that the driver jobs post the first pieces. **The cloth jobs 0x80166100 are inside the 24-fence graph's 7 to 8 stretch, together with the second physics graph's pieces: they are not a phase of their own** (their spans interleave in the timelines).

## 3. The dependency table (what the game declares, and what the switch showed)

The game declares a total order. What is independent in fact is written nowhere, and I have no read / write set tool (see section 6).

| pair | what the switch does | result | verdict |
|---|---|---|---|
| late actors 0x83af59c0 (fence 10's 87 dependents) with the cloth and Havok stretch: `7>10` | those jobs start with the stretch instead of after it | 100 s of play in every run (7 runs), no crash, no hang; the late jobs start about 2.2 ms after the frame's start instead of 3.5 | not shown dependent, **not proven independent** |
| actors' second wave 0x800b3ce0 (7) with its first (18): `2>3` | wave 2 starts with wave 1 | **crash within 0.1 s of play**: a read through a null pointer (+0x270) in 0x8039b570 on an executor, 2 runs of 2 (alone and with `7>10`): wave 2 uses an object wave 1 makes | **depends** |
| `16>19` (tail) | | ran 100 s, not examined | unknown |

The other pairs (actors with the physics graph before them, cloth with the actors, the tail with the late actors, the helpers with anything) were not tried: unknown.

## 4. The switch `HL_PHASE_OVERLAP=a>b[,c>d]` (off by default; `HL_PHASE_LOG=1` prints the frame graph's fences)

In `Stages::register_workers` (native, before any worker of the stage is started), on graphs of exactly 24 fences: the jobs that depend on fence `b` (fences excepted) depend on fence `a` instead (their dependency node is unlinked from `b`'s list and appended to `a`'s). The fence chain, the waiting counts and the end job are untouched, so the stage still ends only when every job has run; only the start of the phase after `b` is earlier. It changes only the graph the game made. It is not a proof of anything: whether a pair is independent depends on the game's data, and this test shows only that the game did not fail.

## 5. Effect in the traces (build ph1e, Market, A B interleaved, `7>10`; wait at lr 0x80706d40, a frame counted by the fence 0x287480 job)

| run | stage wait, ms a frame | frames | cloth's first job to the tail's last end, ms |
|---|---:|---:|---:|
| A3 control | 4.44 | 283 | 2.05 |
| A4 control | 5.52 | 178 | 2.56 |
| B2 overlap | 4.77 | 160 | 1.63 |
| B3 overlap | 5.65 | 159 | 1.97 |
| B4 overlap | 4.56 | 288 | 1.65 |

(Traces of A1 and A2 were truncated or short; A2: 49 frames, 5.82.) The segment is 0.4 to 0.6 ms shorter in the overlap runs than in the nearest control, but the stage wait is **inside this PC's noise** (other agents' work ran beside: the runs' fps 47 to 114, the frame 9.5 to 18.5 ms; an earlier pair of runs read 4.0 / 4.5 against 7 to 8.5 only because the controls ran loaded). The gain is small by construction: the late jobs start earlier but then compete with the stretch's critical path for the executors (their span goes from 0.43 to about 1.8 ms), and that critical path (the physics driver, the cloth and 0x8004fe90 chain, about 1.9 ms) is unchanged. **Not proven to remove time. Exactness not proven. No picture was taken** (the screenshot variables produced no files in these runs). The four-scene replay check and the state hash were not run.

## 6. What is proven, what is inferred, next step

- Proven by a measurement: the fence structure and the stage table; no parallel flag in the records; wave 2 of 0x800b3ce0 depends on wave 1 (crash); `7>10` ran without failure in 100 s of play.
- Inferred: that `7>10` is independent; that the real lever is the physics driver (about 1.1 ms of serial work in front of the two physics graphs, the 3050's measure), since the stretch's critical path, not the executors, holds the time.
- Next: (1) a write-set check of a pair: arm page guards (the mechanism hos_coldwatch.c uses counts the first access of a page by a thread) on the pages the cloth stretch writes in one frame, see whether the late actors' jobs touch them, on the four scenes; (2) the overlap that matters is the physics graphs with the actors, chained through the 0x80048090 driver jobs on another scheduler: it needs the driver's read set (the 3050's agent profiles 0x804f5030); (3) A B A B with frame counts matched, on the PC 3050 (no request file written).

# Tenth session (JOBS9, 3 December 2026): which phases of the frame graph can overlap (the write-set tool)

Order: prove which phases of the 24-fence frame graph can run together, by the pages and bytes they write and read in a frame, and overlap what can. Builds ph2a to ph2c (this PC, every game run through a slot lease, keyboard-deaf, with its save; maps confirmed: Market_Child, KakarikoVillage_Child, KokiriForest_Child, HyruleField_Child). No game code is quoted.

## 1. The tool: `HL_PHASE_WSET=1` (off by default; engine/host/hos_wset.c)

From `HL_PHASE_WSET_AT` seconds (default 80) at the next frame graph, every committed read-write page of the guest window (but the guest threads' and fibers' stacks) is set to no access. The first access of a job to a page faults; a vectored handler records (group, job function, page, read or write), gives the page the access it needs (read-only for a read, read-write for a write) and goes on; **when the job ends (the dispatcher's job marks) the pages it opened are closed again**, so every job that touches a page is recorded, not only the first of the frame. Pages opened by code in no job are closed at the next fence; a file read's destination is opened first (hos_commit calls `hos_wset_release`). The group of a frame-graph job is the number of fences finished when it started (read from the fences' job objects, which `Stages::overlap_graph` hands over, so inline-completed fences do not shift it); other graphs' jobs (physics, module group) are group 100 with their job function; code in no job is 200. After `HL_PHASE_WSET_FRAMES` executions of the graph (default 4) **stage 2** (`HL_PHASE_WSET_FINE`, default on with the tool): the pages that two groups touch and one writes keep no access for good, and each access to them is recorded with its 16-byte cell (the handler opens the page, sets the trap flag, closes it again after the instruction) for as many executions; then the sets are written to `HL_PHASE_WSET_OUT`. Local analysis scripts (not in the repository): `wtab.py` (page sets), `wfine.py` (cells).

Limits, all measured or by construction: a page another thread has open (its job has not ended) is not seen when a second job touches it at once, so a physics job beside a phase can hide behind a long job of the phase; pages committed after a frame's scan are armed at the next; the table's frames run many times slower than the game's own (a fault costs several microseconds). The run is not play-speed but the game kept running: 100 s, 115 to 120 fps in Market before and after the window.

## 2. Stage 1 result: page level (4 executions each, four scenes)

Groups (fences finished) and what runs in them, the same in the four scenes: 3 actors 0x800b3ce0 first wave (with the 0x800c0920 helpers), 4 its second wave, 6 the four short list runners, 8 the cloth and Havok stretch (0x80166100, 0x82bcfae0, 0x80048090, 0x8004fe90), 11 and 12 the late actors 0x83af59c0, 14 the three list runners 0x80038b40 / 0x82bd0090 / 0x80117320, 19 and 20 the tail 0x83af6150, 24 the jobs after the last fence (0x800b73d0 and the helpers), 100 the other graphs (0x80083960, 0x83b78d80, 0x802ca820, 0x8011a450, the physics driver 0x80048090 and pieces 0x8004fe90 when outside the frame graph). A phase touches 1,000 to 7,000 pages a frame.

**No pair of phases has an empty page intersection in any of the four scenes** (pages one writes that the other reads or writes: Market / Field, smallest: 12 x 14 10 / 16, 6 x 12 11 / 15, 4 x 14 14 / 14, 14 x 20 10 / 9, 6 x 20 19 / 8, 12 x 19 12 / 16; 3 x 4 176 / 73, 8 x 11 599 / 315, 3 x 11 807 / 385). The first wave against the second (3 x 4) conflicts on 176 pages mostly written by the same job function on both sides (the helper 0x800c0920 and the actor job): it is the dependency that crashed `2>3`. The cloth and Havok stretch against the late actors (8 x 11, the pair `7>10` tried) conflicts on 599 pages in Market: the physics driver 0x80048090 writes pages the late actors' helper 0x800aff80 and 0x83af59c0 read, and the cloth jobs write pages 0x83af59c0 writes: **at page level they are not independent**. The physics graph's pieces 0x8004fe90 against the late phases (12, 14, 19, 20) touch almost nothing in common (26, 1, 4, 0 pages in Market; 13, 1, 3, 0 in Field), the driver 0x80048090 against 12, 14, 20: 3, 1, 1 (Market), 5, 5, 2 (Field).

## 3. Stage 2 result: 16-byte cells (the table that decides)

Stage 2 traces the pages that two to five groups touch and one of them writes (Market 5,530 pages; Kakariko 2,792; Kokiri 3,204; Field 2,855), 20 s of the game running under it (1.9 to 3.5 million accesses recorded a scene, 0 dropped, 1 to 61 single-steps lost and recovered). Pages that more than five groups touch (161 to 278 a scene: the job system's own records, rings and counters, the allocator) are **not traced**: the dispatcher writes them in every phase by design, and they are the same under any overlap. Cells touched a scene (Kakariko / Kokiri / Field / Market): actors' first wave (3) 37 k / 20 k / 44 k / 89 k, late actors' first wave (11) 22 k / 19 k / 16 k / 49 k, the cloth and Havok stretch (8) 10 k / 9 k / 16 k / 27 k, the actors' second wave (4) 3 k to 4 k, the late second wave (12) 1.5 k to 1.9 k, the list runners (6, 14) 1 k to 4.4 k, the tail (19, 20) 3 k to 12 k.

Conflict cells (a cell one group writes that the other reads or writes), Kakariko / Kokiri / Field / Market (groups 1, 2 and 18 are the helper 0x82bcee20 and the fences themselves and are left out):

| pair | cells | verdict |
|---|---|---|
| 3 x 4 (the actors' two waves) | 39 / 38 / 26 / 21 | depends (the crash of `2>3`) |
| 3 x 8, 3 x 11, 3 x 19 | 161 to 3,509; 252 to 13,718; 986 to 2,339 | depend |
| 4 x 8 | 78 / 63 / 41 / 34 | depends (actor 0x800b3ce0 with the physics driver 0x80048090, 0x82bcfae0, 0x8073a4a0) |
| 6 x 8, 6 x 14, 8 x 11, 8 x 14, 11 x 14 | 18 to 1,070 | depend |
| 8 x 12 | 10 / 9 / 8 / 7 | depends (cloth 0x82bcfae0 and 0x8073a4a0 write what the late second wave 0x83af59c0 reads) |
| 11 x 12, 14 x 19, 19 x 20 | 26; 34 to 55; 1 to 6 | depend (few cells) |
| **4 x 14, 4 x 19, 6 x 12, 6 x 20, 12 x 14, 12 x 19, 14 x 20** | **0 in all four scenes** | **independent in the four scenes** |
| 8 x 20, 11 x 20, 4 x 6, 3 x 12 | 3 / 1 / 1 / 0; 2 / 2 / 3 / 1; 2 / 2 / 0 / 1; 2 / 3 / 3 / 2 | one to three cells: the same helper on both sides, or the actor job and 0x83af59c0; not independent as shown, probably a counter or a list each side touches (not examined) |

What binds the pairs that are not independent: the two waves of the actors share what the first wave makes (21 to 39 cells); the cloth and Havok stretch writes what the late actors read (the driver 0x80048090's write-back and 0x82bcfae0 / 0x8073a4a0: 1,070 cells in Market against 0x83af59c0 and the helper 0x800aff80); the first wave of the actors reads what the physics driver writes (338 cells in Market, 121 pages).

## 4. The overlaps (step 2)

A phase can start with an earlier one only if it is independent of every group in between, so the table gives exactly one chain: **group 14 (0x80038b40, 0x82bd0090, 0x80117320) with group 12 (the late actors' second wave)**, group 13 being fences only: `HL_PHASE_OVERLAP=11>13`. Run in Market (build ph2e, A B A B, two pairs, `HL_PHASE_LOG=1`): 2 runs of 100 s in play with the switch, no crash, no hang; a picture of the scene with it on and one of the control looked at (Link, the two dancers' hair and clothes, the villagers, the plants and the water drawn the same way). **Exactness is not proven by a hash, and the 5 x 100 s on each scene were not run** (2 runs, Market only). The cell table is the argument: no cell of the overlapped pair is written by one and touched by the other in 4 scenes x 4 executions (the pages that more than five groups touch excepted); it holds for the frames sampled, not for frames that take other branches.

Why no state hash: a hash taken at the last fence over the pages the phases write needs the same page list in both arms, and the heap's layout is not the same from run to run (two Market runs of the same scene: the pages the first wave writes coincide for 246 of 1,835 pages); the game's own step also follows the wall clock, so a state at frame N is not comparable across runs. The comparison that fits is the one the tool makes: the cells the two phases touch, measured serially, are disjoint. A race check inside an overlapped run (the tool armed while the overlap is on) needs each job's phase from its object, not from the fences finished: not written.

What it removes: the list runners (about 0.1 to 0.3 ms of span) start with the late second wave, itself short: at most a few tenths of a millisecond a frame. **No ms is claimed**: the A B traces taken (Market, ph2e) are not usable (two are cut, the others hold 13 and 67 frames in their 3 s window: the machine was loaded by other builds and runs).

## 5. Where the time goes, and priorities (step 3): not done

Not measured. What the tables say: the phases that carry the wait (3 and 11, the actors' first waves; 8, the cloth and Havok stretch) are the ones that conflict with everything else; the independent pairs are between small phases (4, 6, 12, 14, 19, 20). Overlapping what is independent cannot reach 2 ms: the dependent big phases are the chain, and the lever is inside them (what makes 3 x 11 share 13,000 cells in Market).

## 6. The physics graphs against the actors (step 4)

The driver jobs 0x80048090 and the pieces 0x8004fe90 (group 100), cells in conflict with the frame-graph groups, Kakariko / Kokiri / Field / Market:

| | 3 (actors, wave 1) | 4 | 6 | 8 | 11 (late, wave 1) | 12 | 14 | 19 | 20 |
|---|---|---|---|---|---|---|---|---|---|
| 0x80048090 | 168 / 87 / 584 / 338 | 11 / 21 / 11 / 12 | 3 / 1 / 3 / 0 | 935 / 1,397 / 1,063 / 1,335 | 75 / 100 / 95 / 207 | **0** | **0** | 21 / 6 / 29 / 10 | **0** |
| 0x8004fe90 | 222 / 119 / 611 / 225 | 32 / 23 / 4 / 39 | **0** | 231 / 361 / 322 / 483 | 43 / 4 / 110 / 148 | **0** | **0** | **0** | **0** |

**The first physics graph cannot run under the actors' first wave (3), nor the second under the late actors' first wave (11)**: the driver's per-body write-back writes cells the actor job 0x800b3ce0 reads (337 of the 338 cells in Market are written by the driver) and 0x83af59c0 reads 206 cells the driver writes. That is a data flow, not false sharing: the actors read the physics results of the same frame; run beside them they would read last frame's (a one-frame lag, a different game). **They are independent of phases 12, 14 and 20** (the pieces also of 6 and 19) in the four scenes. Limit: only physics jobs that ran in the window are seen, and a physics job that runs beside a long job of a phase can hide behind it.

## 7. Proven, inferred, next

- **Proven by a measurement** (this PC, four scenes): the tool; the page sets of every phase (no pair empty at page level); the cell table of section 3 (zero pairs: 4 x 14, 4 x 19, 6 x 12, 6 x 20, 12 x 14, 12 x 19, 14 x 20; the dependency of the physics driver's write-back and the actors); `11>13` ran 2 x 100 s in Market without a crash and drew as the control.
- **Inferred**: that the zero pairs are independent in every frame; that the one-to-three-cell pairs are counters; that `11>13` gains a few tenths of a millisecond.
- **Not done**: the A B traces of the stage wait in play at the same load, 5 x 100 s on each scene, pictures of three scenes, the priorities (step 3), the state hash (and why).
- **Next**: (1) request `E:\OOT\scratch-phases\requests\01.md` on the PC 3050 (one build, `11>13` against nothing, job traces only); (2) what 3 x 11 shares (13,000 cells in Market) and 8 x 11: if the late actors' first wave read only part of what the first wave and the physics write, a split could make 11 independent of 3; (3) where the game posts the physics driver jobs, and whether the graph could start under phase 12.
