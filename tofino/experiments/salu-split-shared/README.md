# A gateway reading a register split across stages

Question: synthesized NetBeacon compiled, but on the model its packet counter never reached the
values its `count == N` conditions test, so no flow model ever ran. The counter's register is used
by several tables (a read-and-add on the owner path, writes on the takeover paths). bf-p4c places
the table that is ready first with none of the register's cells ("need_more") and the cells in
the later stage of the other tables (`table_placement.cpp`, deferral of a shared attached table;
Tofino 2 only). Does the value read through such a split reach what reads it?

The toy: a 16-bit counter indexed by a hash of the IPv4 addresses. TCP packets read-and-add it and
test the old count (`== 1` -> TTL 0xa1, `== 3` -> 0xa3, else TTL = count). UDP packets write 1,
after a chain of four dependent steps, so their table is ready two stages after the read's.
`run.py` brings it up on the model (`ctl.py` only enables the ports), sends one UDP packet and six
TCP packets of the same address pair, and prints the TTLs. bf-p4c 9.13.4, Tofino 2: `./build.sh`.

| variant | placement | TTLs (expected a1 2 a3 4 5 6) |
|---|---|---|
| default | read's match in stage 3 (0 cells), SALU half `tbl_read_and_add$st1` + write in 4, the conditions in 5; stage 5 `dependency: action` | 1 2 3 4 5 6: the count is right, the conditions never hold |
| `--fmd` | same, every stage `dependency: match` | a1 2 a3 4 5 6 |

Takeaways:
- The value is right (the TTL copy in stage 5 reads it), but the gateways in stage 5 match on
  the PHV before stage 4's SALU half wrote it. A stage that is only action-dependent on the
  previous one starts matching before that stage's results are in.
- Cause, in `mau/determine_power_usage.cpp:72-138` (DeterminePowerUsage): a stage's dependency on
  the previous ones comes from `dep_graph_.find_mau_dependency(t1, t2)` between their tables. The
  SALU half is a table created during table placement (`$st1`), which the dependency graph does
  not know, so a gateway on its output gets no match dependency on its stage. The walk stops at
  the first match-dependent stage (stage 4 here), so the dependency on the read's own first half
  (stage 3) is never seen either.
- The hidden backend option `--force-match-dependency` ("Forces all MAU stages to have a match
  dependency to the previous stage"; passed as `-Xp4c=`) makes every stage wait for the previous
  one: the conditions see the value. It costs latency and power, not stages or resources.
