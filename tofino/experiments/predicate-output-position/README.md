# Where a register action's predicate output may go

**Question.** A register action on a paired entry returns the predicate over its two tests and,
when the program needs it, the entry as it was. bf-p4c compiles the predicate as the first of
three outputs, but the model aborts on it (`tofino/experiments/paired-owner-time`, variant 4).
Does the order of the outputs matter, or the predicate's type?

bf-p4c 9.13.4, Tofino 2. `sudo -E python3 test.py [VARIANT...]` in the SDE container builds each
variant and runs it on the model: five packets on one entry, each checked for the predicate and
the entry it gets back.

| variant | outputs | result |
|---|---|---|
| 0 | the predicate only, `bit<4>` | passes |
| 1 | the predicate first (`bit<4>`), then both halves | **the model aborts** at the first packet |
| 2 | both halves, then the predicate (`bit<4>`) | passes |
| 3 | both halves, then the predicate (`bit<16>`) | passes |
| 4 | the predicate first (`bit<16>`), then both halves | **the model aborts** at the first packet |

**Takeaways.**
- The order decides: next to other outputs the predicate must be the last one. As the first, the
  model aborts (`mau-stateful-alu.cpp:547`, `!pred_output_on[out_alu] || (dbl && width == 64)`)
  whatever its type. As the last, every packet gets the right predicate and the entry as it was.
- A `bit<16>` predicate copied whole into a header field gets no PHV container. Decoded by
  comparisons (or a table), it works.
- `this.predicate()` takes a type argument only in a RegisterAction with more than one output.
