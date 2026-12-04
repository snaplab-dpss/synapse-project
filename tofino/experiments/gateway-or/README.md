# An OR of comparisons: a bool set by gateways, or one gateway

Question: NetBeacon guards its inference with `pred <= 50 || (score <= 50 && recent == 1)`, three
8-bit fields. Synapse built the OR as a bool: a gateway per alternative sets it, a last gateway tests
it. Is one `if` with the whole condition accepted (two 8-bit range comparisons, beyond what one
gateway row takes), and what does each cost? bf-p4c 9.13.4, Tofino 2: `./build.sh`.

| variant | condition | result | the guarded table's stage |
|---|---|---|---|
| 0 | `bool cond`; `if (pred <= 50) cond = true;` `if (score <= 50) { if (recent == 1) cond = true; }` `if (cond)` | compiles | 3 |
| 1 | `if (pred <= 50 \|\| (score <= 50 && recent == 1))` | compiles | 1 |

(The fields are loaded at stage 0 in both.)

Takeaways:
- bf-p4c takes the OR in one `if`: it lowers it to two gateways in one stage (`cond-2` twice in the
  table summary), next to the table they guard.
- The bool costs two stages: each assignment to it is a table, the second waits for the first (both
  write it), and the last gateway waits for both.
