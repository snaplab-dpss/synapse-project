# How many entries a register holds, and how many registers a stage holds

**Question.** A register of 65536 entries of 64 bits does not compile ("could not fit in stage"),
while two of 32768 sit in one stage. What are the limits, and what do they depend on?

bf-p4c 9.13.4, Tofino 2 unless said otherwise. `./build.sh CELL_BITS [pair] ENTRIES COUNT` (in the SDE container)
compiles COUNT registers of ENTRIES entries, all pinned to stage 1 with `@stage(1)`, and prints the
stages they ended up in (the pin gives way when they do not fit together).

A stage's RAMs hold 1024 words of 128 bits, so one RAM holds 131072 bits of register entries: 4096
entries of 32 bits, 2048 of 64 (a pair of 32).

| entry | largest register that compiles | one more entry |
|---|---|---|
| 8 bits | 376832 = 23 x 16384 | fails |
| 16 bits | 188416 = 23 x 8192 | fails |
| 32 bits | 94208 = 23 x 4096 | fails |
| pair of 32 bits | 47104 = 23 x 2048 | fails |

| registers pinned to one stage | RAMs each (+1 spare) | result |
|---|---|---|
| 2 x 94208 of 32 bits | 23 + 1 | one stage |
| 2 x 47104 pairs | 23 + 1 | one stage |
| 3 x 65536 of 32 bits | 16 + 1 | one moved to the next stage |
| 3 x 32768 pairs | 16 + 1 | one moved to the next stage |
| 4 x 45056 of 32 bits | 11 + 1 | one stage |
| 4 x 49152 of 32 bits | 12 + 1 | two moved to the next stage |
| 5 x 1024 of 32 bits | 1 + 1 | one moved to the next stage |
| 5 x 1024 of 8 bits | 1 + 1 | one moved to the next stage |
| 5 x 1024 of 1 bit | 1 + 1 | one moved to the next stage (also on Tofino 1) |

On Tofino 1 (`TARGET=tofino ./build.sh ...`) the largest register is 143360 entries of 32 bits
(35 x 4096; one more fails), and the stage limits are the same: 4 x 45056 share a stage, 4 x 49152
and 5 x 1024 do not.

**Takeaways.**
- **One register: at most 23 RAMs of entries on Tofino 2 (35 on Tofino 1)**, whatever the entry's width, that is
  23 x 131072 bits with the width rounded up to 8, 16, 32 or 64. The open-source compiler has the
  same number for Tofino 2: a stateful ALU reaches 4 rows of 6 RAMs, one of them the spare
  (`MAX_METERS_RAM_PER_ALU` in `bf-p4c/mau/tofino/memories.h`). Tofino 1 reaches 6 rows.
- **One stage: at most 48 such RAMs**, counting one spare per register, and at most 4 registers, however small: a register needs one of the stage's 4 stateful ALUs
  (`METER_ALUS`), and 5 registers of 1024 one-bit entries do not share a stage.
- A register cannot be spread over stages, so one above the limit has to be written as several
  registers, each within it, with part of the index choosing the register
  (`../paired-owner-time`, variant 5, runs that on the model).
