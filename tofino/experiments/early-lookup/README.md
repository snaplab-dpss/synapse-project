# A side-effect-free lookup ahead of the register test that guards it

Question: synapse emits NetBeacon's packet tree (a load of the feature keys, a feature table, a tree
table) inside the branch of a register test (is this flow the slot's owner?), under the parser's
TCP/UDP flag and the header's validity. Its inputs are header fields, known at stage 0. Applied
before the register test, under the same parser guards, does bf-p4c place it at its key's stage,
and does the same pair of tables still compile in both arms of the parser-flag if/else?
bf-p4c 9.13.4, Tofino 2: `./build.sh`.

| variant | where the tree is applied | load | feature table | tree table | its use | stages |
|---|---|---|---|---|---|---|
| 0 | inside `if (owner != hash)` | 3 | 4 | 5 | 6 | 7 |
| 1 | before it, same parser guards | 0 | 1 | 2 | 3 | 4 |

(Hash at stage 0, index at 1, register read at 2 in both.)

Takeaways:
- Inside the branch the tree waits for the register read and the gateway on it: control dependence
  costs it 3 stages.
- Before the branch it is placed where its key is ready; the use waits for the register only.
- The same tables applied in both arms of `if (pc_tcp == 1) ... else ...` compile in both
  variants: the arms are mutually exclusive.
