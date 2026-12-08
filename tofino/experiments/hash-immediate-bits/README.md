# How many bits of hash output can one action take?

Question: bf-p4c rejects an action whose hash (and random) outputs exceed 32 bits ("the number of bits
required to go through the immediate pathway 48 ... is greater than the available bits 32"). Synapse's
register-table pass adds a 16-bit copy of a 32-bit hash (same inputs) to the hash's action, as a shared
register index. When does that fit?

bf-p4c 9.13.4, Tofino 2: `./build.sh` in the SDE container (`VARIANTS="6 7"` for some).

| variant | hashes and uses | result |
|---|---|---|
| 1 | CRC32, whole fields; both outputs written to headers | fails, 64 bits |
| 2 | custom CRC polynomial, whole fields | fails, 64 bits |
| 3 | custom CRC polynomial, byte slices | fails, 64 bits |
| 4 | CRC32, byte slices | fails, 64 bits |
| 5 | custom CRC, two polynomial objects with the same parameters | fails, 64 bits |
| 6 | as 1, the 32-bit hash only used through `[15:0]` | fails, 48 bits |
| 7 | as 1, the 32-bit hash only used through `(bit<16>)(wide & 0xffff)` | fails, 48 bits |
| 8 | as 6, the 16-bit copy only used as a register index | fails, 48 bits |
| 9 | as 7, the 16-bit copy only used as a register index | fails, 48 bits |

Takeaways:
- Every hash output counts against the action's 32 bits, a 16-bit output as 32 when nothing else narrows
  it; the algorithm, the input shape and how the outputs are used (variants 1-9) do not change that.
- OPEN: synapse's NetBeacon programs (e.g. `synthesized/netbeacon-f40000-c0-zipf0_2-hmax-tput.p4`,
  `hash_41_calc`: a 32-bit CRC32 with @symmetric inputs plus its 16-bit copy) compile with both gets in one
  action, at 32 hash bits. None of the variants here reproduces what lets them share. CocoSketch's generated
  program (a custom CRC over byte slices, the 32-bit hash also masked into a second index) failed at 48.
  Next variants to try: @symmetric inputs, inputs computed into metadata first, the hash action guarded by a
  gateway.
