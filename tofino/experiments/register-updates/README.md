# Read-modify-write register actions

**Question.** Which single-action updates of a register cell does bf-p4c 9.13.4 accept on Tofino 2,
for 8-, 16- and 32-bit cells, when the action must also hand a value back?

Each program declares three registers (8, 16 and 32 bits, 65,536 cells, one index) and applies the
same form of action to all three. `build.sh` compiles them inside the SDE container and keeps the
resource reports.

| Program | Action |
|---|---|
| `add_return_old` | `out = value; value = value + x;` |
| `write_return_old` | `out = value; value = x;` |
| `min_return_new` | `if (x < value) { value = x; } out = value;` |
| `max_return_new` | `if (x > value) { value = x; } out = value;` |

**Takeaways.**

- All four compile at all three widths, with `x` a packet field of the cell's width.
- The three registers of a program share one stage (three stateful ALUs in it): registers that do
  not depend on each other do not need a stage each.
