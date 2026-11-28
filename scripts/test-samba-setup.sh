#!/usr/bin/env bash
# Sets up a throwaway Samba server for NetShares development, on a Debian/Ubuntu
# machine or WSL. Run as root:   sudo scripts/test-samba-setup.sh
#
# Shares:  nstest      (read/write, user nstest / password nstest-pass)
#          nspublic    (read-only, guest)
#          nsencrypted (read-only, same files as nstest, SMB 3 encryption required)
# The password is a dummy for local testing only. Never reuse it.
# Then: NETSHARES_TEST_SMB_HOST=localhost ctest ...   (see docs/BUILDING.md)
set -euo pipefail

ROOT=/srv/netshares-test
MARK="# --- netshares test shares ---"

id nstest >/dev/null 2>&1 || useradd --system --no-create-home --shell /usr/sbin/nologin nstest
mkdir -p "$ROOT/files/Movies/Sci-Fi" "$ROOT/files/Music" "$ROOT/files/Documents" "$ROOT/public"
printf 'hello from netshares test share\n' > "$ROOT/files/readme.txt"
head -c 3145728 /dev/urandom > "$ROOT/files/Movies/sample-3MB.bin"
printf 'public file\n' > "$ROOT/public/welcome.txt"
for i in $(seq 1 150); do : > "$ROOT/files/Documents/file-$(printf %03d "$i").txt"; done
# A mix of file types, a hidden file and a long name, for the browser UI.
head -c 2400000 /dev/urandom > "$ROOT/files/Movies/Sci-Fi/trailer.mkv"
head -c 540000 /dev/urandom > "$ROOT/files/Music/track01.flac"
head -c 180000 /dev/urandom > "$ROOT/files/holiday-photo.jpg"
head -c 9000 /dev/urandom > "$ROOT/files/backup.zip"
printf '# notes\n' > "$ROOT/files/notes.md"
printf 'secret\n' > "$ROOT/files/.hidden-config"
: > "$ROOT/files/A file with a really long name that will not fit on the CardputerZero screen.txt"
mkdir -p "$ROOT/files/Photos/2025/Summer holiday in the mountains/Day 3 - the long hike"
: > "$ROOT/files/Photos/2025/Summer holiday in the mountains/Day 3 - the long hike/IMG_0001.jpg"
touch -d '2024-03-01 10:00' "$ROOT/files/backup.zip"
touch -d '2025-08-15 18:30' "$ROOT/files/holiday-photo.jpg"
chown -R nstest:nstest "$ROOT"

if ! grep -q "$MARK" /etc/samba/smb.conf; then
cat >> /etc/samba/smb.conf <<EOF

$MARK
[nstest]
   comment = NetShares test share
   path = $ROOT/files
   read only = no
   valid users = nstest
   force user = nstest

[nspublic]
   comment = Public read-only test share
   path = $ROOT/public
   guest ok = yes
   read only = yes
EOF
fi

ENC_MARK="# --- netshares encrypted test share ---"
if ! grep -q "$ENC_MARK" /etc/samba/smb.conf; then
cat >> /etc/samba/smb.conf <<EOF

$ENC_MARK
[nsencrypted]
   comment = Encryption required
   path = $ROOT/files
   read only = yes
   valid users = nstest
   smb encrypt = required
EOF
fi

printf 'nstest-pass\nnstest-pass\n' | smbpasswd -s -a nstest >/dev/null
testparm -s >/dev/null 2>&1 && echo "config ok"
# With systemd (a normal machine, WSL) restart the service; without it (CI
# containers) run smbd directly.
if [ -d /run/systemd/system ]; then
    systemctl restart smbd
    systemctl is-active smbd
else
    pkill -x smbd 2>/dev/null || true
    smbd --daemon
    sleep 1
    pgrep -x smbd >/dev/null && echo "smbd running"
fi
