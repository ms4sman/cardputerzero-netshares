# Building NetShares

All builds run on Linux. On Windows, use WSL with Debian.
The inherited Template build system is documented in full in [template-reference.md](template-reference.md);
this page is the short version for this project.

## One-time setup (Debian / WSL)

```shell
# Windows only, in PowerShell:
wsl --install -d Debian

# In Debian:
sudo apt update
sudo apt install -y build-essential cmake ninja-build git \
  libpng-dev libjpeg-dev libfmt-dev libsdl2-dev libfreetype-dev zlib1g-dev \
  crossbuild-essential-arm64 dpkg-dev libsmb2-dev libssh-dev libcurl4-openssl-dev libexpat1-dev \
  samba smbclient openssh-server   # local SMB and SFTP servers for testing
cmake --version   # must be 3.31 or newer
```

Debian 13 (trixie) ships a new enough CMake. On older distros, install a newer CMake
(for example from the Kitware apt repository or `pip install cmake`).

Work on the repository from inside the Linux filesystem (for example `~/src/netshares`)
or from `/mnt/c/...`. Building under `/mnt/c` works but is much slower.

## Desktop simulator

Renders the 320×170 UI in a window (WSLg shows it on Windows).

```shell
cmake --preset linux-x86-64
cmake --build --preset linux-x86-64-dbg
./build/linux-x86-64/Debug/netshares
```

On the desktop, your PC keyboard stands in for the CardputerZero's: arrows, `Enter`, `Esc`, `Tab`,
`Backspace` and typing work as on the device. `F1` is help (fn+H on the device) and `F12` takes a
screenshot (fn+J).

### Unit tests

```shell
ctest --test-dir build/linux-x86-64 -C Debug --output-on-failure
```

They cover the model layer (validation, host:port parsing, saving and loading SMB, SFTP and WebDAV
servers and the settings, the download-folder check, file permissions, known SSH hosts, SSH key files,
the Gh0st sounds switch) and the remote layer (error messages, sorting and names, the worker thread,
the download, upload, rename and delete engines against an in-memory server, the cleanup of unfinished
transfers on the device and on servers, WebDAV's XML and URLs, trusted certificates), and need no
display. The live SMB, SFTP and WebDAV tests below run only when their test server is set.

### SMB tests against a local Samba server

Set up a throwaway Samba server once (it adds three test shares, one of them requiring SMB 3
encryption, and a test user with a dummy password to the machine's Samba config):

```shell
sudo scripts/test-samba-setup.sh
```

Then run the tests with the live SMB checks included:

```shell
NETSHARES_TEST_SMB_HOST=localhost ctest --test-dir build/linux-x86-64 -C Debug --output-on-failure
```

To check a real server from the command line without the UI:

```shell
NETSHARES_PASSWORD='...' ./build/linux-x86-64/Debug/netshares-smbcheck <host> [share] [user]
```

### SFTP tests against a local OpenSSH server

After the Samba setup above (the SFTP server uses its test user and files), start a second sshd that
listens only on `127.0.0.1:2222` and lets only that user in, for SFTP only:

```shell
sudo scripts/test-sftp-setup.sh     # prints NETSHARES_TEST_SFTP_HOST_KEY=SHA256:...
```

It also makes throwaway login keys in `/srv/netshares-test/keys` for the key-file tests (readable by
everyone; never use them for anything else). Run it again after a reboot: it isn't a system service. Then:

```shell
NETSHARES_TEST_SFTP_HOST=127.0.0.1 NETSHARES_TEST_SFTP_HOST_KEY=SHA256:... \
  ctest --test-dir build/linux-x86-64 -C Debug --output-on-failure
```

To check a real server, or measure its speed, from the command line (it's built for the device too, as
`build/cp0-cross/Release/netshares-sftpcheck`):

```shell
NETSHARES_PASSWORD='...' ./build/linux-x86-64/Debug/netshares-sftpcheck --host-key SHA256:... \
  <host[:port]> <user> [folder or file]
# A file is downloaded (and discarded) to time it; --ciphers, --windows and --mib compare settings.
# --key ~/.ssh/id_ed25519 logs in with a key; NETSHARES_PASSWORD is then its passphrase (if any).
```

Without `--host-key` it stops and prints the server's key. Compare it with the server's own
(`ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub` on the server) before using it.

### WebDAV tests against a local Apache server

WebDAV is being built on the `webdav` branch (see [WEBDAV.md](WEBDAV.md)). After the Samba setup, start
Apache with `mod_dav` on `127.0.0.1:8081` (HTTP) and `8443` (HTTPS, self-signed), serving a copy of the
test files at `/dav` for the same test user:

```shell
sudo apt install apache2 apache2-utils openssl
sudo scripts/test-webdav-setup.sh
NETSHARES_TEST_WEBDAV_HOST=127.0.0.1 ctest --test-dir build/linux-x86-64 -C Debug --output-on-failure
```

The same operations can run against a real server (they make and delete their own `netshares-dav-test`
folder; the password comes from `~/.config/netshares-test/webdav-password`):

```shell
NETSHARES_TEST_WEBDAV_URL=https://cloud.example.com/remote.php/dav/files/test/ NETSHARES_TEST_WEBDAV_USER=test \
  ./build/linux-x86-64/Debug/netshares_remote_tests
```

To check a real server from
the command line, give it the WebDAV URL (Nextcloud shows it under Files → Settings → WebDAV) and a
user; the password comes from `NETSHARES_PASSWORD`, or from `~/.config/netshares-test/webdav-password`:

```shell
./build/linux-x86-64/Debug/netshares-davcheck https://cloud.example.com/remote.php/dav/files/me/ me [folder or file]
# A file is downloaded (and discarded) to time it; --tls13 compares TLS 1.3 cipher lists, --mib limits it.
```

### Scripted UI runs

Desktop builds can play a key sequence and save screenshots of exactly what is on screen,
for checking UI flows and making store screenshots. Point `XDG_CONFIG_HOME` at a scratch folder so
test runs don't touch your real saved servers (and `HOME`, if the run downloads or uploads):

```shell
XDG_CONFIG_HOME=/tmp/ns-config NETSHARES_TEST_SHOTS=/tmp/shots \
NETSHARES_TEST_KEYS="SHOT:empty 5 WAIT WAIT TEXT:tower TAB TEXT:media SHOT:form ENTER WAIT SHOT:list QUIT" \
  ./build/linux-x86-64/Debug/netshares
```

The token list is documented in `src/app/desktop_key_script.h`.

`NETSHARES_TEST_THROTTLE_KBPS=4500` caps file transfer speed in desktop builds (to roughly the
CardputerZero's Wi-Fi), so progress can be seen against a fast local server.

### Store screenshots

```shell
sudo scripts/demo-share-setup.sh      # once: a guest share "media" with demo content
tools/store-screenshots.sh            # writes screenshot/*.png (320x170)
```

They use demo servers and files only. Regenerate them when the UI changes.

**No window in WSL?** If WSL runs systemd (Debian does by default), it can hide WSLg's display
sockets: the app starts, but nothing appears. Point it at WSLg's own socket folder:

```shell
XDG_RUNTIME_DIR=/mnt/wslg/runtime-dir WAYLAND_DISPLAY=wayland-0 SDL_VIDEODRIVER=wayland \
  ./build/linux-x86-64/Debug/netshares
```

## Working from a Windows checkout

Building under `/mnt/c` is slow. Mirror the checkout into the Linux filesystem and build there:

```shell
scripts/sync-to-wsl.sh /mnt/c/path/to/repo   # copies to ~/src/netshares, keeps build/ between syncs
```

Edit files only in the Windows copy; each sync replaces the mirror's sources.

## Device build and package

```shell
cmake --workflow --preset cp0-cross-package
# -> dist/netshares_<version>-1_arm64.deb
```

The first configure downloads the CardputerZero BSP sysroot into `.cache/`.

### Test builds for a device

Every package built from the same source version has the same version number, and apt
skips installing a package whose version it already has ("already the newest version").
For test builds, give each package a unique, always-newer version:

```shell
cmake --preset cp0-cross -DNETSHARES_DEV_BUILD=ON
cmake --build --preset cp0-cross-rel
cpack --preset cp0-cross-deb
# -> dist/netshares_<version>-1+dev<UTC timestamp>_arm64.deb
```

Release packages are built without the option.

## Install on a device

```shell
REMOTE_USER=<user> REMOTE_HOST=<device-ip> ./deploy.sh
# then on the device:
sudo apt install --no-install-recommends ./netshares_<version>-1_arm64.deb
```

## Icon

The launcher and store icons are generated from the bundled Phosphor icon font:

```shell
python3 tools/make_icon.py   # needs Pillow (pip install pillow)
```

It writes `assets/images/netshares*.png` (launcher, 100 and 80 px) and `assets/store/icon.png`
(store, 256 px). Change the design in the script rather than editing the PNGs.

## Before publishing

1. Replace every `TODO` in `app-builder.json` and `APP_MAINTAINER` in `cmake/cm0-package.cmake`.
2. Keep `version` in `app-builder.json` equal to `project(... VERSION ...)` in `CMakeLists.txt`.
3. Run `cmake -P .agents/skills/cardputerzero-package-release/scripts/validate_app_builder.cmake`.
4. Publish with `czdev publish --deb dist/<file>.deb` from the repository root
   ([AppBuilder](https://github.com/CardputerZero/AppBuilder)).
5. For the first release, post a video in the pull request showing the app launching,
   its main features, and exiting.
