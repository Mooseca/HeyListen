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
| 7 | memcpy in recordings: `EndRecording` flattens, `CallCommands` copies again (2.6 % of main thread samples, 3.6 % of module workers') | about 0.4 ms of the main thread's own 4.7 | pass called recordings by reference | **not exact without ownership proof** (the game may retire a recording before the caller is submitted) | medium | not done, see below |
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
