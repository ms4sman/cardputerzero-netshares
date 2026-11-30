#!/usr/bin/env bash
# Sets up a throwaway SFTP server for NetShares development: a second sshd,
# listening only on 127.0.0.1:2222, that lets in only the test user nstest and
# only for SFTP. It serves the same files as the Samba test shares, so run
# scripts/test-samba-setup.sh first. Run as root:
#
#   sudo scripts/test-sftp-setup.sh
#
# The password (nstest-pass) is a dummy for local testing only. Never reuse it.
# So are the login keys it makes in /srv/netshares-test/keys (readable by
# everyone, so the tests can use them; one has the passphrase nstest-key-pass).
# The script prints the server's host key; pass it to the tests:
#
#   NETSHARES_TEST_SFTP_HOST=localhost NETSHARES_TEST_SFTP_HOST_KEY=SHA256:... ctest ...
#
# The server isn't a system service: run the script again after a reboot.
set -euo pipefail

ROOT=/srv/netshares-test
CONFIG=/etc/ssh/sshd_config_netshares_test
PIDFILE=/run/sshd-netshares-test.pid

if [ ! -d "$ROOT/files" ] || ! id nstest >/dev/null 2>&1; then
    echo "Run scripts/test-samba-setup.sh first (it creates the user nstest and the files)" >&2
    exit 1
fi
if [ ! -x /usr/sbin/sshd ]; then
    echo "Install the OpenSSH server first: apt install openssh-server" >&2
    exit 1
fi

# sshd checks the system password (Samba keeps its own).
echo 'nstest:nstest-pass' | chpasswd

# A link to a folder, which the app should open like a folder.
ln -sfn Movies "$ROOT/files/movies-link"
chown -h nstest:nstest "$ROOT/files/movies-link"

ssh-keygen -A >/dev/null  # host keys, if the package didn't make them

# Throwaway login keys for the key-file tests: without a passphrase, with
# one, in the older PEM format, and one the server doesn't accept.
KEYS=$ROOT/keys
mkdir -p "$KEYS"
[ -f "$KEYS/id_ed25519" ] || ssh-keygen -q -t ed25519 -N '' -C netshares-test -f "$KEYS/id_ed25519"
[ -f "$KEYS/id_ed25519_pass" ] ||
    ssh-keygen -q -t ed25519 -N 'nstest-key-pass' -C netshares-test-pass -f "$KEYS/id_ed25519_pass"
[ -f "$KEYS/id_rsa_pem" ] || ssh-keygen -q -t rsa -b 2048 -m PEM -N '' -C netshares-test-pem -f "$KEYS/id_rsa_pem"
[ -f "$KEYS/id_other" ] || ssh-keygen -q -t ed25519 -N '' -C netshares-test-other -f "$KEYS/id_other"
cat "$KEYS/id_ed25519.pub" "$KEYS/id_ed25519_pass.pub" "$KEYS/id_rsa_pem.pub" > "$KEYS/authorized_keys"
chown -R root:root "$KEYS"
chmod 755 "$KEYS"
chmod 644 "$KEYS"/*

mkdir -p /run/sshd

cat > "$CONFIG" <<EOF
# NetShares test SFTP server (scripts/test-sftp-setup.sh). Local only.
Port 2222
ListenAddress 127.0.0.1
HostKey /etc/ssh/ssh_host_ed25519_key
PidFile $PIDFILE
AllowUsers nstest
PermitRootLogin no
PasswordAuthentication yes
KbdInteractiveAuthentication no
PubkeyAuthentication yes
AuthorizedKeysFile $KEYS/authorized_keys
UsePAM no
# The tests fail logins on purpose; OpenSSH 9.8+ would then refuse this
# address for a while (PerSourcePenalties), failing a test run that follows.
PerSourcePenaltyExemptList 127.0.0.1
Subsystem sftp internal-sftp
ForceCommand internal-sftp
AllowTcpForwarding no
X11Forwarding no
EOF
/usr/sbin/sshd -t -f "$CONFIG"

if [ -f "$PIDFILE" ] && kill -0 "$(cat "$PIDFILE")" 2>/dev/null; then
    kill "$(cat "$PIDFILE")"
    sleep 1
fi
/usr/sbin/sshd -f "$CONFIG"
sleep 1
if [ -f "$PIDFILE" ] && kill -0 "$(cat "$PIDFILE")" 2>/dev/null; then
    echo "sftp test server running on 127.0.0.1:2222"
else
    echo "sftp test server failed to start" >&2
    exit 1
fi

echo "NETSHARES_TEST_SFTP_HOST_KEY=$(ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub | awk '{print $2}')"
