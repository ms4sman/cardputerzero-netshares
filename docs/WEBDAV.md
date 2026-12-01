# WebDAV support: design

Status: phases 1 to 5 done (2026-11-30), shipping in 1.1 with SFTP. WebDAV works in the app (checked
in the desktop simulator), with certificate trust for self-signed servers; the live tests pass against
Apache (HTTP and HTTPS) and the owner's Nextcloud; the notices and store text are written. Still to
do before the release: the speed test and a check on the device.

## Goal

Browse, download, upload and manage files on WebDAV servers, with the same screens and keys as SMB and
SFTP. The main targets:

- **Nextcloud and ownCloud** (`https://cloud.example.com/remote.php/dav/files/<user>/`).
- **NAS WebDAV servers:** Synology (WebDAV Server package), QNAP, TrueNAS, Unraid with a WebDAV
  container.
- **Plain servers:** Apache `mod_dav`, nginx `dav_methods`, rclone `serve webdav`, Caddy.

Out of scope for the first version: Nextcloud's chunked upload API (files are sent with one plain
`PUT`), sharing links, OAuth logins, WebDAV locking (`LOCK`/`UNLOCK`), CalDAV/CardDAV.

## Library

WebDAV is HTTP plus a few methods (`PROPFIND`, `MKCOL`, `MOVE`, `DELETE`) and XML responses. The
choices in Debian 13:

| | libcurl + expat (recommended) | neon |
| --- | --- | --- |
| Debian 13 packages | `libcurl4t64` (with OpenSSL), `libexpat1` | `libneon27t64` |
| License | curl (MIT-style), expat MIT; OpenSSL Apache-2.0 | LGPL-2.0 (dynamic, like libsmb2) |
| WebDAV support | We write it: `PROPFIND` and the XML parsing (a few hundred lines) | Built in, including `PROPFIND` parsing |
| HTTP/TLS | The reference HTTP client: HTTP/1.1 and 2, keep-alive, proxies, every TLS option | Older, smaller; TLS through OpenSSL or GnuTLS |
| Upkeep | Very active; security fixes reach Debian quickly | Maintained, but slow-moving |
| Already installed? | Often (many Debian programs use libcurl); to check on the device | Rarely |

libcurl wins on robustness and on TLS control, which matters here (certificate pinning below). The
WebDAV part we'd write is small and easy to unit test: building a `PROPFIND` request body and parsing a
`multistatus` response. expat is a tiny, permissively licensed, streaming XML parser. Both are linked
dynamically and come from Debian (`Depends: libcurl4t64, libexpat1`); cross builds fetch the arm64
`-dev` packages with pinned SHA-256, as for libsmb2 and libssh.

## How each operation maps to WebDAV

| RemoteFs call | WebDAV |
| --- | --- |
| `connect` | `PROPFIND` (Depth 0) on the start folder: checks the URL, the login and the certificate |
| `list_dir` | `PROPFIND` (Depth 1): name, folder or file, size, modified time |
| `stat` | `PROPFIND` (Depth 0); 404 = doesn't exist |
| `open_read` | `GET`, streamed: the download engine reads in order, so one request feeds every `read()`; a read elsewhere restarts it with a `Range` |
| `open_write` | `PUT`, streamed: each `write()` feeds the request body as it goes, `finish()` waits for the answer. The upload engine passes the size (`open_write_sized`), sent as `Content-Length`; without it the body is sent chunked |
| `make_dir` | `MKCOL`; 405 on an existing folder is not an error |
| `rename` | `MOVE` with `Overwrite: F` (fails if the target exists, as the interface promises). A case-only rename goes through a temporary name: on a server that ignores case, overwriting the "target" could delete the file |
| `remove_file` / `remove_dir` | `DELETE`. It removes a folder with its contents, so `remove_dir` lists the folder first and refuses a non-empty one, as the interface promises |
| `free_space` | `quota-available-bytes` (RFC 4331) from `PROPFIND`, if the server reports it; else 0 ("unknown") |

Names: WebDAV paths are URLs, so every name is percent-encoded on the way out and decoded from
`<href>`s on the way in. Name rules for the UI: like SFTP (only `/` and NUL are forbidden). Names
with spaces, `#`, `&`, `%`, `+`, brackets and non-ASCII letters work on Nextcloud and Apache (live tests).
A server with stricter rules (IIS, a Nextcloud with forbidden characters configured) refuses the request
and its error is shown.

Streaming without extra threads: libcurl's "multi" interface lets the worker thread drive a transfer
step by step. `read()` runs curl until enough of the `GET` response has arrived; `write()` hands its
chunk to curl's read callback and runs curl until it's sent. One `GET` or `PUT` per file, on a reused
(keep-alive) connection.

Replacing a file on upload: the upload engine's move-aside-then-rename already works with `MOVE`.

## The server entry

A third type on the server form: **SMB / SFTP / WebDAV**. WebDAV servers are addressed by URL, so:

| Field | WebDAV |
| --- | --- |
| Host | `cloud.example.com` or `nas:5006` (port optional) |
| Share → **Path** | the WebDAV folder, e.g. `remote.php/dav/files/me` (optional: `/`) |
| **HTTPS** tick box | on by default; off only for a server on the local network |
| User, Password | as now (Nextcloud: an *app password* if two-factor login is on) |
| Guest, Domain | hidden |

A pasted full URL (`https://cloud.example.com/remote.php/dav/files/me/`) in the Host field is split into
these fields when saved, so people can copy it from Nextcloud's settings (Files → Settings → WebDAV).

The browser opens straight at the path, like SFTP, titled with the server's name (the WebDAV path means
little to the user); Esc at the top goes back to the server list. The server list's detail column shows
`webdav` (or `webdav (http)`). Unticking HTTPS, and saving a server without it, show a warning that the
password is sent unencrypted.

## Security

- **HTTPS by default.** Over plain HTTP, the password (Basic authentication) crosses the network in
  readable form; the form warns when HTTPS is off ("Password is sent unencrypted").
- **Certificates are checked** against the system's CA list (`ca-certificates`), so Nextcloud with a
  Let's Encrypt certificate just works.
- **Self-signed certificates** (common on NASes): instead of a blanket "ignore certificate errors"
  switch, NetShares does what it does for SSH keys:
  1. When libcurl can't verify the certificate, the backend reads it in a second connection that only
     does the TLS handshake (`CURLOPT_CONNECT_ONLY`), so nothing is sent: no request, no login.
  2. The browser shows the certificate's SHA-256 fingerprint (64 hex digits, as browsers show it, on
     two lines) and asks "…'s certificate isn't from a known authority. Trust this one?".
  3. Trusting passes the fingerprint to the next connect() (`ConnectParams::host_key`, as for SSH). If
     the server still shows that certificate, its public key is pinned (`CURLOPT_PINNEDPUBLICKEY`, with
     libcurl's own checks of the authority and host name switched off for that server only) and saved
     in `~/.config/netshares/trusted_certs` (mode `0600`). libcurl refuses any other key during the
     handshake, before sending anything.
  4. A different key later is refused with a warning ("…'s certificate has changed! This may not be
     your server."); there is no "connect anyway". Settings' "Forget server keys and certificates"
     forgets them all; the server form gets a **Certificate** row to forget one (phase 4).

  The pin is the public key, not the whole certificate, so a certificate renewed with the same key is
  still accepted; one with a new key is asked about again. The fingerprint and pin are computed with
  OpenSSL's libcrypto, which libcurl already uses (`Depends: libssl3t64`).
- **Logins:** Basic authentication (what Nextcloud, Apache and NAS servers accept). It's sent only
  once the certificate is trusted, or over plain HTTP when the user turned HTTPS off. Digest can be
  added if a server needs it.
- Passwords: as for SMB and SFTP (remembered in `servers.conf` with mode `0600`, or asked for on
  connect; never logged or shown).

## Speed

The CardputerZero's CPU has no AES instructions (see SFTP.md). TLS 1.3 offers ChaCha20-Poly1305, and
libcurl can ask for it first (`CURLOPT_TLS13_CIPHERS`, `CURLOPT_SSL_CIPHER_LIST`). Phase 1 measures a
download over HTTPS on the device, with and without that preference, against SFTP's ~4.5 MiB/s.

First numbers (2026-11-30), from the PC (which has AES instructions) to the owner's Nextcloud through
Cloudflare, 29 MiB file, debug build: 5.0–6.7 MiB/s with ChaCha20 first, 7.5–7.9 MiB/s with AES-128-GCM.
That route is limited by the internet connection and Cloudflare, not the cipher; the device run decides.
Connecting took about 0.5 s and a listing about 0.4 s once the server was warm. Downloads were
checked byte for byte against curl.

## Notes from a real server

First look at the owner's Nextcloud (2026-11-30), reached through a reverse proxy behind Cloudflare:

- **Upload size limit.** Cloudflare's free plan refuses request bodies over 100 MB (HTTP 413), so a
  plain `PUT` of a bigger file fails there. Nextcloud's chunked upload (v2: `MKCOL` an upload folder,
  `PUT` the pieces, `MOVE` the `.file` into place) avoids this. Decided: the first version sends a plain
  `PUT` and explains a 413 ("too big for this server or a proxy in front of it"); chunked upload is on
  the roadmap for later.
- **Quota:** `quota-available-bytes` is `-3` (Nextcloud's "unlimited"; `-1`/`-2` mean unknown). Any
  negative value is "unknown" (0) for the free-space check.
- **Latency:** the first `PROPFIND` took about 6 s (login check plus the proxy). One kept-alive
  connection for everything matters.
- Listings use the `d:` prefix with Nextcloud's own namespaces (`oc:`, `nc:`, `s:`) alongside, and
  percent-encoded `href`s (`Nextcloud%20Manual.pdf`).

## Testing

- Unit tests: the `PROPFIND` response parser on fixtures from Nextcloud, Apache and nginx (encoded
  names, folders, sizes, dates, quotas, odd namespaces), URL splitting and encoding, validation.
- Live tests, like SMB and SFTP: `scripts/test-webdav-setup.sh` starts Apache with `mod_dav` on
  `127.0.0.1` (HTTP, and HTTPS with a self-signed certificate) over the same test files, with a test
  user; `NETSHARES_TEST_WEBDAV_HOST=127.0.0.1` runs the engines against it. CI runs the same in its
  container.
- `netshares-davcheck`, like `netshares-sftpcheck`, for checking a real server and measuring speed.
- On the device, against at least one real Nextcloud and one NAS before release.

## Phases

1. **Spike:** libcurl and expat in the desktop and cross builds; connect, list, download; speed on the
   device over HTTPS.
2. **Full backend:** upload, mkdir, rename, delete, free space, errors (HTTP status codes as short
   messages), the router. Live tests and CI.
3. **Certificates:** CA checking, the trust dialog for self-signed certificates, the changed-certificate
   stop, forgetting.
4. **UI:** the WebDAV type on the form, URL pasting, the HTTPS warning, help text.
5. **Release:** third-party notices (curl, expat, OpenSSL, plus LVGL and its QR code library, which are
   compiled in: [THIRD-PARTY-NOTICES.md](../THIRD-PARTY-NOTICES.md), also installed with the package),
   `Depends`, README, About screen, store text. Done 2026-11-30; the version bump, screenshots and the
   device and stock-OS checks happen with the 1.1 release itself.

## Decisions

Agreed with the owner on 2026-11-30:

1. **libcurl + expat**, not neon.
2. **Self-signed certificates:** trust on first use with a pinned fingerprint; no "don't check the
   certificate" switch.
3. **Plain HTTP** is allowed, with a warning on the form.
4. **No Nextcloud preset** for now: the generic WebDAV fields plus pasting a full URL. A preset can come
   later if typing the path proves to be a nuisance.
5. **Test servers:** Apache `mod_dav` locally and in CI; on the device, the owner's Nextcloud (a Docker
   container on Unraid).
6. **Chunked uploads later:** plain `PUT` first, with a clear message when a proxy refuses a big file;
   Nextcloud's chunked upload goes on the roadmap.
