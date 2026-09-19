#!/usr/bin/env python3
"""Pair two sim-oracle runs by simulation state and report whether they agree.

The resource counter is a deterministic function of the simulation and does not
move with the camera, so two frames whose counter crops are pixel-identical are
at the same logic frame. Comparing the rest of those frames then asks the only
question that matters: did the two builds simulate the same game?
"""
import sys, pathlib
from PIL import Image, ImageChops

COUNTER = (60, 1352, 215, 1398)   # the resource number, nothing else


def load(d):
    out = []
    for p in sorted(pathlib.Path(d).glob("f*.png"),
                    key=lambda q: int(q.stem[1:])):
        try:
            im = Image.open(p).convert("RGB")
        except Exception:
            continue
        if im.size != (2560, 1440):
            continue
        out.append((p.name, im.crop(COUNTER).tobytes(), im))
    return out


def main():
    if len(sys.argv) < 3:
        sys.exit("usage: sim-oracle.py <runA dir> <runB dir>")
    a, b = load(sys.argv[1]), load(sys.argv[2])
    if not a or not b:
        sys.exit(f"not enough frames: {len(a)} and {len(b)}")
    bykey = {}
    for name, key, im in b:
        bykey.setdefault(key, (name, im))
    pairs = [(na, *bykey[ka], ia) for na, ka, ia in a if ka in bykey]
    print(f"frames: {len(a)} and {len(b)}; matched on simulation state: {len(pairs)}")
    if not pairs:
        sys.exit("no shared simulation state -- the runs never lined up, so this "
                 "says nothing. Capture longer or check the crop.")
    worst = 0
    for na, nb, ib, ia in pairs:
        d = ImageChops.difference(ia, ib).convert("L")
        n = sum(d.histogram()[24:])
        worst = max(worst, n)
        print(f"  {na} vs {nb}: {n} pixels differ")
    total = 2560 * 1440
    print()
    if worst <= total // 2000:
        print("VERDICT: the simulations agree at every shared point.")
    else:
        print(f"VERDICT: they DIVERGE -- worst frame differs by {worst} pixels "
              f"({100.0*worst/total:.2f}%).")


if __name__ == "__main__":
    main()
