#!/usr/bin/env python3
"""The whitelist as the C NF takes it: each box of rules.json as prefixes over
(protocol, packets, total length), one per line as <protocol>,<packets>,<bytes>/<bits>.

    python3 convert_rules.py rules.json > ../../../dpdk-nfs/horuseye/whitelist.txt
"""

import json
import sys

# The NF keeps a total length in 32 bits.
LENGTH_BITS = 32


def prefixes(low: int, high: int) -> list[tuple[int, int]]:
    """The fewest (value, leading bits) prefixes that cover low..high."""
    covered = []
    while low <= high:
        size = low & -low if low else 1 << LENGTH_BITS
        while size > high - low + 1:
            size >>= 1
        covered.append((low, LENGTH_BITS - size.bit_length() + 1))
        low += size
    return covered


def main() -> None:
    with open(sys.argv[1]) as f:
        rules = json.load(f)
    for rule in rules:
        for packets in range(rule["packets"][0], rule["packets"][1] + 1):
            for value, bits in prefixes(rule["bytes"][0], rule["bytes"][1]):
                print(f"{rule['protocol']},{packets},{value}/{bits}")


if __name__ == "__main__":
    main()
