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
  crossbuild-essential-arm64 dpkg-dev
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

On the desktop, keys `4` to `8`, `Esc`, arrows and `H` (help) behave as on the device.

## Device build and package

```shell
cmake --workflow --preset cp0-cross-package
# -> dist/netshares_<version>-1_arm64.deb
```

The first configure downloads the CardputerZero BSP sysroot into `.cache/`.

## Install on a device

```shell
REMOTE_USER=<user> REMOTE_HOST=<device-ip> ./deploy.sh
# then on the device:
sudo apt install --no-install-recommends ./netshares_<version>-1_arm64.deb
```

## Before publishing

1. Replace every `TODO` in `app-builder.json` and `APP_MAINTAINER` in `cmake/cm0-package.cmake`.
2. Keep `version` in `app-builder.json` equal to `project(... VERSION ...)` in `CMakeLists.txt`.
3. Run `cmake -P .agents/skills/cardputerzero-package-release/scripts/validate_app_builder.cmake`.
4. Publish with `czdev publish --deb dist/<file>.deb` from the repository root
   ([AppBuilder](https://github.com/CardputerZero/AppBuilder)).
5. For the first release, post a video in the pull request showing the app launching,
   its main features, and exiting.
