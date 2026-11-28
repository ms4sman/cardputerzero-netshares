#!/usr/bin/env bash
# Sets up a throwaway Samba server for NetShares development, on a Debian/Ubuntu
# machine or WSL. Run as root:   sudo scripts/test-samba-setup.sh
#
# Shares:  nstest   (read/write, user nstest / password nstest-pass)
#          nspublic (read-only, guest)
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

printf 'nstest-pass\nnstest-pass\n' | smbpasswd -s -a nstest >/dev/null
testparm -s >/dev/null 2>&1 && echo "config ok"
systemctl restart smbd
systemctl is-active smbd
