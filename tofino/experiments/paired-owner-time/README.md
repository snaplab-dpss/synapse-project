# A slot's owner and its last-seen time in one paired register entry

**Question.** A slot belongs to a flow until that flow goes quiet. A packet takes the slot if it is
the owner's or the owner timed out, and the program needs to know which of the two held. With the
owner and the time in two registers each write depends on the other register's test, so one pass
cannot order them. Can one register entry hold both, with one action that tests both, writes both
and reports both tests?

bf-p4c 9.13.4, Tofino 2. `./build.sh` in the SDE container compiles every variant; `sudo -E python3
test.py` runs variant 5 (the file's default) on the model.

| variant | what | result |
|---|---|---|
| 0 | as 1, the register reads the time straight from `global_tstamp[41:10]` | fails: "could not fit within the input crossbar by itself" |
| 1 | `{owner, time}` entry; `match = owner == flow`, `expired = now - time >= TIMEOUT`; `this.predicate(match, expired)` out; both halves written if either holds | compiles: register at stage 2, decode table at 3 |
| 2 | as 1, plus a packet counter per slot that restarts when the slot's holder had expired | compiles: counter at stage 4; passes on the model |
| 3 | as 1, the two tests as two return values (`RegisterAction2`) | fails in the assembler: "Only one output of predication allowed" |
| 4 | as 2, with the entry as it was returned too (`RegisterAction3`: predicate, owner, time) | compiles, same stages as 2; **aborts the model** at its first packet |
| 5 | as 2 with 65536 slots: two registers of 32768, the index's top bit picks which, the low 15 bits index it | compiles, both registers in stage 2, same stages as 2; passes on the model |

**Takeaways.**
- Yes: one action on a paired entry takes two inputs (flow, time), tests one against each half,
  writes both halves under the OR of the tests, and returns both tests.
- The two tests come back only as `this.predicate()`, one-hot over them (1 neither, 2 first only,
  4 second only, 8 both), which a table decodes in the next stage. Two flag outputs are refused.
- The compiler lets everything come out at once: the predicate and both halves as they were
  (variant 4), at no extra stage, with the predicate's type spelled out
  (`this.predicate<bit<4>>(...)`). But the model aborts on it (`mau-stateful-alu.cpp:547`,
  `!pred_output_on[out_alu] || (dbl && width == 64)`), so it is untested and not to be relied on:
  with a predicate output, return nothing else.
- The time must not be an unaligned slice of the timestamp: next to a second 32-bit input the
  register cannot take it. An identity hash in between fixes it (a plain copy, `@in_hash` on the
  slicing action, or `@pa_container_size` do not), at the cost of a stage. A byte-aligned slice
  (`[31:0]`) or a header field needs nothing.
- One register holds at most 32768 entries of 64 bits (49152 and 65536: "could not fit in
  stage"). The limit is the register's, not the stage's: two such registers sit in the same stage,
  so 65536 slots cost no stage (variant 5). Each half is its own table under a condition on the
  top index bit; both write the same predicate field and one decode table serves both.
- On the model (`test.py`): an empty slot is taken as "expired", the owner's next packet matches,
  another flow gets neither and does not disturb the slot, and takes it once the owner is quiet;
  the counter restarts exactly when the slot changes hands or its holder had expired. Two slots
  with the same low 15 index bits, one per register, do not disturb each other.
