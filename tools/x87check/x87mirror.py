"""Mirrors of the X87_EXACT emitters, instruction for instruction.

    python3 x87mirror.py <reference.txt>

where the reference is the output of x87diff.exe or x87replay.exe run WITHOUT
the sidecar (BFME_NO_X87=1), i.e. Rosetta's own x87.

Why this file exists
--------------------
There were already models here that derived each algorithm and scored 100%
against real x87. They were not enough. A model that gets the same answer by
slightly different arithmetic proves the algorithm, not the emitter. FSIN was
verified that way against 4000 samples, shipped, and then failed 2 in 20000:
the model summed rounded products where the emitter uses fused multiply-adds.

So these mirrors use exactly the operations the emitter emits, in the same
order, including every fma. When one of these scores 100% and the sidecar does
not, the bug is in the emission; when both fail the same way, the bug is in the
algorithm. That distinction is worth the duplication -- it is what localised the
fpatan argument-order bug in one step.

What each opcode needs
----------------------
fsin/fcos  reduce with pi rounded to 66 significant bits, then a 12-term sine
           series. fcos shifts by half a period rather than using a separate
           polynomial.
fpatan     no special constant: x87 is correctly rounded, so it is only a matter
           of evaluating atan2 to better than half an ulp.
fyl2xp1    x87 forms 1+x rounded to a 64-bit mantissa and takes log2 of THAT.
           The fast path instead works to preserve a small x's significance,
           which is what the instruction is advertised for and is not what the
           hardware does. Reproducing the loss is the whole fix.
fptan      same reduction as fsin, no quadrant sign (tan has period pi), but
           sin and cos cannot be divided near +-pi/2 where the cosine cancels
           away. Fold into a quarter period and swap the two series.
f2xm1      correctly rounded; evaluate as (T-1) + T*(2^v - 1) so that small x
           does not cancel, which is the reason the instruction exists.

All three finish by snapping the double-double onto the 64-bit grid before the
final round to 53, because x87 lands its result in an 80-bit register first.
"""
import math
import struct
import sys
from decimal import Decimal as D
from decimal import getcontext
from fractions import Fraction as F

getcontext().prec = 120


def bits(d):
    return struct.unpack("<Q", struct.pack("<d", d))[0]


def tod(h):
    return struct.unpack("<d", struct.pack("<Q", int(h, 16)))[0]


try:
    fma = math.fma
except AttributeError:  # python < 3.13
    def fma(a, b, c):
        if a == 0.0 or b == 0.0 or not (
            math.isfinite(a) and math.isfinite(b) and math.isfinite(c)
        ):
            return a * b + c
        return float(F(a) * F(b) + F(c))


# --- the double-double kernels the emitter uses, operation for operation ------

def two_prod(a, b):
    p = a * b
    return p, fma(a, b, -p)


def two_sum(a, b):
    s = a + b
    t = s - a
    e = s - t
    e = a - e
    t = b - t
    return s, e + t


def qts(a, b):  # |a| >= |b|
    s = a + b
    t = s - a
    return s, b - t


def dd_mul(ah, al, bh, bl):
    s1, s2 = two_prod(ah, bh)
    s2 = fma(ah, bl, s2)
    s2 = fma(al, bh, s2)
    return qts(s1, s2)


def dd_add(ah, al, bh, bl):
    s1, s2 = two_sum(ah, bh)
    s2 = s2 + (al + bl)
    return qts(s1, s2)


def dd_mul_d(ah, al, q):
    s1, s2 = two_prod(ah, q)
    s2 = fma(al, q, s2)
    return qts(s1, s2)


def dd_div(ah, al, bh, bl):
    q = [0.0] * 3
    rh, rl = ah, al
    for i in range(3):
        q[i] = rh / bh
        if i == 2:
            break
        ph, pl = dd_mul_d(bh, bl, q[i])
        rh, rl = dd_add(rh, rl, -ph, -pl)
    s, e = qts(q[0], q[1])
    return qts(s, e + q[2])


MAGIC = 6755399441055744.0  # 1.5 * 2^52; plain, NOT scaled by the exponent


def pow2(field):
    return tod(f"{(field << 52):016x}")


def round_lo_to_64(vh, vl):
    """Snap the low half onto the 64-bit mantissa grid of vh, keeping the pair."""
    if vh == 0.0 or not math.isfinite(vh):
        return vh, vl
    e = (bits(vh) >> 52) & 0x7FF
    t = vl * pow2(2109 - e)
    t = (t + MAGIC) - MAGIC
    return vh, t * pow2(e - 63)


def round64_then_53(vh, vl):
    """Collapse to a double the way an 80-bit register then a store would."""
    if vh == 0.0 or not math.isfinite(vh):
        return vh + vl
    e = (bits(vh) >> 52) & 0x7FF
    t = vl * pow2(2109 - e)
    t = (t + MAGIC) - MAGIC
    return fma(t, pow2(e - 63), vh)


def ddsplit(v):
    h = float(v)
    return h, float(v - D(h))  # D(h) is exact; D(repr(h)) is NOT -- see below


# --- constants, generated the same way the loader generates them --------------

PI = D(
    "3.14159265358979323846264338327950288419716939937510582097494459230781640628620899862803"
)
INV_PI66 = float.fromhex("0x1.45f306dc9c883p-2")
PI66_1 = float.fromhex("0x1.921fb54442d18p+1")
PI66_2 = float.fromhex("0x1.1a60000000000p-53")

SIN_SC = []
for _k in range(12):
    _c = F((-1) ** _k, math.factorial(2 * _k + 1))
    _h = float(_c)
    SIN_SC.append((_h, float(_c - F(_h))))


def _hp_atan(v):
    v = D(v)
    k = 0
    while abs(v) > D("0.02"):
        v = v / (1 + (1 + v * v).sqrt())
        k += 1
    s = D(0)
    t = v
    v2 = v * v
    n = 1
    sign = 1
    for _ in range(80):
        s += sign * t / n
        t *= v2
        n += 2
        sign = -sign
    return s * (D(2) ** k)


ATAN_TBL = [ddsplit(_hp_atan(D(j) / 16)) for j in range(17)]
ATAN_SER = [ddsplit(D((-1) ** k) / D(2 * k + 1)) for k in range(8)]
PIH, PIL = ddsplit(PI)
HPIH, HPIL = ddsplit(PI / 2)

LOG2E = D(1) / D(2).ln()
LOG2_NSEG, LOG2_NTERM = 64, 16
LOG2_TBL = [
    ddsplit((1 + D(min(j, LOG2_NSEG)) / LOG2_NSEG).ln() * LOG2E) for j in range(128)
]
LOG2_SER = [ddsplit(LOG2E * D((-1) ** i) / D(i + 1)) for i in range(LOG2_NTERM)]

EXP2_NSEG, EXP2_NTERM = 8, 12
EXP2_TBL = [ddsplit(D(2) ** (D(min(max(i - 8, -8), 8)) / 8)) for i in range(32)]
EXP2_SER = [ddsplit(LOG2E ** 0 * (D(2).ln() ** (n + 1)) / D(math.factorial(n + 1)))
            for n in range(EXP2_NTERM)]

TAN_NTERM = 12
TAN_SIN = []
TAN_COS = []
for _k in range(TAN_NTERM):
    _c = F((-1) ** _k, math.factorial(2 * _k + 1))
    _h = float(_c)
    TAN_SIN.append((_h, float(_c - F(_h))))
    _c = F((-1) ** _k, math.factorial(2 * _k))
    _h = float(_c)
    TAN_COS.append((_h, float(_c - F(_h))))
HPI66_H, HPI66_L = PI66_1 * 0.5, PI66_2 * 0.5
PI4 = float.fromhex("0x1.921fb54442d18p-1")

SIGN = 1 << 63


def xorbits(d, m):
    return tod(f"{bits(d) ^ m:016x}")


def frinta(v):  # round to nearest, ties away from zero
    f = math.floor(v)
    r = v - f
    if r > 0.5:
        return f + 1.0
    if r < 0.5:
        return f
    return f + 1.0 if v >= 0 else f


# --- the emitters ------------------------------------------------------------

def emu_sincos(x, cos=False):
    n = fma(x, INV_PI66, 0.5) if cos else x * INV_PI66
    n = frinta(n)
    qn = int(n)
    if cos:
        n = n - 0.5
    p, e = two_prod(n, PI66_1)
    rh, rl = two_sum(x, -p)
    rl = rl - e
    p2, e2 = two_prod(n, PI66_2)
    rh, rl = dd_add(rh, rl, -p2, -e2)
    r2h, r2l = dd_mul(rh, rl, rh, rl)
    ah, al = SIN_SC[11]
    for k in range(10, -1, -1):
        ah, al = dd_mul(ah, al, r2h, r2l)
        ah, al = dd_add(ah, al, *SIN_SC[k])
    ah, al = dd_mul(ah, al, rh, rl)
    return xorbits(round64_then_53(ah, al), (qn & 1) << 63)


def emu_atan2(y, x):
    xsgn = (bits(x) ^ bits(y)) & SIGN
    # the quadrant comes from x's sign BIT, so atan2(y, -0.0) is +-pi
    xmask = (1 << 64) - 1 if (bits(x) >> 63) else 0
    ysgn = bits(y) & SIGN
    pih = tod(f"{(bits(xorbits(PIH, ysgn)) & xmask):016x}")
    pil = tod(f"{(bits(xorbits(PIL, ysgn)) & xmask):016x}")

    ay, ax = abs(y), abs(x)
    fold = ay > ax
    num, den = (ax, ay) if fold else (ay, ax)
    tsgn = SIGN if fold else 0
    if den == 0.0:
        den = 1.0  # both inputs were zero; the addend supplies 0 or +-pi
    fmask = (1 << 64) - 1 if tsgn else 0
    hh = tod(f"{(bits(HPIH) & fmask):016x}")
    hl = tod(f"{(bits(HPIL) & fmask):016x}")

    zh, zl = dd_div(num, 0.0, den, 0.0)
    j = max(0, min(16, int(frinta(zh * 16.0))))
    c = float(j) * 0.0625
    nh, nl = dd_add(zh, zl, -c, 0.0)
    dh, dl = dd_mul(zh, zl, c, 0.0)
    dh, dl = dd_add(dh, dl, 1.0, 0.0)
    uh, ul = dd_div(nh, nl, dh, dl)
    u2h, u2l = dd_mul(uh, ul, uh, ul)
    sh, sl = ATAN_SER[7]
    for k in range(6, -1, -1):
        sh, sl = dd_mul(sh, sl, u2h, u2l)
        sh, sl = dd_add(sh, sl, *ATAN_SER[k])
    sh, sl = dd_mul(sh, sl, uh, ul)
    ah, al = dd_add(*ATAN_TBL[j], sh, sl)
    ah, al = xorbits(ah, tsgn), xorbits(al, tsgn)
    ah, al = dd_add(hh, hl, ah, al)
    ah, al = xorbits(ah, xsgn), xorbits(al, xsgn)
    ah, al = dd_add(ah, al, pih, pil)
    return round64_then_53(ah, al)


def emu_yl2xp1(y, x):
    sh, sl = two_sum(1.0, x)
    sh, sl = round_lo_to_64(sh, sl)  # t: at most a 64-bit mantissa
    if sh <= 0.0 or not math.isfinite(sh):
        return float("nan")
    e = (bits(sh) >> 52) & 0x7FF
    k = float(e - 1023)
    scale = pow2(2046 - e)
    mh, ml = sh * scale, sl * scale  # exact
    uh, ul = two_sum(mh - 1.0, ml)
    j = int(frinta(uh * float(LOG2_NSEG))) & 127
    c = float(j) / LOG2_NSEG
    nh, nl = dd_add(uh, ul, -c, 0.0)
    vh, vl = dd_div(nh, nl, 1.0 + c, 0.0)
    qh, ql = LOG2_SER[LOG2_NTERM - 1]
    for i in range(LOG2_NTERM - 2, -1, -1):
        qh, ql = dd_mul(qh, ql, vh, vl)
        qh, ql = dd_add(qh, ql, *LOG2_SER[i])
    lh, ll = dd_mul(qh, ql, vh, vl)
    lh, ll = dd_add(*LOG2_TBL[j], lh, ll)
    lh, ll = dd_add(lh, ll, k, 0.0)
    rh, rl = dd_mul(lh, ll, y, 0.0)
    return round64_then_53(rh, rl)


def round_lo_keep(vh, vl):
    return round_lo_to_64(vh, vl)


def emu_tan(x):
    n = frinta(x * INV_PI66)
    p, e = two_prod(n, PI66_1)
    rh, rl = two_sum(x, -p)
    rl = rl - e
    p2, e2 = two_prod(n, PI66_2)
    rh, rl = dd_add(rh, rl, -p2, -e2)
    sgn = bits(rh) & SIGN
    ah, al = xorbits(rh, sgn), xorbits(rl, sgn)      # |r|
    dh, dl = dd_add(HPI66_H, HPI66_L, -ah, -al)      # pi66/2 - |r|
    fold = ah > PI4
    bh, bl = (dh, dl) if fold else (ah, al)
    q2h, q2l = dd_mul(bh, bl, bh, bl)
    sh, sl = TAN_SIN[TAN_NTERM - 1]
    for k in range(TAN_NTERM - 2, -1, -1):
        sh, sl = dd_mul(sh, sl, q2h, q2l)
        sh, sl = dd_add(sh, sl, *TAN_SIN[k])
    sh, sl = dd_mul(sh, sl, bh, bl)
    ch, cl = TAN_COS[TAN_NTERM - 1]
    for k in range(TAN_NTERM - 2, -1, -1):
        ch, cl = dd_mul(ch, cl, q2h, q2l)
        ch, cl = dd_add(ch, cl, *TAN_COS[k])
    nh, nl = (ch, cl) if fold else (sh, sl)
    deh, del_ = (sh, sl) if fold else (ch, cl)
    th, tl = dd_div(nh, nl, deh, del_)
    return xorbits(round64_then_53(th, tl), sgn)


def emu_f2xm1(x):
    j = int(frinta(x * 8.0))
    idx = (j + 8) & 31
    v = x - float(j) / 8.0                            # exact
    ph, pl = EXP2_SER[EXP2_NTERM - 1]
    for n in range(EXP2_NTERM - 2, -1, -1):
        ph, pl = dd_mul(ph, pl, v, 0.0)
        ph, pl = dd_add(ph, pl, *EXP2_SER[n])
    eh, el = dd_mul(ph, pl, v, 0.0)                   # 2^v - 1
    th, tl = EXP2_TBL[idx]
    mh, ml = dd_mul(th, tl, eh, el)
    sh, sl = dd_add(th, tl, -1.0, 0.0)
    rh, rl = dd_add(sh, sl, mh, ml)
    return round64_then_53(rh, rl)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__.strip().splitlines()[2].strip())
    rows = {"fsin": [], "fcos": [], "fptan": [], "f2xm1": [],
            "fpatan": [], "fyl2xp1": []}
    with open(sys.argv[1], encoding="utf-8", errors="replace") as fh:
        for line in fh:
            f = line.split()
            if len(f) == 3 and f[0] in ("fsin", "fcos", "fptan", "f2xm1"):
                rows[f[0]].append((f[1], None, f[2]))
            elif len(f) == 4 and f[0] in ("fpatan", "fyl2xp1"):
                rows[f[0]].append((f[1], f[2], f[3]))
    if not any(rows.values()):
        sys.exit(f"no data rows in {sys.argv[1]} -- did the reference run produce output?")
    worst = 0.0
    for op, cases in rows.items():
        if not cases:
            print(f"  {op:8s} no cases in the reference")
            continue
        ok = 0
        tested = 0
        shown = []
        for a, b, want in cases:
            if op == "fsin":
                got = emu_sincos(tod(a))
            elif op == "fcos":
                got = emu_sincos(tod(a), cos=True)
            elif op == "fptan":
                got = emu_tan(tod(a))
            elif op == "f2xm1":
                if abs(tod(a)) > 1.0:
                    continue        # undefined outside its domain, not counted
                got = emu_f2xm1(tod(a))
            elif op == "fpatan":
                got = emu_atan2(tod(a), tod(b))
            else:
                if tod(b) <= -1.0:
                    continue
                got = emu_yl2xp1(tod(a), tod(b))
            tested += 1
            if bits(got) == int(want, 16):
                ok += 1
            elif len(shown) < 3:
                shown.append((a, b, bits(got), int(want, 16)))
        n = tested if tested else len(cases)
        rate = 100.0 * (n - ok) / n
        worst = max(worst, rate)
        skipped = len(cases) - n
        note = f", {skipped} outside the defined domain" if skipped else ""
        print(f"  {op:8s} {ok}/{n}  {100.0 * ok / n:7.3f}%  ({n - ok} differ{note})")
        for a, b, g, w in shown:
            operands = a if b is None else f"{a} {b}"
            print(f"      {operands}  got {g:016X} want {w:016X}")
    print()
    print(f"worst per-opcode divergence: {worst:.3f}%")
    return 0


if __name__ == "__main__":
    sys.exit(main())
