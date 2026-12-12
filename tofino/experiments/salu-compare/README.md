# Comparing a register's value in its own stateful ALU

Question: NetBeacon tests whether a flow was classified less than 250000 ticks ago
(`now - last_classified < TIMEOUT`, ticks = ns >> 10). Synapse read the register, subtracted in
an action, and lowered the 32-bit comparison to another subtraction ahead of the gateway. Can the
register's stateful ALU compare and return a flag instead, and what does it save?
bf-p4c 9.13.4, Tofino 2: `./build.sh` in the SDE container (`VARIANTS="1 2"` for some).

| variant | register action | result | stages (table: stage) |
|---|---|---|---|
| 0 | plain read; `age = now - last`; `(age - TIMEOUT)[31:31]`; gateway | compiles | read 0, age 1, diff 2, gateway 3 |
| 1 | `if (md.now - value < TIMEOUT) { rv = 1; } else { rv = 0; }` | compiles | register 1, gateway 2 |
| 2 | as 1, plus the stored time as a second return (`RegisterAction2`) | compiles | register 1, gateway 2 |
| 3 | `rv = this.predicate(md.now - value < TIMEOUT)` | compiles | register 1, gateway 2 |
| 4 | as 1, then `value = md.now;` (compare, flag, overwrite) | compiles | register 1, gateway 2 |
| 5 | as 4, plus the time it held as a second return (`RegisterAction2`) | compiles | register 1, gateway 2 |

(`now` is computed at stage 0 in every variant; the register needs it, so it goes to stage 1.)

Takeaways:
- The stateful ALU takes `phv - value < constant` on 32 bits as its condition, and a flag set to
  constants under that one condition is a legal return (one predicate: see
  `../salu-multi-return`).
- The comparison costs no stage of its own: the flag is out at the register's stage and the
  gateway on it is next. Read-then-compare costs the subtraction and the comparison's own
  subtraction, two stages between the register and the gateway.
- The stored value can still be returned alongside (variant 2), for a program that also uses it.
- The same action can also overwrite the entry with the current time (variants 4 and 5, added
  2026-12-11): a program that refreshes a timestamp on every packet gets "was it older than the
  timeout" from the register that stores it, in the same stage as the read-only comparison.
  Compiled only; not run on the model.
- Variant 0 first failed PHV allocation ("Unable to slice ... global_tstamp, md.age, md.now"):
  the timestamp slice copied by the ALU next to the subtraction. Through `@in_hash` it compiles.
