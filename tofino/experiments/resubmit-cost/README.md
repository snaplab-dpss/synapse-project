# What does a resubmit cost?

**Question.** When every packet takes a second trip through the ingress pipeline by resubmit, how
much of the offered load still gets through? A resubmitted packet passes no port on its way back
in, so any loss is the pipeline's own packet-rate limit.

**Program.** `resubmit-cost.p4` sends every packet from a routed port back out of the port the
controller maps it to, on its first pass (`mode forward`) or after one resubmit (`mode resubmit`).
A direct counter gives the packets per pass. `resubmit-cost.py` is the controller.
Two more questions were answered with the same program: `mode mirror` and `mode resubmit-mirror`
also send an ingress mirror copy of every packet to one port, whose egress counts and drops it,
and `mode broadcast` copies every packet to a set of ports, N times each, to read on the far end
of the cables how much the DUT can emit.

**Measurement.** `eval/tput_resubmit_cost.py -c <config>` offers the generator's maximum rate on
every client port at 64, 128 and 256 B in both modes, and writes DUT ingress, DUT egress and the
pass counters to `eval/data/tput_resubmit_cost.csv`.

**Model test.** `tests/resubmit_cost.py` (root, SDE container): one port per pipe, every packet comes
back unchanged on its own port, with one pass per packet in the forward and mirror modes and two
in every resubmit mode, and one mirror copy per packet in the mirror modes.

**Takeaways** (Tofino 2 DUT, SDE 9.13.4, 2026-12-11; the generator delivers 102-108 Mpps per port
at 64 B; DUT ports 3-8 are in pipe 1 and 9-16 in pipe 2).

- Resubmit is per pipe: a resubmitted packet goes back to its own port's ingress buffer and through
  the same pipe ("Switch Architecture Specification: 10k device family", section 3.2.1.3).
- Under the pipe's packet rate, resubmitting every packet loses nothing: 128 B and 256 B with 8
  ports in the pipe, and 64 B with 6 ports (1.23 Gpps of passes) or 7 ports (1.48 Gpps).
- A Tofino 2 pipe carries about 1.5 Gpps of passes: 1.48 Gpps is lossless, 1.51 Gpps loses
  0.5-0.7%. Those drops are counted as internal drops of each port's ingress packet buffer,
  before the first pass.
- Offered 1.66-1.73 Gpps of passes (64 B, 8 ports), ONE port of the pipe stops forwarding for good
  within about 0.1 s (ports 15, 15, 14, 16, 15 over five runs). Its MAC still receives every frame
  without error, the parser reports no drop or error, and its ingress packet buffer discards
  everything; the packets it had resubmitted never made their second pass. It stays that way in
  forward mode.
- On the full testbed (30 ports in 4 pipes, 2328 Mpps at 64 B, 77.6 Mpps per port) resubmitting
  every packet loses nothing and no port gets stuck: a full 8-port pipe is asked for 1.24 Gpps of
  passes. The same at 128 B and 256 B (`eval/data/tput_resubmit_cost_30ports.csv`).
- Resubmitting with resubmit data (`mode resubmit-data`) gets a port stuck just the same, so it is
  not about how the program resubmits. Setting drop_ctl on the first pass cancels the resubmit (model).
- Disabling and re-enabling the stuck port does not clear it (link back up, 2.28 M frames
  received, 0 transmitted). Restarting bf_switchd does.

- The standard port statistics ($PORT_STAT) show nothing on a stuck port, and the driver shell
  (bfshell -f) returned no output in most attempts, on the DUT and on the model: neither is a way
  for the harness to detect one.
- The harness's stable-throughput search starts at the maximum rate, so against `mode resubmit` at
  64 B it sticks a port at its first step. As it was, every later step then fails its warm-up (the
  stuck port's share, 7.14% of 14 ports, is lost at any rate) and the search reports 0 Mpps. With
  the recovery in `Experiment.find_stable_throughput` (a warm-up that passed earlier in the search
  and no longer does restarts the DUT) the same search restarts the DUT twice and finds 1304 Mpps,
  93.1 Mpps per port: 1.49 Gpps of passes in the 8-port pipe.

`eval/tput_resubmit_cost.py` checks that every port echoes before each warm-up and restarts the
DUT's bf_switchd when one does not. `--search recover no-recover` runs the stable-throughput search
with and without the recovery.

**What limits the testbed, and what the DUT can do beyond it** (same day, 30 ports, 64 B).

- The testbed's 2,328 Mpps ceiling is the TG's (Tofino 1, two pipes), not the DUT's. A TG pipe
  carries about 1.204 Gpps in each direction: with all 16 ports of one TG pipe (9-24) the echo
  gets 1,203.9 Mpps. What the DUT returns shares a TG pipe's ingress with the generator's stream;
  a DUT that only counts and drops raised the load by 3.4% (2,407 Mpps), where each TG pipe's
  egress is the limit. Skipping the TG's egress stages or broadcasting in two steps gains nothing.
- With 8 ports (one DUT pipe, 9-16) neither switch is the limit: 863.2 Mpps, 107.9 Mpps per port,
  all the generator supplies.
- On those 8 ports the stable-throughput search with every packet resubmitted finds 744.7 Mpps
  (1,489 Mpps of passes), 13.7% under the single-pass 863.2 Mpps, which itself is a lower bound.
- `--dut-broadcast 1 2` (`eval/data/tput_dut_broadcast.csv`): fed 80.3 Mpps on one port, the DUT
  emits 2,407.9 Mpps with one copy per port and 4,467 Mpps with two, every port at 148.9 Mpps,
  the line rate of 100G at 64 B, and 1,191 Mpps per 8-port pipe on all pipes at once. The frame
  and byte counts of the DUT's MACs equal those of the TG's MACs at the other end of the cables.
  Only the DUT's traffic manager, egress and ports carry that load; its ingress sees the one stream.
- Mirroring every packet (`eval/data/tput_resubmit_cost_mirror_30ports.csv`) loses none of the
  echoed traffic, with or without the resubmit. About 149 Mpps of copies reach the mirror port's
  egress, one 100G port's worth; the traffic manager discards the rest.
- In both five-mode runs the load the TG delivers falls from 2,329 to about 2,209 Mpps after
  30-40 s and stays there, whatever the mode, without loss at the DUT. Not explained.
