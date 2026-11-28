#!/usr/bin/env bash
# Mirror a Windows checkout into the WSL Linux filesystem, where builds are
# much faster than under /mnt/c. Run inside WSL:
#
#   scripts/sync-to-wsl.sh /mnt/c/path/to/repo [destination]
#
# The destination defaults to ~/src/netshares. Its build/, .cache/ and dist/
# folders are kept between syncs so rebuilds stay incremental. Everything else
# there is replaced, so never edit files in the mirror: edit the Windows copy.
set -euo pipefail

src="${1:?usage: sync-to-wsl.sh /mnt/c/path/to/repo [destination]}"
dest="${2:-$HOME/src/netshares}"

if [[ ! -f "$src/CMakeLists.txt" ]]; then
    echo "Not a NetShares checkout: $src" >&2
    exit 1
fi

mkdir -p "$dest"
find "$dest" -mindepth 1 -maxdepth 1 \
    ! -name build ! -name .cache ! -name dist \
    -exec rm -rf {} +

tar -C "$src" \
    --exclude=./.git --exclude=./build --exclude=./.cache --exclude=./dist \
    --exclude=./docs/reference \
    -cf - . | tar -C "$dest" -xf -

echo "Synced $src -> $dest"
