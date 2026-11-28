# Patches

The release bundle is built from these. `dist/build-release.sh` applies the
x87sidecar ones itself; the Wine ones go on a Wine checkout:

```sh
git clone https://gitlab.winehq.org/wine/wine.git && cd wine
git checkout wine-11.17
for p in ../patches/000*.patch; do git apply "$p"; done
```

All three are needed for BFME under Rosetta on Apple Silicon. Nothing here is
BFME-specific in its implementation: each fixes a general problem that BFME
happens to hit hard.

---

## 0001: wow64cpu: Rosetta mis-executes the 32→64 bit mode switch

**Problem.** Wine's new WoW64 runs 32-bit PE code inside a single 64-bit process
and switches CPU mode with a far indirect jump (`ljmp *(%r14)`). Rosetta 2 takes
the offset from that instruction but does not load the new code segment, so
execution continues in the wrong mode and the process dies in whatever it hits
next. It is intermittent because it depends on what the stale mode reaches.

**Fix.** Replace both mode-switch paths with sequences Rosetta emulates
correctly: a far return (`push cs; push addr; lret`) in the 32→64 thunk, and an
iret frame plus `iretq` in the `syscall_32to64` / `unix_call_32to64` fast paths.
The `iretq` version must also do `movq %rsp,%r14` first, because the old
`xchgq %r14,%rsp` left `r14` holding the 64-bit stack for the next transition.

**Measured.** Stock Wine: 4 of 10 BFME launches reach the main menu. Patched:
10 of 10. This was A/B'd twice, once accidentally when the patch was reverted.

**Upstream status.** Not submitted. This is the one most worth sending: it is a
correctness fix for any WoW64 program under Rosetta, not a BFME workaround.
Wine may prefer a Rosetta-detection guard rather than changing the sequence for
every x86-64 host, so expect that discussion.

---

## 0002: ntdll: hand the process to x87sidecar

**Problem.** Rosetta 2 emulates x87 floating point in software, roughly 35x
slower than its integer and SSE2 paths. BFME is a 2004 game built around x87, so
this dominates everything: a skirmish took about eight minutes to load.

**Fix.** Wire up [x87sidecar](https://github.com/athei/x87sidecar)
(ported from athei/wine's `cx-26-patched`): re-exec through the sidecar in
`preloader_exec()`, and perform the Mach port cooperative handshake at the top of
`__wine_main()`. Both halves are required; the handshake alone handles zero
requests.

**Measured.** Skirmish load 470s → 19s. In-game 20fps → 38fps (the engine's cap).

**Gotcha this patch has to respect.** `exec_wineloader()` probes the alternate
(wow64) loader first and *relies on that `execv` failing* so it can fall back to
the real one. In an installed tree that path does not exist. Re-execing through
the sidecar there replaces the process with one that fails the same exec and
dies, so the re-exec is guarded on `access(argv[1], X_OK)`. Invisible in a build
tree, fatal in an installed one.

**Upstream status.** Not submittable as-is: it depends on an external binary. It
is here so the build is reproducible, and it is the same approach CrossOver
ships.

---

## 0003: winemac.drv: let a virtual desktop fill the screen

**Problem.** Three separate things, all of which break an application that drives
itself with absolute screen coordinates:

1. `macdrv_GetDeviceCaps` doubles `HORZRES`/`VERTRES` whenever Retina mode is on.
   With a virtual desktop the generic driver already reports the desktop size in
   Win32 pixels, so the doubling double-counts and `HORZRES` ends up at twice
   `SM_CXSCREEN` (observed: 5120 vs 2560).
2. Retina mode is hardcoded to exactly two Win32 pixels per Cocoa point, so a
   fixed-resolution virtual desktop can only be shown at half size: a 2560x1440
   desktop becomes a 1280x720 window in the corner of a 1728x1117 screen.
3. Cocoa refuses to leave a window under the menu bar unless it covers a whole
   screen, silently shifting the Win32 origin down by the menu bar height. Every
   absolute coordinate the application uses is then wrong by that amount.

**Fix.** Two new registry values under `HKCU\Software\Wine\Mac Driver`:

| Value | Type | Meaning |
|---|---|---|
| `RetinaScale` | `REG_SZ` | Win32 pixels per Cocoa point while Retina mode is on. Default `2`, accepted range 1–8. |

Retina mode had the factor 2 hardcoded in seven places across the window, layer
and cursor-clipping code. Missing any one of them leaves that surface drawing at
2x while its geometry uses the configured scale, so the content renders at
`scale/2` of the window and the rest of the window is left unpainted, which is
exactly what a GDI window still looks like. Nine sites were converted and the
border remains, so at least one more place sizes the surface from the display's
backing scale factor rather than from `RetinaScale`. **This is unfinished:** the
option is correct for D3D/Metal windows (the game) and leaves an unpainted border
on GDI windows (the Arena's launcher). Anyone taking this upstream should start
there.
| `ConstrainWindows` | `REG_SZ` | `N` disables Cocoa's frame constraint so windows land exactly where Win32 puts them. Default on. |

`HORZRES`/`VERTRES` now follow `SM_CXSCREEN`/`SM_CYSCREEN` instead of being
blindly doubled, and a window that spans a screen's width and reaches its top
edge is treated as fullscreen for window-level purposes when `ConstrainWindows`
is off; otherwise the menu bar is drawn over its top rows.

**Measured.** With `RetinaScale=1.481481` (2560/1728) and `ConstrainWindows=N`,
a 2560x1440 virtual desktop is displayed at 1728x972 points at the top-left of a
1728x1117 screen: full width, nothing clipped, macOS display mode untouched. The
Arena connection test goes from 0/7 to 7/7.

**Upstream status.** Not submitted. The `HORZRES` double-count is a plain bug and
should go upstream on its own. `RetinaScale` and `ConstrainWindows` are new
options and would need a discussion about naming and defaults.

---

## x87sidecar-0001: precision control and inexact ranges

Against [athei/x87sidecar](https://github.com/athei/x87sidecar) v1.9.1. See
`docs/HOW-IT-WORKS.md` (Performance and online play) for the measurements.

* `X87_PRECISION_CONTROL` (default on): round FADD/FSUB/FMUL/FDIV/FSQRT results
  to 24 bits, ties to even and keeping the 15-bit exponent, when the live x87
  control word selects PC=24. Read at run time, so FLDCW is honoured.
* `X87_INEXACT_RANGES=lo-hi,...` with `X87_INEXACT_EXE=name.exe`: translate those
  guest addresses as v1.6.0 did (no native-state conversion, no rounding, no
  stock handoff). For code whose results no lockstep peer checks.
* Transcendental and FSINCOS emitters take their registers in an order that
  leaves room for the above.

**Upstream status.** Precision control is a general correctness fix (Direct3D 9
also selects PC=24 by default) and is worth sending. Inexact ranges are a
BFME-specific escape hatch.

## x87sidecar-0002: build without std::atomic_ref

Replaces the `std::atomic_ref` uses with compiler builtins, so it builds with
Apple clang 16 (Xcode 16), whose libc++ does not provide `std::atomic_ref`.
