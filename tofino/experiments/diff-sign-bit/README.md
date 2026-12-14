# Testing a < b on 32 bits through the sign of a - b

**Question.** A gateway cannot range-compare 32-bit values, so synapse tested `a < b` with a helper
that writes the sign of the difference into a 1-bit field, `diff_sign_bit = (a - b)[31:31]`, and a
gateway on that bit. A HorusEye plan built on it marked packets it should not have: the model
computed the bit wrong. When is the helper right, and what form always is?

bf-p4c 9.13.4, Tofino 2. `sudo -E python3 test.py [VARIANT...]` in the SDE container builds each
variant and runs it on the model with a taking values around b = 15258 and at the 32-bit extremes.

| variant | form | result |
|---|---|---|
| 1 | `diff_sign_bit = (a - b)[31:31]`, b a constant | **wrong** for a = 1, 305, 15257 (says a >= b) |
| 2 | the same, b a field | right for every a |
| 3 | `diff = a - b` into a 32-bit field, the gateway tests `diff[31:31]` | right for every a |
| 4 | as 3 with the constant first, `diff = b - a` | right for every a |

**Takeaways.**
- With a constant operand, bf-p4c does not compute the 32-bit difference for a 1-bit destination:
  the model runs a single `add` into the 1-bit field, with the field and the constant 1 as its
  sources. The result is not the sign of a - b.
- The difference in a 32-bit field of its own, written by an action, with the gateway reading its
  top bit, is right in either operand order, and costs the same: one action ahead of the gateway.
