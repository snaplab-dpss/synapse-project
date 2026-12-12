# NetBeacon (expert baseline)

Tofino implementation of NetBeacon, an in-switch traffic classifier: per-flow features are kept
in registers and multi-phase tree models are evaluated with match-action tables. We use it as an
**expert baseline** to compare against synapse-synthesized solutions.

Upstream docs are preserved in [`README.upstream.md`](README.upstream.md).

## Credit

**All credit for the NetBeacon design and implementation belongs to its original authors.** This
directory is an adaptation of existing work; our contribution is limited to the portability edits
listed below.

- **Paper:** Guangmeng Zhou, Zhuotao Liu, Chuanpu Fu, Qi Li, Ke Xu. *An Efficient Design of
  Intelligent Network Data Plane.* USENIX Security 2023.
- **Source:** [IDP-code/NetBeacon](https://github.com/IDP-code/NetBeacon), directory
  `switch/data_plane/` (`switch.p4` is `p4/netbeacon.p4` here).
- **License:** MIT ([`LICENSE`](LICENSE)), preserved unchanged.

## Layout

```
netbeacon.py          controller: ports, table entries, and (--learn) the digest loop
entries.json          the trained models as table entries, converted once from upstream's pickles
convert_entries.py    the converter (kept for provenance)
convert_models.py     upstream's trained trees -> the decision tree files of dpdk-nfs/netbeacon/models
p4/netbeacon.p4       data plane (upstream switch.p4)
p4/headers.p4         upstream, unchanged
p4/parsers.p4         upstream, unchanged
p4/util.p4            upstream, unchanged
p4/Makefile           APP := netbeacon; includes tofino/tools/Makefile
```

## Changes vs. upstream

1. **Tofino 2 include guard.** `#include <tna.p4>` became
   `#if __TARGET_TOFINO__ == 2 / #include <t2na.p4> / #else / #include <tna.p4> / #endif`.
2. **Stage pins removed.** The 26 `@pragma stage N` annotations were deleted. They place the
   tables on Tofino 1's 12 stages; on Tofino 2 the compiler places them.

3. **One recirculation port per pipe.** Upstream recirculates through port 68, a Tofino 1 port.
   `select_recirc_port` sends a packet to the recirculation port of the pipe it arrived on (6, 128,
   256, 384, keyed by `ingress_port[8:7]`), as `tofino/experts/smartcookie` and `tofino/experts/switcharoo` do, and
   a packet counts as recirculated when it arrives on any of the four (upstream: on port 68).
4. **Every packet leaves through the port it arrived on.** Upstream sends everything to port 65.
   Our measurement reflects traffic to its ingress port, and NetBeacon recirculates the packet
   itself, so on the second pass the original port is gone. The first pass therefore stores it in
   the Ethernet destination address and the second pass reads it back. Upstream zeroes that field
   on every packet ("for filter"); it still is zero on every packet that leaves.

`headers.p4`, `parsers.p4` and `util.p4` are unmodified (the `egress_port` and `recirculate_port`
macros in `headers.p4` are now unused).

## Resources (Tofino 2, bf-p4c 9.13.4)

Compiles with 0 errors (18 warnings: unused blocks, an uninitialised parser out-parameter, tables
without a size, a renamed table key). 15 of 20 stages, all in ingress. Totals from
[`p4/netbeacon-resources.txt`](p4/netbeacon-resources.txt): SRAM 186, map RAM 150, TCAM 90,
stateful ALUs 13, gateways 42, exact-match crossbar 107 B, ternary crossbar 242 B, hash bits 336.

## Controller

Upstream's `controller.py` targets Python 2.7 and loads its entries from two pickles.
`netbeacon.py` replaces it, in the style of our other expert controllers:

- it brings up front-panel ports 1-32 and installs the 7,630 entries of `entries.json`, then exits;
- with `--learn` it instead stays and installs the class of each determined flow in `Flow_result`
  (both directions) from the data plane's digests, with upstream's policy: at 1,500 flows the 10
  oldest are removed.

`entries.json` is produced once by `convert_entries.py` from upstream's two pickles
(`python3 -I convert_entries.py <upstream>/switch/control_plane entries.json`). Table, key, action
and data names and the arithmetic on the class probabilities are upstream's (`load_tb_*`). The
shipped models are for one task: three classes of peer-to-peer applications.

## Running

On the Tofino 2 model, from `tests/` inside the SDE container:

```
sudo -E ./netbeacon.py --p4 ../tofino/experts/netbeacon/p4/netbeacon.p4 --controller ../tofino/experts/netbeacon/netbeacon.py --up
```

## Status

Compiles for Tofino 2 and runs on the model. `tests/netbeacon.py` passes: the class of every packet
is checked against the reference inside it, a Python model of the classifier built from
`entries.json`, for untracked flows, tracked flows up to the final class at the 2048th packet, both
directions, and paced flows. `--learn` was run alongside it and installs the determined flow.

## Behaviour worth knowing

Found while matching the reference to the model; none of it is changed here.

- **Two clock artefacts.** The clocks are the low 32 bits of the nanosecond timestamp, so they wrap
  every 4.29 s. For the first 268 ms of each period a never-used slot looks recently used and a new
  flow is not tracked from its first packet (measured: a contiguous 268 ms window per period). The
  gap between two packets that straddle a wrap is not counted towards the minimum gap. The test
  tolerates both, for the expert only.
- **Before the first inference point** a tracked flow's packets carry the per-packet class of its
  first packet, not their own.
- **A final class is reported as 50 + class** (51-53 in the TTL), from the registers and from
  `Flow_result` alike.
- **There is no flow model for the 1024th packet**: the packet is recirculated and the class stays.
- **The square is approximate**: the stateful ALU squares a number after keeping its four most
  significant bits. The variance feature is built from it.
- **IPv4 that is neither TCP nor UDP** is rejected by the parser but still classified and sent back.
