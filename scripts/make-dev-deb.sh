#!/usr/bin/env bash
# Builds a NetShares test package for the CardputerZero from the Windows checkout, as it is right now
# (whatever branch is checked out, including uncommitted changes). Run inside WSL Debian:
#
#   /mnt/c/Projects/Personal/CP0-SMB/scripts/make-dev-deb.sh
#
# It syncs the checkout into the WSL copy (~/src/netshares, via sync-to-wsl.sh), cross-builds it with a
# unique "+dev<timestamp>" version, and copies the package to the Windows checkout as
# dist\netshares-dev.deb (dist/ is git-ignored).
#
# Then copy netshares-dev.deb to your home folder on the CardputerZero and install it, replacing the
# version that's there (the +dev version is always newer, so apt replaces it):
#
#   cd ~ && sudo apt install ./netshares-dev.deb
#
# If NetShares is running, quit it (hold Esc on the server list) and start it again. The About screen
# (Tab on the server list, last row) shows which build is running.
set -euo pipefail

repo="${1:-/mnt/c/Projects/Personal/CP0-SMB}"
mirror="${2:-$HOME/src/netshares}"

"$repo/scripts/sync-to-wsl.sh" "$repo" "$mirror"
cd "$mirror"
cmake --preset cp0-cross -DNETSHARES_DEV_BUILD=ON >/dev/null
cmake --build --preset cp0-cross-rel
cpack --preset cp0-cross-deb

# The newest +dev package (dist/ also holds release builds, which aren't the one to test).
deb=$(ls -t dist/*+dev*.deb | head -1)
mkdir -p "$repo/dist"
cp "$deb" "$repo/dist/netshares-dev.deb"
echo
echo "Built $(dpkg-deb -f "$deb" Version)"
echo "Copied to $repo/dist/netshares-dev.deb"
echo "On the CardputerZero: cd ~ && sudo apt install ./netshares-dev.deb"
