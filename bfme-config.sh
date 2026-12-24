#!/bin/zsh
# Shared setup for bfme: where things are installed, how Wine is run, and the
# display configuration. Source this, don't run it.
#
# BFME under the Arena has one hard constraint: the game must run at 2560x1440.
# The Arena drives the game by sending absolute screen coordinates over a named
# pipe (inputMove/inputClick/getPixelColor at 2415,1357 and friends), and those
# are compile-time constants for a 2560x1440 game sitting at 0,0. At any other
# resolution the system test clicks empty space and fails with "A task was
# canceled".
#
# So the resolution is fixed and the display adapts instead:
#   - a Wine virtual desktop at least 2560x1440 gives the Arena that coordinate space
#   - Retina mode shows it at half size, so the macOS display mode is never touched
#   - ConstrainWindows=N stops Cocoa pushing the window below the menu bar, which
#     would shift every coordinate down by the menu bar height
set -u

BFME_ROOT="$HOME/Library/Application Support/bfme-macos"
BFME_WINE_ROOT="${BFME_WINE_DIR:-$BFME_ROOT/wine}"
BFME_PREFIX_DIR="${BFME_PREFIX:-$BFME_ROOT/prefix}"
BFME_LOGS="$BFME_ROOT/logs"

GAME_W=2560
GAME_H=1440

BFME_GAME_EXE="$BFME_PREFIX_DIR/drive_c/BFME1/lotrbfme.exe"

bfme_die() {
  print -r -- "FATAL: $*" >&2
  [ -n "${BFME_LAUNCH_LOCK:-}" ] && rmdir "$BFME_LAUNCH_LOCK" 2>/dev/null
  # Launched from an app there is no terminal to read this in.
  [ -t 2 ] || osascript -e 'on run argv' -e 'display alert "BFME" message (item 1 of argv) as critical' \
    -e 'end run' "$*" >/dev/null 2>&1
  exit 1
}

[ -x "$BFME_WINE_ROOT/bin/wine" ] || bfme_die "no Wine at $BFME_WINE_ROOT. Run the installer again."

# Settings for x87sidecar, which runs the game's x87 floating point as ARM64
# instead of Rosetta's software emulation (about 35x slower). Online play needs
# every result bit-identical to a Windows PC, or the lockstep game desyncs:
#   - transcendentals and FPREM go to Rosetta's own exact emulation
#   - X87_INEXACT_RANGES marks the game's texture encoder, which only produces
#     pixels, as safe to run fast. That is most of the load time.
BFME_STOCK_OPS="fsin,fcos,fptan,fsincos,fpatan,f2xm1,fyl2x,fyl2xp1,fprem,fprem1"
# config/texture-ranges.txt: the ranges, their file offsets, and the sha256 of
# those bytes. The ladder updates lotrbfme.exe from time to time; the ranges are
# used only while the texture code they cover is byte-for-byte what they were
# made for.
bfme_inexact_ranges() {
  [ -f "$BFME_GAME_EXE" ] || return 0
  local -a lines parts
  local spec want got
  lines=("${(@f)$(<"$BFME_HOME/config/texture-ranges.txt")}")
  want=$lines[3]
  got=$(for spec in ${(s:,:)lines[2]}; do
          parts=(${(s:+:)spec})
          tail -c +$(( parts[1] + 1 )) "$BFME_GAME_EXE" | head -c $parts[2]
        done | shasum -a 256 | awk '{print $1}')
  if [ "$got" = "$want" ]; then
    print -r -- "$lines[1]"
  else
    print -r -- "note: lotrbfme.exe's texture code is not the one config/texture-ranges.txt was made for; loads will be slower" >&2
  fi
}

# Run a program under our Wine. Never wrap this in nohup: that is SIP-protected
# and strips DYLD_LIBRARY_PATH, after which WPF apps crash in font code.
bfme_wine() {
  # The real loader, not bin/wine: bin/wine re-execs it, and that extra exec
  # drops x87sidecar's hook, so everything silently runs at Rosetta's speed.
  local loader="$BFME_WINE_ROOT/lib/wine/x86_64-unix/wine"
  local sidecar="$BFME_HOME/x87sidecar"
  local ranges; ranges=$(bfme_inexact_ranges)
  (
    export WINEPREFIX="$BFME_PREFIX_DIR"
    export DYLD_LIBRARY_PATH="$BFME_WINE_ROOT/deps/lib"
    export WINEDEBUG="${WINEDEBUG:--all}"
    export MVK_CONFIG_LOG_LEVEL=0
    # The Arena's relay tries to punch a hole through the router; under Wine
    # there is no router access and the attempt just hangs.
    export BFME_PROXY_UPNP=0 BFME_PROXY_NATPMP=0 BFME_PROXY_IPV6=0
    if [ -z "${BFME_NO_X87:-}" ]; then
      export ROSETTA_X87_PATH="$sidecar"
      export X87_STOCK_OPS="$BFME_STOCK_OPS"
      if [ -n "$ranges" ]; then
        export X87_INEXACT_RANGES="$ranges" X87_INEXACT_EXE=lotrbfme.exe
      fi
    fi
    exec "$loader" "$@"
  )
}

bfme_wineserver() {
  WINEPREFIX="$BFME_PREFIX_DIR" DYLD_LIBRARY_PATH="$BFME_WINE_ROOT/deps/lib" \
    "$BFME_WINE_ROOT/bin/wineserver" "$@"
}

# PIDs of our Wine processes whose command line matches $1. Wine overwrites a
# process's argv and environment with the Windows command line, so identify ours
# by what it has mapped: other Wine installs (CrossOver, Whisky, Homebrew wine)
# map their own runtime. "start.exe /exec <program>" is Wine's helper for starting
# a program, not the program, and can outlive it.
bfme_pids() {
  local pid
  for pid in $(pgrep -f "$1"); do
    [[ "$(ps -o command= -p "$pid")" == "start.exe /exec "* ]] && continue
    lsof -a -p "$pid" -d txt -Fn 2>/dev/null | grep -qF "n$BFME_WINE_ROOT/" && print -r -- "$pid"
  done
}

# Stop everything running in our prefix. wineserver -k is Wine's own way and
# lets it save the registry; it can leave a few processes behind.
bfme_stop_all() {
  local pid
  bfme_wineserver -k 2>/dev/null
  sleep 2
  for pid in $(pgrep -f '^(C:|start\.exe /exec )'); do
    lsof -a -p "$pid" -d txt -Fn 2>/dev/null | grep -qF "n$BFME_WINE_ROOT/" && kill -9 "$pid" 2>/dev/null
  done
  return 0
}

# Main display size in points.
bfme_screen_points() {
  local wh
  wh=$(osascript -l JavaScript -e 'ObjC.import("AppKit"); var f = $.NSScreen.mainScreen.frame; f.size.width + " " + f.size.height' 2>&1)
  [[ "$wh" =~ '^[0-9]+ [0-9]+$' ]] || bfme_die "could not read the display size (run this from a logged-in desktop session): $wh"
  print -r -- "$wh"
}

# The virtual desktop fills the screen (two Win32 pixels per point) so the strip
# beside the 16:9 game is Wine's black desktop rather than whatever is behind it.
bfme_desktop_size() {
  local wh; wh=$(bfme_screen_points) || exit 1
  awk -v w="${wh%% *}" -v h="${wh##* }" -v gw=$GAME_W -v gh=$GAME_H \
    'BEGIN { dw = int(w * 2 + 0.5); dh = int(h * 2 + 0.5);
             if (dw < gw) dw = gw; if (dh < gh) dh = gh; printf "%dx%d", dw, dh }'
}

# Wine-side settings. Safe to run against a brand new prefix.
bfme_configure_wine() {
  local desktop reg regout applied expect previous
  desktop=$(bfme_desktop_size) || exit 1
  # The desktop size is fixed when wineserver starts, so notice a change.
  previous=$(bfme_wine reg query 'HKCU\Software\Wine\Explorer\Desktops' /v Default 2>/dev/null \
             | sed -n 's/.*REG_SZ[[:space:]]*//p' | tr -d '[:space:]')
  # printf, not a heredoc: regedit rejects a .reg file with doubled backslashes.
  reg=$(mktemp -t bfme-config).reg
  {
    printf 'REGEDIT4\n\n'
    printf '[HKEY_CURRENT_USER\\Software\\Wine\\Mac Driver]\n'
    printf '"RetinaMode"="y"\n"RetinaScale"="2"\n"ConstrainWindows"="N"\n\n'
    printf '[HKEY_CURRENT_USER\\Software\\Wine\\Explorer]\n"Desktop"="Default"\n\n'
    printf '[HKEY_CURRENT_USER\\Software\\Wine\\Explorer\\Desktops]\n"Default"="%s"\n\n' "$desktop"
    printf '[HKEY_CURRENT_USER\\Software\\Wine\\Direct3D]\n"renderer"="gl"\n\n'
    # WPF renders blank under winemac with hardware acceleration.
    printf '[HKEY_CURRENT_USER\\Software\\Microsoft\\Avalon.Graphics]\n"DisableHWAcceleration"=dword:00000001\n'
  } > "$reg"
  regout=$(bfme_wine regedit /S "$reg" 2>&1) || { rm -f "$reg"; bfme_die "could not import the Wine settings: $regout"; }
  rm -f "$reg"
  # printf, not echo: zsh's echo eats the backslashes in registry paths.
  applied=$(bfme_wine reg query 'HKCU\Software' /s 2>/dev/null) || bfme_die "could not read back the Wine settings"
  for expect in "RetinaMode.*y" "ConstrainWindows.*N" "Desktop.*Default" "Default.*$desktop" "DisableHWAcceleration.*0x1"; do
    printf '%s\n' "$applied" | grep -qE "$expect" || bfme_die "Wine setting did not apply: $expect"
  done
  # wineserver writes the registry back only on a clean exit, so -k, never -9.
  if [ -n "$previous" ] && [ "$previous" != "$desktop" ]; then
    print -r -- "  desktop size changed ($previous -> $desktop); restarting wineserver"
    bfme_wineserver -k; sleep 3
  fi
}

# Game-side settings: the resolution the Arena's coordinates need, and a detail
# level. Without a saved IdealStaticGameLOD and AudioLOD the game benchmarks the
# CPU at startup, and under Rosetta that benchmark can corrupt the heap and crash.
# Levels already saved are the player's and are kept.
bfme_configure_game() {
  local dir="$BFME_PREFIX_DIR/drive_c/users/$USER/AppData/Roaming/My Battle for Middle-earth Files"
  local options="$dir/Options.ini" default
  mkdir -p "$dir" || bfme_die "could not create $dir"
  if [ ! -f "$options" ]; then
    print -r -- "Resolution = ${GAME_W} ${GAME_H}" > "$options"
  elif grep -q '^Resolution = ' "$options"; then
    sed -i '' "s/^Resolution = .*/Resolution = ${GAME_W} ${GAME_H}/" "$options"
  else
    print -r -- "Resolution = ${GAME_W} ${GAME_H}" >> "$options"
  fi
  for default in "AudioLOD = High" "IdealStaticGameLOD = UltraHigh" "StaticGameLOD = UltraHigh"; do
    grep -q "^${default%% *} = " "$options" || print -r -- "$default" >> "$options"
  done
  grep -q "^Resolution = ${GAME_W} ${GAME_H}$" "$options" || bfme_die "could not set the resolution in $options"
}

# wineserver publishes its Mach port in the bootstrap namespace of the session
# that started it, so one started from a terminal is unreachable from an app and
# vice versa ("a wine server seems to be running, but I cannot connect to it").
bfme_ensure_wineserver() {
  bfme_wine reg query 'HKCU\Software' 2>&1 | grep -q "cannot connect to it" || return 0
  print -r -- "  a wineserver from another login session is unreachable; restarting it"
  pkill -9 -f "$BFME_WINE_ROOT/" 2>/dev/null
  sleep 3
  bfme_wine reg query 'HKCU\Software' 2>&1 | grep -q "cannot connect to it" \
    && bfme_die "could not reach a wineserver even after restarting it"
  return 0
}

# Win32 opens the Arena at 0,0, under the macOS menu bar, where its title bar
# cannot be reached. The game needs 0,0; the Arena does not, so centre it.
# Repeated because the Arena restarts itself after its update check.
ARENA_W=1500
ARENA_H=1000
bfme_place_arena() {
  local desktop dw dh x y
  desktop=$(bfme_desktop_size) || exit 1
  dw=${desktop%x*}; dh=${desktop#*x}
  x=$(( (dw - ARENA_W) / 2 )); [ "$x" -lt 0 ] && x=0
  y=$(( (dh - ARENA_H) / 2 )); [ "$y" -lt 0 ] && y=0
  (
    for i in $(seq 1 180); do
      sleep 1
      [ -n "$(bfme_pids BfmeFoundationProject_OnlineArena.exe)" ] && break
    done
    for delay in 8 22 30 40; do
      sleep $delay
      [ -n "$(bfme_pids BfmeFoundationProject_OnlineArena.exe)" ] || break
      bfme_wine "$BFME_HOME/movewin.exe" "Online Arena" "$x" "$y"
    done
  ) >>"$BFME_LOGS/place-arena.log" 2>&1 &
}

# Bring an already-running program to the front.
bfme_activate() {
  local pid; pid=$(bfme_pids "$1" | head -1)
  [ -n "$pid" ] || return 1
  osascript -e "tell application \"System Events\" to set frontmost of (first process whose unix id is $pid) to true" >/dev/null 2>&1
}

# Opening an app that is already running focuses it instead of restarting it,
# and two launches racing each other is prevented, because each stops the
# other's game first. Returns 1 when the caller should not launch.
bfme_launch_guard() {
  local pattern="$1" label="$2" lock="$BFME_ROOT/.launching" age
  if [ -n "$(bfme_pids "$pattern")" ]; then
    bfme_activate "$pattern"
    print -r -- "$label is already running."
    return 1
  fi
  if ! mkdir "$lock" 2>/dev/null; then
    age=$(( $(date +%s) - $(stat -f %m "$lock" 2>/dev/null || echo 0) ))
    if [ "$age" -lt 120 ]; then
      print -r -- "another launch is already in progress"
      return 1
    fi
    rmdir "$lock" 2>/dev/null; mkdir "$lock" 2>/dev/null || return 1
  fi
  BFME_LAUNCH_LOCK="$lock"
}

bfme_launch_unlock() {
  [ -n "${BFME_LAUNCH_LOCK:-}" ] && rmdir "$BFME_LAUNCH_LOCK" 2>/dev/null
  BFME_LAUNCH_LOCK=""
}

# Stops the game and the Arena, but not wineserver: a cold start costs about 90
# seconds and nothing here needs one.
bfme_stop_wine() {
  local pids
  pids=($(bfme_pids lotrbfme.exe) $(bfme_pids BfmeFoundationProject_OnlineArena.exe))
  [ ${#pids} -eq 0 ] && return 0
  kill -9 $pids 2>/dev/null
  sleep 2
}
