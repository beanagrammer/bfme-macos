# Cutting a release

`install.sh` downloads one bundle from a GitHub release and checks it against the
SHA256 written into `install.sh`.

1. Build Wine 11.17 with `patches/0001`-`0003` (see `patches/README.md`), with the
   x86_64 support libraries (freetype, gnutls, MoltenVK, SDL) in
   `./deps-x86_64/lib`:

   ```sh
   mkdir build-wine && cd build-wine
   ../wine/configure --build=x86_64-apple-darwin --enable-archs=i386,x86_64 \
     --disable-tests --without-x --without-wayland --without-gstreamer \
     --without-gettext --without-krb5 --without-gssapi --without-netapi \
     --without-cups --without-pcap --without-pcsclite --without-dbus \
     --without-alsa --without-oss --without-capi --without-gphoto --without-sane \
     --without-usb --without-udev --without-v4l2 --without-inotify \
     --without-opengl --with-mingw --with-vulkan --with-coreaudio \
     --with-freetype --with-gnutls --with-sdl
   make -j8
   ```

   Never start this Wine through `nohup`: SIP strips `DYLD_LIBRARY_PATH` and WPF
   apps then crash in font code.
2. `./dist/build-release.sh v2 path/to/wine-build`. It builds x87sidecar with our
   patches, refuses to package a bundle whose x87 JIT does not accelerate, and
   prints the SHA256.
3. `gh release create v2 dist/bfme-macos-v2.tar.xz --title "BFME for macOS v2"`
4. Set `TAG` and `SHA256` at the top of `install.sh` and push.
5. Test: `./uninstall.sh`, then the README's install line, from a Mac account
   that has never had it, through to the Arena's system test.

When the ladder ships a `lotrbfme.exe` whose texture code moved, `bfme doctor`
says so. Regenerate the ranges with a checkout of
https://github.com/Open-BFME/Open-BFME-1 (`pip install pefile capstone`):

    python3 config/mkregion.py <Open-BFME-1>/reverse/functions.csv lotrbfme.exe > config/texture-ranges.txt

and confirm with a LAN match against an x86 client that it stays in sync.
