#!/usr/bin/env bash
# Adds a read-only guest share "media" with generic demo content to the local
# Samba test server, for store screenshots (tools/store-screenshots.sh).
# Run as root after scripts/test-samba-setup.sh:   sudo scripts/demo-share-setup.sh
set -euo pipefail

ROOT=/srv/netshares-demo
MARK="# --- netshares demo share ---"

rm -rf "$ROOT"
mkdir -p "$ROOT/Movies" "$ROOT/Music/Road trip" "$ROOT/Photos/2025" "$ROOT/TV Shows" "$ROOT/Documents"

# Sparse files: real sizes in listings, no real disk use.
truncate -s 1900M "$ROOT/Movies/Holiday video 2025.mp4"
truncate -s 820M  "$ROOT/Movies/Birthday party.mkv"
truncate -s 64M   "$ROOT/Music/Road trip/01 - Open road.flac"
truncate -s 58M   "$ROOT/Music/Road trip/02 - Night drive.flac"
truncate -s 4M    "$ROOT/Photos/2025/Beach.jpg"
truncate -s 3M    "$ROOT/Photos/2025/Mountains.jpg"
truncate -s 240M  "$ROOT/Family photos.zip"
truncate -s 18K   "$ROOT/Shopping list.txt"
truncate -s 2M    "$ROOT/Recipes.pdf"
touch -d '2025-12-24 18:00' "$ROOT/Family photos.zip"
touch -d '2026-03-02 09:30' "$ROOT/Recipes.pdf"
chmod -R a+rX "$ROOT"

if ! grep -q "$MARK" /etc/samba/smb.conf; then
cat >> /etc/samba/smb.conf <<EOF

$MARK
[media]
   comment = Demo media
   path = $ROOT
   guest ok = yes
   read only = yes
EOF
fi
testparm -s >/dev/null 2>&1 && echo "config ok"
if [ -d /run/systemd/system ]; then
    systemctl reload smbd || systemctl restart smbd
else
    smbcontrol smbd reload-config 2>/dev/null || smbd --daemon
fi
