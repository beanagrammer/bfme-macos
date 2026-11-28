# BFME on macOS

The Battle for Middle-earth 1 on Apple Silicon Macs, with the BFME Online Arena
for ranked play on https://bfmeladder.com. Online matches against Windows players
stay in sync, and the Arena's system test passes.

## Install

Open Terminal and paste:

```sh
curl -fsSL https://raw.githubusercontent.com/beanagrammer/bfme-macos/main/install.sh | zsh
```

The installer downloads a patched Wine (80 MB), then the All in One Launcher's
installer from bfmeladder.com, whose window you follow as on Windows. When it
finishes, three apps are in Launchpad:

| App | Use it for |
|---|---|
| **BFME Launcher** | install BFME 1 and patch 2.22, mods and maps. Open this first. |
| **BFME Arena** | ranked multiplayer |
| **BFME Solo** | skirmish and campaign |

You need an Apple Silicon Mac and your own copy of BFME 1; the launcher installs
the patches and the Arena, not the game itself. If Rosetta 2 is missing, the
installer asks Apple to install it, which may ask for your password once. The
first online game shows macOS's "accept incoming network connections" prompt
for `wineserver`; click Allow.

## What gets installed

Everything lives in `~/Library/Application Support/bfme-macos`: Wine, the game,
its settings and your Arena login. The apps go in `/Applications`, or in
`~/Applications` if you cannot write to `/Applications`. Nothing uses `sudo`,
nothing is installed system-wide, and other Wine installs (CrossOver, Whisky,
Homebrew) are not touched. Your display resolution is never changed.

Running the install line again updates an existing install and keeps the game
and your login.

## Uninstall

```sh
curl -fsSL https://raw.githubusercontent.com/beanagrammer/bfme-macos/main/uninstall.sh | zsh
```

This removes the apps and `~/Library/Application Support/bfme-macos`, including
the installed game.

## Troubleshooting

`~/Library/Application\ Support/bfme-macos/app/bfme doctor` checks the install,
and each app writes a log to `~/Library/Application Support/bfme-macos/logs`.

- **Loads take minutes.** `bfme doctor` measures the x87 JIT; if it reports it
  not working, reinstall.
- **"texture code CHANGED" in `bfme doctor`.** The ladder shipped a new
  `lotrbfme.exe`. Everything works, loads are slower until this repo updates
  `config/texture-ranges.txt`. Please open an issue.
- **LAN games show no other players.** macOS does not give these apps Local
  Network access. Online play through the Arena is not affected.

## How it works

The game needs three things Wine on macOS does not do out of the box: a fix for
Rosetta mis-running Wine's 32/64-bit mode switch, a JIT for the game's x87
floating point (Rosetta emulates it about 35x slower), and a fixed 2560x1440
screen for the Arena's automated clicks. Staying in sync with Windows players
also needs that JIT to match x87 bit for bit. `docs/HOW-IT-WORKS.md` has the
details and measurements, `patches/README.md` the patches.

| Repo | |
|---|---|
| `install.sh`, `uninstall.sh` | what the lines above run |
| `bfme`, `bfme-config.sh` | what the apps run |
| `config/` | texture-code address ranges for `lotrbfme.exe`, and the script that makes them |
| `patches/` | the Wine and x87sidecar patches the release is built from |
| `helpers/` | sources of the small helpers in the release |
| `dist/` | building and publishing a release |

## Licence

GPL-3.0-or-later; see `LICENSE` and `NOTICE`.
