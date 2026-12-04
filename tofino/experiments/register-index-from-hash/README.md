# Indexing a register with the low bits of a hash

**Question.** A 32-bit hash is computed into a variable of the control, used whole later (as a tag),
and its low 16 bits index a 65,536-cell register. Does it cost a stage to mask the hash into a field
of its own before executing the register (bf-p4c 9.13.4, Tofino 2)?

`build.sh` compiles the programs inside the SDE container and keeps the resource report of each.

| Program | Index passed to `execute` | Register in stage |
|---|---|---|
| `masked_copy` | `md.index`, set by `md.index = hash_value & 0xffff;` | 2 |
| `cast_slice` | `(bit<32>)hash_value[15:0]` | 1 |
| `slice_widened` | `16w0 ++ hash_value[15:0]` | 1 |
| `whole_hash` | `hash_value` | 1 |

**Takeaway.** The masked copy is a table of its own, one stage after the hash, and the register
waits for it. A slice of the hash variable, widened in place, is read where it is.
