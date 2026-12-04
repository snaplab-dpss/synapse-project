# min and max of two fields

**Question.** Can an ordinary action compute the unsigned minimum and maximum of two packet fields
on Tofino 2 (bf-p4c 9.13.4), and at what cost?

`min_max.p4` computes, in one action, `min`/`max` of two 32-bit and of two 16-bit header fields, and
then the same for the byte-reversed 32-bit values (what a little-endian host reads from the same
bytes). `build.sh` compiles it inside the SDE container and keeps the resource report.

**Takeaways.**

- It compiles: `min(a, b)` and `max(a, b)` are plain action primitives, 16 and 32 bits wide, and
  four of them fit in one action. No table, gateway or stateful ALU is involved.
- On the fields as they are on the wire it takes one stage. Comparing the byte-reversed values
  takes two (reverse, then compare), because the reversed copies must exist before they are
  compared.

## The two halves of one field, results read by bytes

`halves*.p4` take the minimum and maximum of two 16-bit numbers that sit side by side in one 32-bit
header field (a pair of ports read as one chunk), byte-reversed, and then read each result a byte
at a time (a hash input) and as a 16-bit table key.

| Program | Comparison | Result |
|---|---|---|
| `halves_widened` | on the two numbers zero-extended to 32 bits | **rejected**: "PHV allocation was not successful" |
| `halves` | at 16 bits | compiles |
| `halves_then_widened` | at 16 bits, the results then zero-extended to 32 bits in a second action | compiles |

- Compare at the width of the values, and widen the result afterwards if a wider field is needed.
