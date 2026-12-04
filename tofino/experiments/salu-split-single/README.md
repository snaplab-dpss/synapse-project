# Does bf-p4c split a register executed from one place only?

Question: bf-p4c miscompiles a split register table (the stage after the stateful half reads its
output too early, `../salu-split-shared`). Synapse now gives a register executed from several places
one table with several stateful actions, which bf-p4c never splits (`table_placement.cpp`,
`disable_split_layout`). A register executed from one place has a one-action table, which bf-p4c
may split. Does it, when the stages are short of memory? bf-p4c 9.13.4, Tofino 2; compiled with
`bf-p4c --target tofino2 --arch t2na` (placement only: nothing was split, so nothing to run).

| program | registers ready at the same point | placement |
|---|---|---|
| `salu-split-single.p4` | the 16-bit counter + 4 of 65,536 x 32 bits | stages 1-3, every table with all its cells |
| `v8.p4` | the counter + 8 of 65,536 x 32 bits | stages 1-5, every table with all its cells, no split attempted |

Takeaways:
- Short of memory, bf-p4c moves a one-action register table whole to a later stage; it did not
  split one. Every split seen so far (NetBeacon, `../salu-split-shared`) was of a register shared
  by several tables, which bf-p4c defers until its other tables are placed.
