# A register action site on a path that never writes the register's operand

Question: NetBeacon's synthesized P4 failed after table placement with
`ixbar_realign.cpp:60 Compiler Bug: cannot find allocation of meta.<reg>_operand ... read in
tbl_regexec_<reg>_read` (message recovered under gdb; the driver prints only "Internal compiler
error"). The register has three RegisterActions on its stateful ALU: two read a metadata operand,
the plain read does not, and the plain read's path never writes the operand (synapse writes it
right before the sites that read it). Is an operand left unwritten on one site's path enough to
make bf-p4c lose the field's allocation at that site? bf-p4c 9.13.4, Tofino 2: `./build.sh`.

| variant | operand written on the plain read's path | result |
|---|---|---|
| 0 | no (as synapse emits) | compiles: all three sites in stage 1 |
| 1 | yes | compiles: same placement |

Takeaways:
- Not reproduced at this size: the operand gets one container live through the whole pipeline. In
  NetBeacon PHV allocation split it into three slices by live range (`16..31:H16 2..15:MW7
  0..1:W12`), so the failure needs that pressure too; this toy alone does not establish the cause.
