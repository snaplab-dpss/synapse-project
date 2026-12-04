# Copying a metadata field that is read in pieces into a header

**Question.** A 32-bit metadata field is read a byte at a time (the input of a hash) or cut at a bit
that is no byte boundary (`clock[25:0] ++ ...`), and is also copied whole into a header that has
other fields next to it. bf-p4c 9.13.4 rejects that on Tofino 2 ("This program violates action
constraints ... requires too many sources ... Tofino2 supports only two PHV sources"). What makes
it accept the program?

`build.sh` compiles the programs inside the SDE container and keeps the resource report of each, or
the compiler's errors.

| Program | The copy into the header | Result |
|---|---|---|
| `plain` | `hdr.o.low = md.low;` | **rejected** |
| `whole_copy` | from a second metadata field that holds a copy and is never read in pieces | compiles |
| `through_hash` | `@in_hash { hdr.o.low = md.low; }` | compiles |

**Takeaways.**

- bf-p4c takes every piece of the field for a separate source of the header's container, whatever
  container the pieces end up in. `@pa_container_size` and `@pa_atomic` on the
  field change nothing (tried on the program this came from).
- A copy through the hash unit is one source, and needs no second field.
- The statements that fill the header must be separate statements of the `apply` block: in one
  action of a table with no key, bf-p4c rejects the hash ("The table ... with no key cannot have the
  action").
