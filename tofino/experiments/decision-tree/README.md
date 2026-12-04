# Evaluating a decision tree in match-action tables

**Question.** A decision tree over 7 integer features (widths 16, 8, 16, 16, 16, 32, 32 bits; up to
512 leaves, depth 9) has to be evaluated on Tofino 2. Which table layouts does bf-p4c 9.13.4 accept,
and what do they cost?

`gen.py` writes the toy programs, `build.sh` compiles them (inside the SDE container) and keeps the
resource report of each, or the compiler's errors.

| Program | Layout | Result |
|---|---|---|
| `range_match_wide` | one table, one entry per leaf, all 7 features as `range` keys | **rejected** |
| `range_match` | same, but the two 32-bit features first become an 8-bit interval number (ternary table each) | 3 stages, 31 TCAMs |
| `codes_one_bit_per_threshold_80` | every feature becomes an 80-bit code (ternary table each), tree table ternary on the 7 codes | **rejected** |
| `codes_one_bit_per_threshold_72` | same with 72-bit codes | 2 stages, 26 TCAMs |
| `codes_interval_number` | every feature becomes an 8-bit interval number (ternary table each), tree table `range` on the 7 numbers | 2 stages, 28 TCAMs |
| `walk` | one table per level, key (node, 7 features as ranges), then a leaf table | 12 stages, 112 TCAMs |
| `shared_between_branches` | one range-matched table applied in both sides of an `if`, on metadata each side fills differently | 1 table, compiles |

Feature tables have 1,024 entries, tree tables 512. A stage has 24 TCAMs.

**Takeaways.**

- A `range` key must fit in 20 bits: "cannot perform a range match on key ... as the key does not
  fit in under 5 PHV nibbles". A wider feature has to be narrowed first.
- A ternary key is at most 524 bits in total: "uses 560b as ternary match key. Maximum number of
  bits allowed is 524b". Codes with one bit per threshold therefore cap the thresholds of a tree's
  features at 524 in total.
- Feature-to-code followed by one entry per leaf takes 2 stages whatever the depth of the tree; a
  level-by-level walk takes one stage per level (plus the narrowing and the leaf table) and four
  times the TCAMs.
- A range key is expensive: an 8-bit range key takes a whole 44-bit TCAM word (5.5 TCAM bits per key
  bit), and the compiler doubles the depth it reserves (512 declared entries -> 1,024). The tree
  table of `codes_interval_number` is 7 TCAMs wide and 2 deep; the same 512 leaves as ternary
  matches on 72-bit codes are 12 wide and 1 deep.
- One table can be applied in two mutually exclusive branches, with different code after each
  application; it is placed once.

