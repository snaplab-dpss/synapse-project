#!/usr/bin/env python3

# Prints, for each decision tree file given, the size arguments a tree that holds it must be
# allocated with: <capacity>,<bins>:...:<bins>. The capacity is the number of nodes rounded up to
# a power of two; a feature's bins are one more than its distinct thresholds.

import sys

NUM_FEATURES = 7


def sizes(path: str) -> str:
    nodes = 1
    thresholds = [set() for _ in range(NUM_FEATURES)]
    for line in open(path):
        step = line.split()
        if step and step[0] == "split":
            nodes += 2
            thresholds[int(step[2])].add(int(step[3]))

    capacity = 1
    while capacity < nodes:
        capacity *= 2

    return f"{capacity}," + ":".join(str(len(t) + 1) for t in thresholds)


if __name__ == "__main__":
    for path in sys.argv[1:]:
        print(f"{path},{sizes(path)}")
