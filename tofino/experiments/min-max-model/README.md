# The minimum and maximum of two 16-bit values on the model

**Question.** Synthesized NetBeacon put the two directions of a flow in different slots: the
min/max of its ports did not order them. The P4 is what synapse emits for a `MinMax`: load two
16-bit values into 16-bit metadata, compare them at 16 bits, widen the result. Does bf-p4c 9.13.4
compile that correctly for Tofino 2, and if not, when?

`min-max-model.p4` takes the min and the max of the two 16-bit halves of one 32-bit header field (a
pair of ports read as one chunk) and writes them into the IPv4 identification (min) and checksum
(max). `-DWIDE` (as in `min-max-model-wide.p4`) puts the 16-bit operands in 32-bit containers, which
is what PHV pressure did in synthesized NetBeacon; `-DSIZED` adds `@pa_container_size(16)` to every
16-bit operand and result. `run.py <program.p4>` brings the program up on the model (with `ctl.py`)
and sends the same pair of ports in both orders, printing the min and max each packet leaves with.

| Program | Operand containers | Result |
|---|---|---|
| `min-max-model.p4` | 16-bit | correct in both orders |
| `min-max-model-wide.p4` (`-DWIDE`) | 32-bit | **wrong**: the "minimum" is always the first operand |

**Takeaways.**

- bf-p4c constrains min/max operands like an addition (`no_split`), not like a shift
  (`exact_containers`) (`cluster_phv_operations.cpp`, ~303-360 in the open-source backend). A 16-bit
  operand may then land in a 32-bit container, which bf-p4c fills with a whole-word copy and compares
  with a 32-bit `minu`: the bits above the operand take part, and the result is wrong.
- Pinning the operands' container size to their width avoids it: synapse declares every `MinMax`
  operand narrower than 32 bits as metadata with `@pa_container_size(<width>)`.
