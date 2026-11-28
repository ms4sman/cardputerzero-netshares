# SFTP support: design

Status: phases 1 and 2 done (2026-11-28); phase 3 (host keys) next. Target: version 1.1 (passwords), 1.2 (key files).

## Goal

Browse, download, upload and manage files on any machine that runs an SSH server (a NAS, a Raspberry Pi,
a Linux box, a VPS), with the same screens and keys as SMB. A saved server is either SMB or SFTP; the
browser, transfers and file operations don't care which.

Out of scope for 1.1: SCP, SSH jump hosts, `~/.ssh/config` host aliases, keyboard-interactive / 2FA
logins, port forwarding.

## Library: libssh

| | libssh 0.11 (recommended) | libssh2 1.11 |
| --- | --- | --- |
| Debian 13 package | `libssh-4` 0.11.5 | `libssh2-1t64` 1.11.1 |
| License | LGPL-2.1, linked dynamically (same as libsmb2) | BSD-3 |
| Host keys | `known_hosts` checking and saving built in, with SHA-256 fingerprints | Lower-level `knownhost` API; more of it is ours |
| Keys | ed25519, ECDSA, RSA in OpenSSH format, with passphrases | Same; some formats depend on the crypto backend |
| Fast transfers | Pipelined reads and writes (`sftp_aio_*`, new in 0.11) | Read-ahead inside `sftp_read` |
| ChaCha20-Poly1305 | Yes | Unclear for Debian's build; would need checking |

Both are already installed on the test device (Gh0st); the package's `Depends:` installs ours on the
stock image. libssh wins on host-key handling (the part that is easy to get wrong) and has ChaCha20,
which matters here: the CardputerZero's CPU has no AES instructions (`/proc/cpuinfo` lists no `aes`),
so AES ciphers run in software and ChaCha20 is usually faster. Phase 1 measures this before anything
else is built (see "Speed").

Cross builds fetch the arm64 `libssh-4` and `libssh-dev` packages from Debian with pinned SHA-256, as
`cmake/libsmb2.cmake` does for libsmb2.

## Model changes

`ServerConfig` gains:

| Field | SMB | SFTP |
| --- | --- | --- |
| `protocol` | `smb` (default, so existing `servers.conf` files load unchanged) | `sftp` |
| `host` | `host` or `host:port` (445) | `host` or `host:port` (22) |
| `share` | share name, optional | shown as **Folder**: where browsing starts, optional (empty = the user's home folder) |
| `username` | | required |
| `password` | | password, or the key's passphrase |
| `key_file` (1.2) | not used | optional path to a private key; empty = password login |
| `domain`, `guest` | used | hidden, not saved |

`split_host_port` takes the protocol's default port. `validate` requires a user name for SFTP.

## RemoteFs changes

The interface stays the same shape. What changes:

- `ConnectParams` gains `protocol` (and `key_file` in 1.2). For SFTP, `share` is the starting folder: the
  backend resolves it (empty → home, via `sftp_canonicalize_path(".")`) and treats it as the root, so
  every path the UI passes stays relative, exactly as with an SMB share.
- **One worker, several backends.** The worker owns one `RemoteFs`; that becomes a small router that
  holds an SMB and an SFTP backend and forwards each call to the one the current connection uses.
  Screens don't change.
- **Shares.** SFTP has none. `list_shares` returns an error; the view model never calls it for SFTP,
  because an SFTP server always opens straight into the browser (as an SMB server with a share does).
- **File names.** `validate_name` applies Windows' rules today. It gets the protocol: SFTP only forbids
  `/` and NUL (and `.`/`..`).
- **Replacing files.** The upload engine's move-aside-then-rename already works on any server. With
  OpenSSH's `posix-rename@openssh.com` the backend could replace in one step; not needed for 1.1.
- **Free space** comes from `statvfs@openssh.com` when the server offers it, else 0 ("unknown"), which
  the transfer checks already allow.
- **Symlinks.** Listings report links; the backend follows each one with `stat` so a link to a folder
  opens like a folder. A broken link shows as a file that fails to open.
- **Errors.** A new `sftp_error_text` turns SFTP status codes and libssh errors into the same short
  messages (`Permission denied`, `Not found`, `Wrong user name or password`, `Server not reachable`).

## Host keys (the security-relevant part)

SSH's protection against a spoofed server is the host key check. NetShares does it like OpenSSH:

1. Known keys are saved in `~/.config/netshares/known_hosts` (OpenSSH format, mode `0600`). The
   user's own `~/.ssh/known_hosts` is read too, so hosts they've already trusted from a terminal
   aren't asked about again; NetShares never writes to it.
2. **First connection:** a dialog shows the host and the key's SHA-256 fingerprint
   (`SHA256:` + 43 characters, on two lines) with "Trust" and "Cancel". Trust saves the key and connects.
3. **Key changed:** the connection stops with a red warning ("The server's key has changed. This can
   mean someone is intercepting the connection."). There is no "connect anyway" button. If the change
   is expected (the server was reinstalled), the server's edit form gets a "Forget saved key" action,
   after which the first-connection dialog appears again.

The check runs on the worker thread; the question is posted back to the UI thread like any other
completion, and the answer resumes or abandons the connection.

## Logins

- **Password:** as with SMB, remembered (in `servers.conf`, `0600`) or asked for on connect.
- **Key file (1.2, after the rest of SFTP):** a **Key** field with a picker of the keys in `~/.ssh/`
  (or a typed path). The key's passphrase goes in the password field, remembered or asked for the
  same way.
- **Not planned:** ssh-agent (no agent runs on the device by default), keyboard-interactive and 2FA.

Typing a password or passphrase never leaves the device except to that server, and is never logged or
shown in errors (the project's existing rule).

## UI

- **Server form:** a **Type** row at the top (`SMB` / `SFTP`, Space or Left/Right to switch). Switching
  relabels Share → Folder, hides Guest and Domain (and shows Key, from 1.2), and changes the host hint ("port 22").
  The form already has 8 rows and scrolls; one row more is fine.
- **Server list:** the detail column shows `sftp` or the share as now; the icon stays the same.
- **Browser, transfers, file operations:** unchanged.
- **Host-key dialog:** a variant of the confirm dialog with a monospace fingerprint.

## Testing

- Unit tests: config parsing with and without `protocol`, port defaults, validation, SFTP name rules,
  error text, known-hosts decisions (unknown / matches / changed) on fixtures.
- Live tests, like the SMB ones: `scripts/test-sftp-setup.sh` starts an OpenSSH server on
  `localhost:2222` with a test user (password and key), and `NETSHARES_TEST_SFTP_HOST=localhost`
  runs the download, upload, rename and delete engines against it. CI runs the same in its container.
- `netshares-sftpcheck`, like `netshares-smbcheck`, for checking a real server from the command line.
- On the device, against at least one real SSH server (the Unraid box, a Pi) before release.

## Speed

Measured in phase 1 (2026-11-28): a CardputerZero (Gh0st) on Wi-Fi downloading from an OpenSSH 10.6
server on the wired LAN, 24–48 MiB per run, release build of `netshares-sftpcheck`.

| Requests in flight | 1 | 4 | 16 | 32 |
| --- | --- | --- | --- | --- |
| MiB/s (default cipher) | 4.07 | 3.78 | 4.73 | 4.77 |

| Cipher (16 in flight) | MiB/s | CPU time for 48 MiB (user + sys) |
| --- | --- | --- |
| chacha20-poly1305 | 4.5–4.6 | 2.2 s (1.3 + 0.9) in 12.1 s |
| aes128-gcm | 4.5–4.7 | 4.7 s (4.0 + 0.8) in 11.5 s |
| aes256-gcm | 5.0 | |
| aes128-ctr | 4.9 | |

From the PC on the same LAN as the server, 16 in flight reached 30.8 MiB/s against 11.5 MiB/s for one
at a time (debug build), so the pipelining works; on the device, the Wi-Fi link is the limit.

Conclusions:

- **libssh is fast enough.** Every combination runs at the Wi-Fi's speed (~4.5 MiB/s; the desktop SMB
  throttle assumes 4.5 MB/s for this Wi-Fi, but SMB wasn't measured side by side), so the cipher
  doesn't change the speed.
- **ChaCha20 first.** It uses under half of AES-GCM's CPU time for the same transfer (a third of the
  user time; no AES instructions on this CPU), leaving the UI and the battery more headroom. The
  default order is chacha20-poly1305, aes128-gcm, aes256-gcm, aes128-ctr, aes256-ctr.
- **16 requests in flight** (the default): little gain on this Wi-Fi, but a large one on faster or
  higher-latency links, for at most 16 × 256 KiB of memory.

## Phases

1. **Backend spike:** libssh in the desktop and cross builds; connect with a password, list, download;
   speed measured on the device. Decision point: if libssh is clearly too slow, reconsider before
   going further.
2. **Full backend:** upload, mkdir, rename, delete, free space, symlinks, errors, the router. Live
   tests and CI.
3. **Host keys:** known_hosts, the trust dialog, the changed-key stop, "Forget saved key".
4. **UI:** server form Type row, SFTP fields, skipping the share list, help text.
5. **Release:** third-party notice for libssh, `Depends: libssh-4`, README, screenshots, 1.1.0.
6. **Key files (1.2):** the Key field and its `~/.ssh/` picker, passphrases.

## Decisions

Agreed with the owner on 2026-11-28:

1. **libssh**, unless phase 1 turns up a reason not to (mainly speed).
2. **Passwords first.** Key files come in a follow-up (1.2), done properly with a picker.
3. **Key picker:** Enter on the Key field lists the private keys found in `~/.ssh/` (files with a
   matching `.pub`), plus "Type a path...".
4. **Trust the user's `~/.ssh/known_hosts`** as well as NetShares' own list (read only).
