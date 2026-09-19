#!/bin/zsh
# Local oracle: does a build's simulation match what a Windows opponent computes?
#
# Pure Rosetta emulates x87 faithfully, which is what the other player runs, so
# two local runs of the same skirmish -- one with the build under test, one with
# BFME_NO_X87=1 -- diverge exactly when a real match would. No second machine,
# no opponent, no CD key.
#
# Capture a burst of frames per run, keeping a tight crop of the resource
# counter (a deterministic function of simulation state that does not move with
# the camera) alongside the full frame. Pairing runs offline by that crop puts
# both at the same logic frame, so load-speed differences do not matter.
#
# Usage: SCRW=2560 sim-oracle.sh <outdir> <label> [nojit|exact|fast]
set -u
OUT="${1:?}"; LABEL="${2:?}"; MODE="${3:-exact}"
mkdir -p "$OUT/$LABEL"
P="${0:A:h:h}"
T="$P/tools/wintool/wintool.exe"; IS="$P/tools/imgstat.py"
A="$HOME/.wine-aio-custom"; G="$A/drive_c/BFME1"; LOG="$OUT/$LABEL/run.log"
W="Battle for Middle-earth"; SW="${SCRW:-2560}"
FRAMES="${FRAMES:-40}"; EVERY="${EVERY:-2}"
sx(){ echo $(( $1 * SW / 1600 )); }
alive(){ pgrep -f lotrbfme.exe >/dev/null; }
fpsn(){ local c; c=$(grep -ac approx "$LOG" 2>/dev/null); [ -z "$c" ] && c=0; echo "$c"; }
winid(){ "$P/tools/winlist" 2>/dev/null | grep -i "$W" | grep -vi arena | head -1 | sed -n 's/^id=\([0-9]*\).*/\1/p'; }
shot(){ local id=$(winid); [ -z "$id" ] && return 1; screencapture -x -o -l "$id" "$1" 2>/dev/null; }
frac(){ python3 "$IS" stats "$1" 2>/dev/null | sed 's/.*frac=\([0-9.]*\).*/\1/'; }

pkill -9 -f lotrbfme.exe 2>/dev/null; sleep 3
case "$MODE" in
  nojit) export BFME_NO_X87=1 ;;
  fast)  export X87_EXACT=0 ;;
  *)     export X87_EXACT=1 ;;
esac
( cd "$G" && WINEDEBUG="+fps" $P/bfme run "$G/lotrbfme.exe" -noshellmap > "$LOG" 2>&1 & )
for w in $(seq 1 300); do sleep 2; alive || { echo "$LABEL: died at boot"; exit 1; }
  [ "$(fpsn)" -gt 3 ] && break; done
for w in $(seq 1 60); do sleep 3; shot "$OUT/$LABEL/menu.png" || continue
  f=$(frac "$OUT/$LABEL/menu.png"); [ -n "$f" ] && [ "$(echo "$f > 0.05 && $f < 0.45" | bc -l)" = "1" ] && break; done
$P/bfme run "$T" hwclick "$W" $(sx 185) $(sx 858) >/dev/null 2>&1; sleep 7
$P/bfme run "$T" hwclick "$W" $(sx 649) $(sx 860) >/dev/null 2>&1; sleep 14
shot "$OUT/$LABEL/setup.png"
$P/bfme run "$T" hwclick "$W" $(sx 667) $(sx 857) >/dev/null 2>&1
for w in $(seq 1 4000); do
  perl -e "select undef,undef,undef,0.3"; alive || { echo "$LABEL: crashed during load"; exit 1; }
  shot "$OUT/$LABEL/load.png" || continue
  f=$(frac "$OUT/$LABEL/load.png"); [ -n "$f" ] && [ "$(echo "$f > 0.70" | bc -l)" = "1" ] && break
done
echo "$LABEL: in game, capturing $FRAMES frames"
for i in $(seq 1 $FRAMES); do
  shot "$OUT/$LABEL/f$i.png" || true
  sleep "$EVERY"
done
echo "$LABEL: done"
pkill -9 -f lotrbfme.exe 2>/dev/null
