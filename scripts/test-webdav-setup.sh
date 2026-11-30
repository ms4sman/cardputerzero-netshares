#!/usr/bin/env bash
# Sets up a throwaway WebDAV server for NetShares development: Apache with
# mod_dav, listening only on 127.0.0.1, on port 8081 (HTTP) and 8443 (HTTPS
# with a self-signed certificate), at /dav, for the user nstest. It serves a
# copy of the Samba test files (Apache needs to own what it serves), so run
# scripts/test-samba-setup.sh first. Run as root:
#
#   sudo scripts/test-webdav-setup.sh
#
# Needs: apt install apache2 apache2-utils openssl
# The password (nstest-pass) is a dummy for local testing only. Never reuse it.
# Then:
#
#   NETSHARES_TEST_WEBDAV_HOST=127.0.0.1 ctest ...   (see docs/BUILDING.md)
#
# Running it again resets the served files. It adds an Apache site
# (netshares-test) and enables the dav, dav_fs, auth_basic and ssl modules.
set -euo pipefail

ROOT=/srv/netshares-test
DAV=$ROOT/dav
SITE=/etc/apache2/sites-available/netshares-test.conf

if [ ! -d "$ROOT/files" ]; then
    echo "Run scripts/test-samba-setup.sh first (it creates the test files)" >&2
    exit 1
fi
for tool in apache2ctl a2enmod a2ensite htpasswd openssl; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "Install Apache first: apt install apache2 apache2-utils openssl" >&2
        exit 1
    fi
done

# The served files: a fresh copy, without the SFTP test's symlink.
rm -rf "$DAV/files"
mkdir -p "$DAV/files" "$DAV/lock" "$DAV/tls"
cp -a "$ROOT/files/." "$DAV/files/"
rm -f "$DAV/files/movies-link"
chown -R www-data:www-data "$DAV/files" "$DAV/lock"

htpasswd -bc "$DAV/htpasswd" nstest nstest-pass 2>/dev/null
chown root:www-data "$DAV/htpasswd"
chmod 640 "$DAV/htpasswd"

if [ ! -f "$DAV/tls/cert.pem" ]; then
    openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -subj "/CN=netshares-test" \
        -addext "subjectAltName=DNS:localhost,IP:127.0.0.1" \
        -keyout "$DAV/tls/key.pem" -out "$DAV/tls/cert.pem" 2>/dev/null
    chmod 600 "$DAV/tls/key.pem"
fi

cat > "$SITE" <<EOF
# NetShares test WebDAV server (scripts/test-webdav-setup.sh). Local only.
Listen 127.0.0.1:8081
Listen 127.0.0.1:8443
DavLockDB $DAV/lock/DavLock

<Directory $DAV/files>
    Dav On
    AuthType Basic
    AuthName "NetShares test"
    AuthUserFile $DAV/htpasswd
    Require valid-user
    AllowOverride None
    Options None
</Directory>

<VirtualHost 127.0.0.1:8081>
    Alias /dav $DAV/files
</VirtualHost>

<VirtualHost 127.0.0.1:8443>
    Alias /dav $DAV/files
    SSLEngine on
    SSLCertificateFile $DAV/tls/cert.pem
    SSLCertificateKeyFile $DAV/tls/key.pem
</VirtualHost>
EOF

a2enmod -q dav dav_fs auth_basic authn_file ssl alias >/dev/null
a2ensite -q netshares-test >/dev/null
apache2ctl configtest 2>&1 | grep -v "Syntax OK" || true

if apache2ctl status >/dev/null 2>&1 || pgrep -x apache2 >/dev/null; then
    apache2ctl graceful
else
    apache2ctl start
fi
sleep 1
if pgrep -x apache2 >/dev/null; then
    echo "webdav test server running on http://127.0.0.1:8081/dav and https://127.0.0.1:8443/dav"
else
    echo "webdav test server failed to start" >&2
    exit 1
fi
