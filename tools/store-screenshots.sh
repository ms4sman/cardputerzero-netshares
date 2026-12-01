#!/usr/bin/env bash
# Regenerates the store screenshots (320x170 PNG) in screenshot/ from the
# desktop simulator, using demo data only:
#   sudo scripts/test-samba-setup.sh && sudo scripts/demo-share-setup.sh   (once)
#   cmake --build --preset linux-x86-64-dbg
#   tools/store-screenshots.sh
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APP="$REPO/build/linux-x86-64/Debug/netshares"
[ -x "$APP" ] || { echo "Build the desktop app first: $APP" >&2; exit 1; }

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# A demo home folder for the upload picker, and demo servers (none real).
mkdir -p "$WORK/home/Downloads" "$WORK/home/Music" "$WORK/home/Photos" "$WORK/config/netshares" "$WORK/shots"
head -c 2300 /dev/zero | tr '\0' 'x' > "$WORK/home/Trip notes.txt"
cat > "$WORK/config/netshares/servers.conf" <<'EOF'
[server]
name=Tower
host=localhost
share=media
guest=yes

[server]
name=Synology
host=192.168.1.20
username=anna
remember_password=no

[server]
type=sftp
name=Raspberry Pi
host=raspberrypi.local
username=pi
remember_password=no

[server]
type=webdav
https=yes
name=Nextcloud
host=cloud.example.com
share=/remote.php/dav/files/anna/
username=anna
remember_password=no
EOF
chmod 600 "$WORK/config/netshares/servers.conf"

# WSL with systemd hides WSLg's display sockets; use WSLg's own folder if present.
if [ -d /mnt/wslg/runtime-dir ]; then
    export XDG_RUNTIME_DIR=/mnt/wslg/runtime-dir WAYLAND_DISPLAY=wayland-0 SDL_VIDEODRIVER=wayland
fi

waits() { printf 'WAIT %.0s' $(seq 1 "$1"); }

# Servers list -> connect to Tower (opens the media share) -> mark two files ->
# clear the marks, select Music -> download the "Road trip" folder at a
# realistic 4.5 MB/s -> cancel -> open the upload picker.
KEYS="$(waits 4) SHOT:servers \
ENTER $(waits 4) END UP UP SPACE SPACE $(waits 2) SHOT:browse \
ESC WAIT HOME DOWN DOWN \
ENTER $(waits 4) 4 $(waits 4) ENTER $(waits 40) SHOT:transfer \
ESC $(waits 30) UP 5 $(waits 3) SHOT:upload QUIT"

HOME="$WORK/home" XDG_CONFIG_HOME="$WORK/config" \
NETSHARES_TEST_THROTTLE_KBPS=4500 NETSHARES_TEST_SHOTS="$WORK/shots" NETSHARES_TEST_KEYS="$KEYS" \
    timeout 120 "$APP" > "$WORK/app.log" 2>&1 || { tail -20 "$WORK/app.log"; exit 1; }

mkdir -p "$REPO/screenshot"
for shot in servers browse transfer upload; do
    cp "$WORK/shots/$shot.png" "$REPO/screenshot/$shot.png"
    echo "screenshot/$shot.png"
done
