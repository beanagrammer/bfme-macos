# Patch for x87sidecar: bit-exact x87 transcendentals

`x87sidecar-0002-exact-trig.patch` applies to
[athei/x87sidecar](https://github.com/athei/x87sidecar) at **v1.6.0** and adds
`X87_EXACT=1`, which makes every x87 transcendental BFME reaches match real x87
for about a tenth of a second of extra level load and no measurable frame rate.

## Why

BFME is a lockstep RTS: only inputs cross the network, every client re-derives
the same state, and one differing bit desynchronises the match. The JIT's
inline transcendentals disagree with real x87 on most inputs. That was
confirmed to break a real online game, and confirmed fixed, for the opcodes
done at the time, by running x87 on stock Rosetta instead.

## What x87 actually computes

Each opcode turned out to have a specific, discoverable quirk. None of them is
"be more accurate" -- twice, being more accurate than x87 was the bug.

**`fsin` / `fcos`** reduce the argument using **pi rounded to 66 significant
bits**, then round correctly. Over 2500 inputs:

| reduction constant | matches real x87 |
| --- | --- |
| pi to 53 bits | 60.9% |
| pi to 64 bits | 93.4% |
| **pi to 66 bits** | **100.0%** |
| pi to 80 bits | 98.7% |
| the host's libm | 95.4% |

Correct rounding against the *true* pi disagrees with x87 on ~5% of inputs and
by up to 393 ulp for large arguments.

**`fpatan`** needs no special constant: x87 is correctly rounded here, so the
whole job is evaluating atan2 to better than half an ulp.

**`fyl2xp1`** computes `y * log2(1+x)`, and exists so that a small `x` keeps
its significance. x87 does not deliver that: it forms `1+x` **rounded to a
64-bit mantissa** and takes log2 of that value, throwing away whatever fell off
the end. For `x` near 1e-6 the discarded part dominates, which is why the
disagreement looked so large and so erratic. Reproducing the loss is the entire
fix -- it moves the opcode from 50% agreement to exact on 20000/20000.

The fast path had gone to real trouble to avoid this, with a log1p-style
correction term, on the reasonable assumption that losing `x` was a bug.

**`f2xm1`** is simply correctly rounded (624/624 on `|x| <= 1`).

All of them land the result in an 80-bit register and only then round to the 53
bits the control word asks for, so a 106-bit double-double has to be snapped
onto the 64-bit grid before the final round.

## Measured

Same machine, same script, back to back, at 2560x1440:

| | skirmish load | in-game |
| --- | --- | --- |
| stock v1.6.0 (`X87_EXACT=0`) | 18.85 s | 38.5 fps |
| **this patch, `X87_EXACT=1`** | **18.96 s** | **38.5 fps** |
| JIT disabled entirely | 311.5 s | 33.8 fps |

Agreement with real x87. The block counts come from `X87_OPLOG=1` over one
real skirmish, counting distinct translated blocks that contain the opcode:

| opcode | blocks | fast path | this patch |
| --- | --- | --- | --- |
| `fsin` | 67 | 63% differ | 0.01% |
| `fcos` | 59 | 70% differ | 0.01% |
| `fpatan` | 17 | 29% differ | **0%** |
| `fptan` | 15 | 39% differ | 0.03% |
| `fsincos` | 2 | 0% | 0% |
| `fyl2xp1` | 1 | 50% differ (in domain) | **0%** |
| `f2xm1` | 1 | 67% differ | **0%** in domain |
| `fldl2e` then `fmulp` | 1 | 22% differ | unfixed, see below |
| `fldpi` | 1 | 25% differ when used | unfixed, see below |
| `fsqrt` | -- | 0% (the control) | 0% |

## What the block counts corrected

An earlier version of this file said BFME "never reaches `f2xm1`, `fyl2x`,
`fptan`, `fprem` or `fsincos`". That was wrong, and it was load-bearing:
`fptan` is the fourth most common transcendental in the game and was 39% wrong.
Everything else here was being tuned while the second largest divergence sat
unmeasured.

`X87_OPLOG=1` tallies every x87 opcode the game translates, and prints the full
instruction sequence of any block that loads an 80-bit value. Run it over an
actual match rather than reasoning about which opcodes a game "should" use.

One caveat about reading it. Only `fld`, `fstp`, `fbld` and `fbstp` take an
80-bit memory operand; x87 arithmetic takes m32 and m64 only. An earlier
version tagged any opcode whose operand size field read as S80, which produced
`fmul [80-bit]` and `nop [80-bit]` and sent a whole investigation after an
instruction form that does not exist. The tally only tags the four opcodes that
can really carry one.

## fptan

Same 66-bit pi reduction as `fsin`, and tan has period pi so there is no
quadrant sign to undo. The part that is not obvious is that sin and cos cannot
simply be divided: near +-pi/2 the cosine series cancels to nothing and the
quotient loses every bit. Folding |r| into a quarter period and swapping which
series is the numerator holds the denominator above 0.7. The fold decision has
to be taken twice, under a saved NZCV each time, because the values it selects
between do not exist when it is first made.

## f2xm1

Correctly rounded, so the only trick is avoiding the cancellation that forming
`2^x` and subtracting 1 would cause for small x -- which is the whole reason
the instruction exists. With `T = 2^(j/8)` from a table and `v = x - j/8`
exact:

    2^x - 1 = (T - 1) + T * (2^v - 1)

and the second factor comes from a series with no constant term, so nothing
cancels. Exact on 4153/4153 inside `|x| <= 1`. Outside that the instruction is
undefined and this makes no attempt to match.

## The fsin residual

**It is not a precision problem, and the measurement says so.** Over 500,000
samples: `fsin` 6 differing rows, `fptan` 10, `fsincos` 7, `fcos` 1. Each of
those 24 inputs computed to 140 decimal digits and correctly rounded to 53
bits gives: **ours is the correctly rounded answer on 13 of them, Rosetta's
on 11.** Both implementations are inside one ulp of the truth and disagree
about which side. A more accurate sine moves the 13 and leaves the 11.

The only way to zero is to compute what Rosetta computes. That routine is at
file offset `0x13b34`-`0x14664` in
`/Library/Apple/usr/libexec/oah/libRosettaRuntime`: 716 instructions, **zero
floating-point instructions**, reducing by 2/pi as `0xDBC095777A5CF72D` and
subtracting `0x921FB54442D18469`. Find it again by grepping `otool -tV` for
`movk ... #0x243f, lsl #48`.

Be warned about the size of that job. It is not a set of callable per-opcode
routines: `0x102e4` is one function entered as `(ptr, mantissa, sign_exp,
ptr)`, it spans about 17KB, and **six of its seven call sites are inside
itself**. There is no opcode selector — x3 is a pointer at every one. Getting
from there to "compute fsin" means reconstructing the control flow of a
stripped 17KB function, whether the plan is to call it or to reimplement it.
A scalar call would at least avoid what broke `X87_STOCK_OPS`, which handed
over whole blocks and lost the x87 stack.

### What the residual looks like from outside


Two inputs in 20000 still differ, both by 1 ulp. The cause is settled, and it
is not something this patch can fix.

Storing with `fstpt` at `PC=64` instead of to a double shows x87's own answer
at full mantissa width. Against the true sine of the exactly-reduced argument,
over 1500 inputs:

| | |
| --- | --- |
| mean error | -0.003 ulp64 |
| standard deviation | 0.32 ulp64 |
| largest | 1.08 ulp64 |
| beyond 0.6 ulp64 | 59 of 1502 |

Correct rounding would cap at 0.5, so x87's sine simply carries its own
approximation error of about an ulp at 64-bit width -- which is what Intel
documents. The two failing inputs sit at +0.69 and +0.59 ulp64.

Binning that error by the reduced argument gives a mean indistinguishable from
zero in every bin, so it is not a smooth function of `r` and cannot be fitted
as a correction term. It would need Intel's actual polynomial.

Things that were ruled out along the way, each cheap to re-check:

* Sweeping the reduction constant from 64 to 80 bits never reaches 100%. 66
  bits fixes almost everything and breaks these two; 64 bits fixes these two
  and breaks forty others.
* Rounding the reduced argument to 64 bits, as an x87 register would, changes
  nothing -- nor does rounding each Cody-Waite step to 64 bits, which is how
  x87 would actually carry the reduction.
* Computing the sine of the exactly-reduced argument in 120 digits agrees with
  *our* answer, not x87's.
* Generating 2500 inputs that land near a 53-bit rounding midpoint and asking
  x87 directly: every disagreement sits within 0.0005 of the midpoint, and
  even there only about 10% flip.

What is left is a ~1e-4 chance per *distinct* near-midpoint argument, against
63% before.

## Everything that is not a transcendental

Worth stating because it was never measured before: with the control word at
0x027F, x87 rounds the mantissa to 53 bits but keeps a **15-bit exponent**,
while the JIT holds intermediates in ARM doubles with 11. A product that
overflows a double and is then divided back into range is finite on x86 and
infinite in the JIT, and nothing about that would show up in an `fsin`
comparison.

`x87ops.exe` tests that directly, with chains whose intermediate is left on the
x87 stack. Results over 5000 cases each:

| | game-plausible magnitudes | including 1e+-300 |
| --- | --- | --- |
| `fadd` `fsub` `fmul` `fdiv` | 0% | up to 0.04% |
| `fprem` | 0% | 20.4% |
| `fscale` `frndint` `fsqrt` | 0% | 0% |
| `(a*b)/c`, `(a/b)*c` chains | 0% | 1.2% |
| sum of products | 0% | 0% |

So the arithmetic base is sound for anything this game does. Every divergence
needs either an intermediate outside the double exponent range or a denormal
result.

## The constant loads, now fixed

`FLDPI` and friends load a 64-bit mantissa. The sidecar stores every register
as a double, so eleven bits were gone before anything read the register, and
multiplying by pi disagreed with real x87 on a quarter of inputs.

Fixed in the X87 IR lowering, where the constant node feeds the arithmetic node
directly and the full bit pattern is still visible. `FAdd`, `FSub`, `FMul` and
`FDiv` form the exact result against the whole 64-bit constant and round once.
Both operand orders are covered; the game loads the value first and the
constant second, which is a different path from the obvious one.

Correcting this in `try_fuse_fld_arithp` does nothing -- that fusion never sees
a constant load in this build, confirmed by instrumenting it and getting zero
hits. The IR path is where these go.

## The 80-bit values

`X87State.st` is `double[8]`, deliberately: the comment says the 80-bit format
is dropped, and the 8-byte stride is what makes scaled register-offset
addressing possible. But BFME uses `long double`.

**How much?** One skirmish translates **19** blocks containing `fld m80` and
**14** containing `fstp m80`. An earlier figure of 516 and 471 in this file was
wrong by a factor of 27, and wrong in a way worth knowing about: the IR does
not clear unused operand slots between instructions, so `operands[1]` usually
still holds the *previous* instruction's memory reference. An `FWAIT`, which
has no operands at all, comes through carrying a verbatim copy of the `FLD`
before it. Counting an 80-bit operand found in either slot turns every 32-bit
load that happens to follow one into another 80-bit load.

Read `operands[0]`. If a shape looks impossible for x86 -- the inflated census
produced `fmul` with an 80-bit memory operand, which is not an instruction --
that is the tell.

### Storage: fixed

The original bytes go to a side table tagged with the double they narrowed to,
and an 80-bit store puts them back while the register still holds that exact
double. Because a 53-bit precision control makes every arithmetic result 53
bits, a mismatched tag correctly reads as "no saved value", so arithmetic never
has to clear anything. That is what keeps it off the hot path: load stays at
18.93 s and 38.2 fps.

A round trip went from 99.92% differing to zero. Three things had to be right,
and each one failed silently first:

* **The table cannot live in the constants.** They share a page with
  `OUR_HANDLER` and must stay read-execute. Stores into them are dropped with
  no fault whatsoever, so the mechanism simply did nothing. The loader now
  allocates a writable guest page and publishes its address.
* **The original bytes cannot be parked on SP** across the conversion. That
  trips Rosetta's `arm runtime stack is in use` assertion when a signal lands
  mid-sequence. They go in FPRs instead, which are a separate pool from the
  GPRs the conversion needs.
* **Both halves must fit in two or three scratch GPRs.** An earlier version
  shuttled the bytes through integer registers, needed five, and never emitted
  at exactly the sites that mattered -- the ones with three free. Storing
  straight from FPRs fixed it.

Debugging that took sentinels, not reasoning: write a recognisable constant
from the emitter and see whether it appears. Reading `0x3FF921FB54442D18` back
out of the "shadow" is how the offset bug below was found.

### Operands: fixed, and not what BFME does

An 80-bit value used directly as an arithmetic operand differed on 25-59% of
inputs, because x87 multiplies with all 64 mantissa bits and the register file
holds 53.

Where the load and the op that consumes it sit in the same block, the pair is
now emitted as one unit, so the value never enters the register file: it is
split into an exact double-double, the arithmetic runs at about 106 bits, and
the result is rounded once. Both shapes are handled --

    fld m80 ; <op>p st(1)                net zero, ST(0) <op>= v
    fld m80 ; fld m80 ; <op>p st(1)      net one push, ST(0) = a <op> b

-- with `FWAIT` skipped between them, since it translates to nothing.

Over the exponents where a double can hold the value at all (E in
[15361, 17406]; outside that the register file cannot represent the operand
whatever the JIT does), all six popping forms go to **zero** differing rows.
Four things had to be right and each was wrong first:

* **The low half's scale needs the exponent split in half.** As a single
  constant its field is E - 15423, which goes non-positive below 1e-289 where
  the constant would have to be denormal and instead encodes as something
  else. Offsetting by a fixed 64 to clear the bottom makes the top overflow:
  the residual times 2^1023 comes back as infinity for operands near 1e308.
* **A correction of zero must not be added.** `-0.0 + 0.0` is `+0.0`, so zero
  times a negative operand came back with the wrong sign of zero -- 135 of the
  138 remaining failures in one run were nothing but that sign bit.
* **When the product overflows, the test is on the base, not the correction.**
  `two_prod`'s FMA subtracts the infinity from the exact finite product and
  leaves the correction at the *opposite infinity*, so the sum is NaN while an
  unordered test on the correction passes. `base - base` is the finiteness
  test.
* **Slot 0 only**, for the reason at the top of this section.

**But BFME does not do this.** With the census corrected, every one of the 19
80-bit loads in a skirmish is consumed by a store (`fstp m80`, `m64` or `m32`)
or by a comparison (`fxch; fucomi`), or escapes the block. Not one feeds
arithmetic. The fusion is exact and costs nothing where it does not fire, so
it stays -- but the desync is not here, and the storage fix above is the part
that mattered.

## Reproducing a desync locally

Two clients on one Mac, in separate Wine prefixes, will play each other over
LAN and show the real "Out of Synch" dialog. This is the test that matters, and
it does not need a second machine or another online game.

* One client runs the JIT under test. The other runs `BFME_NO_X87=1`, pure
  Rosetta, which is the stand-in for a Windows opponent.
* The clients need **different serials**. Two prefixes cloned from one install
  share one, and the join fails with "Your serial is already in use". The LAN
  serial is a uniqueness token, not something validated against EA.
* Different player names too, or the lobby rejects the join.
* Drive both with `wintool click2`, which posts messages rather than
  synthesising input, so neither client needs focus and the two windows may
  overlap. Keyboard input is the exception and does need real activation.
* Launch them **staggered**. Starting both at once races the two wineservers
  and one dies with "failed to start wineboot".
* Identify which process is which by a prefix-private open file. The game data
  is shared through APFS clones, so `lsof` reports the same paths for both.

The part that cost the most: **capture densely and keep every frame.** The
dialog appears and the match then falls back to a score screen that looks like
an ordinary end of game. Sampling every 30 seconds into one overwritten file
misses it completely and produces a confident, wrong conclusion that the match
merely timed out. Two frames a second into numbered files, reviewed as a
contact sheet, catches it. `2p/watch4.sh` manages about five a second by
resolving the window ids once and running nothing per frame.

**The dialog is dark, not bright.** It dims the battlefield behind a mostly
black box, taking the frame mean from about 58 down to 24. A detector looking
for a bright box reports "0 frames above the median" on a capture that
contains the dialog in fifty consecutive frames, which reads exactly like a
clean run. Flag movement in either direction. `docs/evidence/` has the dialog
and the contact sheet it was found in.

**Start capturing before the match does.** Gameplay is the bright state
(mean ~85 on a sunlit map, ~58 on a dark one) against ~40 for the loading
screen, so a detector that waits for a *dark* screen fires on the score
screen and begins recording after the match has already ended. Simplest is to
capture continuously from the PLAY GAME click and find the match afterwards:
the pure-Rosetta client needs eight minutes to load, so the window is long
and easy to miss by arming too late.

No `CLIENT_DESYNC_*.txt` is written for this, so a file-based check is not
enough on its own.

## Installing a rebuilt sidecar

**Install it where the launcher looks.** `bfme-config.sh` resolves
`$BFME_WINE_ROOT/x87sidecar/x87sidecar` first and only falls back to
`tools/x87sidecar/x87sidecar` if that is missing. On a normal install the Wine
root is `~/Library/Application Support/bfme-macos/wine`, so the target is

    ~/Library/Application\ Support/bfme-macos/wine/x87sidecar/x87sidecar

Copying to `tools/` changes nothing and the game keeps running whatever was
there before -- four skirmish measurements in a row came back identical and
read as "the change had no effect" when the change simply was not loaded.
`BFME_SIDECAR=<path>` overrides both and is the right way to try a build with
`bfme run`, but the skirmish scripts do not set it. Check with
`pgrep -fl x87sidecar` after a launch.

Delete the old one before copying, do not overwrite in place. Overwriting a
binary that is currently mapped invalidates its code signature, and every
later launch then fails with "Application could not be started, or no
application associated with the specified file" -- which reads like a broken
Wine prefix and is not.

## Verifying a change

`tools/x87check` in this repo.

* `x87diff.exe` runs a spread of plausible game inputs. Run it under Wine with
  the sidecar, run it again with `BFME_NO_X87=1` for ground truth, and compare
  with `x87diff.py`. Roughly two minutes for 120000 cases.
* `x87replay.exe` runs a list of inputs you choose rather than random ones,
  reading `<op> <hex> [<hex>]` lines. This is how the near-midpoint probe above
  was done, and it is the way to replay operands a real game session produced.
* `x87ops.exe` covers ordinary arithmetic, including chains that leave an
  intermediate outside the double exponent range. Pass `tame` as a second
  argument to restrict it to magnitudes a game actually produces.
* `x87x80.exe` runs at `PC=64` and stores with `fstpt`, so x87's answer comes
  out at full mantissa width instead of through a 53-bit rounding. This is the
  only way to see what x87's own error actually is.
* `x87mirror.py` mirrors each emitter **instruction for instruction**, fused
  multiply-adds included, and scores it against a reference file.

That last one matters more than it sounds. There were already models here that
derived each algorithm and scored 100%; they were not enough. A model that
reaches the same answer by slightly different arithmetic proves the algorithm,
not the emitter. `fsin` was verified that way against 4000 samples, shipped,
and then failed 2 in 20000 -- the model summed rounded products where the
emitter uses fused multiply-adds. When a mirror scores 100% and the sidecar
does not, the bug is in the emission; that distinction localised the `fpatan`
argument-order bug in one step.

## Traps worth keeping

* `emit_and_imm` takes `Rd` third and `Rn` last -- the reverse of
  `emit_logical_shifted_reg` right next to it. Every existing call passes the
  same register for both, so nothing in the codebase reveals the order. Getting
  it backwards put the quotient-sign mask where `sign(y)` belonged and flipped
  `fpatan`'s quadrant on every negative `x`.
* `ConstOff` indices are hand-counted double offsets into
  `TranscendentalConstants`. A wrong one loads a neighbouring constant and
  returns a plausible wrong answer with no error anywhere, so the patch pins
  every one of them to its field with a `static_assert`.
* Splitting a high-precision constant needs `Decimal(h)`, not
  `Decimal(repr(h))`. The latter is the decimal text of the float rather than
  its exact binary value, and it held the atan model at 74% with every failure
  exactly 1 ulp -- which looks like a precision shortfall and is not.
* The double-rounding magic is a plain `1.5 * 2^52`. An earlier attempt scaled
  it by the exponent, which is wrong.
* Real `fpatan` and `fyl2xp1` sites leave only **three** scratch GPRs and six
  FPRs free. Both emitters park their sign decisions in the stack frame rather
  than in registers, because the final rounding step needs two GPRs of its own.
* `alloc_free_fpr` asserts rather than failing soft, so every exact path checks
  `__builtin_popcount(free_fpr_mask)` before committing and falls back loudly.
