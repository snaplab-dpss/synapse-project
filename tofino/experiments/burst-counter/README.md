# One register action for a burst's packet count

**Question.** Can a single register action count the packets of a burst and restart the count when
the burst is over, where "over" is either a bit computed outside the register (the flow went
quiet) or the count itself reaching the burst size, and hand the previous count to later stages?
HorusEye (Dong et al., USENIX Security 2023) reads its burst registers in one pass and writes them
in a second, resubmitting every packet, on the grounds that a Tofino register "can be either read or
write".

**Program.** `burst-counter.p4`: `if (meta.timed_out == 1 || value == BURST_PACKETS) value = 1; else
value = value + 1;`, returning the old value.

**Takeaways** (bf-p4c 9.13.4, 2026-12-11).

- It compiles for Tofino 1 and Tofino 2: the update needs one pass.
- Synapse does not generate it today. For a C NF that keeps this state in vectors
  (`dpdk-nfs/bursts`, scratch), the search returns a plan with every update on the switch and one
  rarely-taken recirculation, but the plan branches on the count before the register update that
  reads it, and the Tofino synthesizer aborts on the unbound value. Rewritten with a count that
  wraps at a power of two, the search sends the updates to the controller instead.
