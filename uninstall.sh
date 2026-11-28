#!/bin/zsh
# Removes BFME for macOS: its apps and ~/Library/Application Support/bfme-macos,
# which holds Wine, the installed game, its settings and your Arena login.
#
#   curl -fsSL https://raw.githubusercontent.com/beanagrammer/bfme-macos/main/uninstall.sh | zsh
set -eu
ROOT="$HOME/Library/Application Support/bfme-macos"
LSREGISTER="/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"

if [ -x "$ROOT/wine/bin/wineserver" ] && [ -d "$ROOT/prefix" ]; then
  # Exits non-zero when no wineserver is running, which is fine.
  WINEPREFIX="$ROOT/prefix" DYLD_LIBRARY_PATH="$ROOT/wine/deps/lib" "$ROOT/wine/bin/wineserver" -k 2>/dev/null || true
  sleep 2
fi
for dir in /Applications "$HOME/Applications"; do
  for name in "BFME Launcher" "BFME Arena" "BFME Solo"; do
    # Only this user's apps: on a shared Mac another user's install may have
    # put its own in /Applications.
    osadecompile "$dir/$name.app" 2>/dev/null | grep -qF "$ROOT/app/bfme" || continue
    "$LSREGISTER" -u "$dir/$name.app" >/dev/null 2>&1 || true
    rm -rf "$dir/$name.app"
    print -r -- "removed $dir/$name.app"
  done
done
rm -rf "$ROOT"
print -r -- "removed $ROOT"
