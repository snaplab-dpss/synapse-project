# One register executed from many exclusive branches

Question: a register written from 8 mutually exclusive branches (NetBeacon's class register is
written at each inference point) — what does each branch's execute cost in logical tables?

Both toys write one 8-bit register from 8 `if/else if` branches, each with its own operand, plus a
read on the last branch. Build with `./build.sh` in the SDE container.

- `operand_per_site.p4`: each branch sets `md.operand` and calls its own action `write_<i>()`
  (what synapse emitted: one `regexec_*` action per site).
- `operand_then_one_site.p4`: each branch only sets `md.operand`; one `write_cell()` call after
  the branches, under a single `if (path < 8)`.

| program | stage 0 logical IDs | stage 1 logical IDs |
|---|---|---|
| operand_per_site | 9/16 (8 operand assignments + 1) | 9/16 (8 execute tables + read) |
| operand_then_one_site | 9/16 | 2/16 (one execute + read) |

Takeaways:
- Every direct action call is a table of its own, also when the branches are exclusive and the
  calls run the same RegisterAction: 8 sites = 8 logical IDs in the register's stage.
- Logical IDs are counted over all branches of a stage (16 per stage), so exclusive copies of
  the same work do not share them.
- Selecting the per-branch input into one field and executing once after the branches costs one
  table, as for hash units (`tofino/experiments/compute/hdu8`).
- Which statements share a table is decided by p4c's `midend/actionSynthesis.cpp` and bf-p4c's
  `midend/action_synthesis_policy.h`: consecutive bare statements fold into one table; a direct
  action call, a table apply, an `if` or a nested block (`@in_hash { }`) ends the run.
