#!/bin/zsh
# Installs BFME for macOS:
#
#   curl -fsSL https://raw.githubusercontent.com/beanagrammer/bfme-macos/main/install.sh | zsh
#
# Everything goes into ~/Library/Application Support/bfme-macos, plus three apps
# in /Applications (or ~/Applications). No sudo, no Homebrew, nothing system-wide.
# Running it again updates an existing install and keeps the game and your login.
set -eu
TAG=v1
SHA256=da61725b3beaa8ed75f4104813451b898bfb714c9adda7a1d8347bfd2efa4a11
URL="https://raw.githubusercontent.com/beanagrammer/bfme-macos/release-$TAG/bfme-macos-$TAG.tar.xz"
LAUNCHER_URL="https://bfmeladder.com/download-go?app=aio"
ROOT="$HOME/Library/Application Support/bfme-macos"

die() { print -r -- "FATAL: $*" >&2; exit 1; }
step() { print -r -- ""; print -r -- "==> $*"; }

step "Checking this Mac"
[ "$(uname -s)" = Darwin ] || die "this installer is for macOS"
[ "$(uname -m)" = arm64 ] || die "this build is for Apple Silicon Macs; this one is $(uname -m)"
if ! /usr/bin/arch -x86_64 /usr/bin/true 2>/dev/null; then
  print -r -- "  installing Rosetta 2 (Apple's installer may ask for your password)"
  softwareupdate --install-rosetta --agree-to-license || die "Rosetta 2 did not install"
fi
print -r -- "  macOS $(sw_vers -productVersion), Rosetta 2 present"
# The launcher's installer is a Windows program with a window, and Wine needs
# the logged-in desktop to show it.
if [ -z "${BFME_SKIP_LAUNCHER:-}" ] && ! launchctl managername 2>/dev/null | grep -q Aqua; then
  die "run this in Terminal on the Mac itself (not over SSH), so the launcher's installer can open its window"
fi

step "Downloading BFME for macOS $TAG"
mkdir -p "$ROOT"
# BFME_BUNDLE/BFME_BUNDLE_SHA256 install a bundle that is not published yet.
BUNDLE="${BFME_BUNDLE:-$ROOT/bfme-macos-$TAG.tar.xz}"
WANT="${BFME_BUNDLE_SHA256:-$SHA256}"
if [ -z "${BFME_BUNDLE:-}" ]; then
  curl -fL --progress-bar -o "$BUNDLE.part" "$URL" || die "download failed: $URL"
  mv "$BUNDLE.part" "$BUNDLE"
fi
GOT=$(shasum -a 256 "$BUNDLE" | awk '{print $1}')
[ "$GOT" = "$WANT" ] || die "checksum mismatch for $BUNDLE (expected $WANT, got $GOT)"

step "Installing"
# Stop our own Wine before replacing it (wineserver -k only touches the given
# prefix; other Wine installs are not affected). Older installs kept the prefix
# in ~/.wine-aio-custom.
for prefix in "$ROOT/prefix" "$HOME/.wine-aio-custom"; do
  if [ -x "$ROOT/wine/bin/wineserver" ] && [ -d "$prefix" ]; then
    # Exits non-zero when no wineserver is running, which is fine.
    WINEPREFIX="$prefix" DYLD_LIBRARY_PATH="$ROOT/wine/deps/lib" "$ROOT/wine/bin/wineserver" -k 2>/dev/null || true
  fi
done
sleep 2
rm -rf "$ROOT/wine" "$ROOT/app" "$ROOT/.new"
mkdir "$ROOT/.new"
tar -C "$ROOT/.new" -xf "$BUNDLE" || die "could not extract $BUNDLE"
mv "$ROOT/.new/bfme-macos/wine" "$ROOT/.new/bfme-macos/app" "$ROOT/"
rm -rf "$ROOT/.new"
if [ -z "${BFME_BUNDLE:-}" ]; then rm -f "$BUNDLE"; fi
# A stable signature lets macOS remember the one-time firewall answer for
# wineserver; unsigned, it asks again on every launch.
codesign --force --sign - "$ROOT/wine/bin/wineserver" "$ROOT/wine/lib/wine/x86_64-unix/wine" >/dev/null 2>&1 \
  || die "could not sign the Wine binaries"
print -r -- "  $ROOT"

# Installs from before this layout kept the prefix in ~/.wine-aio-custom.
if [ -d "$HOME/.wine-aio-custom" ] && [ ! -d "$ROOT/prefix" ]; then
  print -r -- "  moving the game from ~/.wine-aio-custom to $ROOT/prefix"
  mv "$HOME/.wine-aio-custom" "$ROOT/prefix"
fi

step "Preparing the Windows environment"
"$ROOT/app/bfme" setup || die "setup failed; see the messages above"

if [ -z "${BFME_SKIP_LAUNCHER:-}" ] && [ ! -d "$ROOT/prefix/drive_c/users/$USER/AppData/Roaming/BFME All In One Launcher" ]; then
  step "Installing the BFME All in One Launcher"
  SETUP="$ROOT/AllInOneLauncherSetup.exe"
  print -r -- "  downloading it from bfmeladder.com (about 270 MB)"
  curl -fL --progress-bar -o "$SETUP.part" "$LAUNCHER_URL" || die "launcher download failed"
  mv "$SETUP.part" "$SETUP"
  print -r -- "  running its installer: if a window asks something, answer it"
  # It ends by starting the launcher, without the settings the BFME Launcher app
  # applies first, so stop that copy; the user opens the app instead.
  "$ROOT/app/bfme" run "$SETUP" >/dev/null 2>&1 &
  while kill -0 $! 2>/dev/null && ! pgrep -f '^C:.*AllInOneLauncher\.exe' >/dev/null; do sleep 2; done
  sleep 5
  "$ROOT/app/bfme" stop
  [ -f "$ROOT/prefix/drive_c/users/$USER/AppData/Roaming/BFME All In One Launcher/AllInOneLauncher.exe" ] \
    || die "the launcher installer did not complete"
  rm -f "$SETUP"
fi

step "Creating the apps"
"$ROOT/app/bfme" apps || die "could not create the apps"

print -r -- ""
print -r -- "Done. Open BFME Launcher from Launchpad, install BFME 1 and patch 2.22,"
print -r -- "then open BFME Arena for ranked play."
