# NATIVE batch 1, group C (5 Dec 2026): hot game functions as exact native units

Group C of the NATIVE batch (brief `BRIEF-NATIVE-B1C.md`, ranks 6, 11, 12, 16 and 18 of `HOT40.md`). The guest addresses are named;
no game text is quoted. Switches: `HL_MATH=0` (nothing native), `HL_MATH_UNITS=basis` (the unit native), `HL_MATH_CHECK=1` (the
replay check), `HL_MATH_TIME=1` (every call timed), `HL_B1C_BASIS=0|1` (the one unit), all read by `host/hl_b1c.c`.

## basis: 0x814f9460 (rank 18), native unit

What it is: a leaf over an array of 0x50-byte records into an array of 0x60-byte ones (descriptor in x0: the records' address at +0,
the 16-bit count at +0xa, a flags byte at +0xc; x1 the output). A record whose float at +0x44 is below 1e-5 in magnitude is skipped;
the others get the +0x40 word's bits 23 to 27 into the output's first word (then flipped), two doublewords and one vector copied,
and three 4-float rows at +0x20, +0x30 and +0x40: the rotation matrix of the quaternion at +0x20 (flags bit 1 or 2), or an
orthonormal frame from the vectors at +0x30 and +0x20 (a normalised, then b x a normalised, then their cross product; the
cross products are fused multiply-subtracts, one rounding). A record whose sum of squares is zero stops where the guest stops, its
copies already written.

Native: `engine/native/src/math/Basis.cpp` (header `hl/math/Basis.h`, C surface `hl/c/hl_b1c.h`), every operation the guest's, in
its order, tested by the scalar `Guard`; the whole array is computed first and stored after, so a call that gives up writes nothing.
Declined (the translation runs): an FPCR with a bit but FZ, a count of 0, the descriptor inside the output, buffers overlapping,
any NaN, infinity or subnormal input and any result the Guard's rules do not give the same bits for (the fused lane's rounding on a
binary32 midpoint, a tiny result, an overflow). The fourth lanes are zeros the guest computes from zero operands and the unit stores.
Exact zeros of a cancelling fused subtract are accepted (the sum is +0 under round to nearest on both sides). The cumulative
FPSR gets IXC, as the other units do.

Test: `engine/native/tests/basis_test.cpp` (a reference written from the description, 4,000 random and special-value calls, overlap
and decline cases). Replay check (the game's translated function run on the same input, every byte of the output range and the
FPSR compared): see the table in the report of the session (`build/s5` logs `b1c-ck*`).
