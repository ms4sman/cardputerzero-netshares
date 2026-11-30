# SFTP support: design

Status: phases 1–4 done on `dev` (2026-11-28), and key files (phase 6, first planned for 1.2) on
2026-11-30, so they can ship together in 1.1. Next: phase 5 (release), after 1.0.x.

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
| `type` | `smb` (default, so existing `servers.conf` files load unchanged) | `sftp` |
| `host` | `host` or `host:port` (445) | `host` or `host:port` (22) |
| `share` | share name, optional | shown as **Folder**: where browsing starts, optional (empty = the user's home folder) |
| `username` | | required |
| `password` | | password, or the key's passphrase |
| `key_file` | not used | optional path to a private key; empty = password login |
| `domain`, `guest` | used | hidden, not saved |

`split_host_port` takes the protocol's default port. `validate` requires a user name for SFTP.

## RemoteFs changes

The interface stays the same shape. What changes:

- `ConnectParams` gains `protocol` and `key_file`. For SFTP, `share` is the starting folder: the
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
- **Errors.** `describe_ssh_error` and `describe_sftp_status` turn libssh errors and SFTP status codes
  into the same short messages as SMB's (`Access denied`, `Not found`, `Wrong username or password`).

## Host keys (the security-relevant part)

SSH's protection against a spoofed server is the host key check. NetShares does it like OpenSSH:

1. Known keys are saved in `~/.config/netshares/known_hosts` (OpenSSH format, written by libssh). The
   user's own `~/.ssh/known_hosts` is read too (hashed names included), so hosts they've already
   trusted from a terminal aren't asked about again; NetShares never writes to it.
2. **First connection:** a dialog shows the host, the key type and its SHA-256 fingerprint
   (`SHA256:` + 43 characters, on two lines) with "Trust" and "Cancel". Trust saves the key and connects.
3. **Key changed** (or known with a different key type): the connection stops with a red warning
   ("…'s key has changed! This may not be your server."). There is no "connect anyway" button. A toast
   then explains the way out for an expected change (a reinstalled server): the server's edit form has
   a **Server key** row ("Saved · Space: forget"); after forgetting, the first-connection dialog appears again.
   A key that is only in `~/.ssh/known_hosts` has to be removed there (`ssh-keygen -R host`).

How it works: the backend's connect() checks the key (libssh's `ssh_session_is_known_server`) on the
worker thread. An unknown or changed key fails the connection and sets `host_key_problem()` with the
fingerprint; the browser shows the dialog. Trusting stores the fingerprint on the active server for this
session only, and the next connect passes it as `ConnectParams::host_key`: the backend accepts an
*unknown* key only if it is exactly that one, and saves it. A changed key is never accepted, approval
or not. So nothing waits on the user while a connection is half open, and a key that changes between
the question and the answer is simply asked about again.

## Logins

- **Password:** as with SMB, remembered (in `servers.conf`, `0600`) or asked for on connect.
- **Key file:** the **Key file** row; Space opens a picker of the private keys in `~/.ssh/` (found by
  their contents, so a key without a `.pub` file counts too), "No key (password)" and "Type a
  path...". With a key, the password field becomes **Passphrase**, remembered or asked for the same
  way. A key without a passphrase is never asked about: the app reads the key file to see whether it
  has one (OpenSSH's format and the older PEM ones). A key login doesn't fall back to the password.
  The key file stays where it is; `servers.conf` saves only its path.
- **Not planned:** ssh-agent (no agent runs on the device by default), keyboard-interactive and 2FA.

Typing a password or passphrase never leaves the device except to that server, and is never logged or
shown in errors (the project's existing rule).

## UI

- **Server form:** a **Type** row at the top (`SMB` / `SFTP`, Space or Left/Right to switch). Switching
  relabels Share → Folder ("optional: your home folder"), hides Guest and Domain, and shows the
  **Key file** row (Space: picker) and the **Server key** row (saved or not; Space forgets).
- **Server list:** the detail column shows `sftp`; the icon stays the same.
- **Browser:** opens straight at the folder (no share list); its title is the folder, or the server's
  name for the home folder; Esc at the top goes back to the server list. Transfers and file operations
  are unchanged, except that names follow the server's rules.
- **Host-key dialogs:** a variant of the confirm dialog with the fingerprint in monospace.

## Testing

- Unit tests: config parsing with and without `type`, port defaults, validation, SFTP name rules,
  error text, known-hosts decisions (unknown / matches / changed) on fixtures, key files (which
  are keys, which have a passphrase, the `~/.ssh` list).
- Live tests, like the SMB ones: `scripts/test-sftp-setup.sh` starts an OpenSSH server on
  `127.0.0.1:2222` with a test user that logs in with a password or one of the throwaway keys it makes
  in `/srv/netshares-test/keys` (with and without a passphrase, PEM, one the server rejects), and
  `NETSHARES_TEST_SFTP_HOST=127.0.0.1` runs the key logins and the download, upload, rename and
  delete engines against it. CI runs the same in its container.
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
5. **Release:** third-party notice for libssh, `Depends: libssh-4`, README, screenshots, 1.1.0. The
   notices and store text are done (with WebDAV's, on the `webdav` branch); the rest comes with the
   1.1 release, which carries SFTP and WebDAV together.
6. **Key files (done early, for 1.1):** the Key file row and its `~/.ssh/` picker, passphrases.

## Decisions

Agreed with the owner on 2026-11-28:

1. **libssh**, unless phase 1 turns up a reason not to (mainly speed).
2. **Passwords first.** Key files come in a follow-up (1.2), done properly with a picker.
3. **Key picker:** the Key file row lists the private keys found in `~/.ssh/`, plus "Type a path...".
   (Built with Space rather than Enter, which saves the form; and keys are recognised by their
   contents rather than by a matching `.pub`.)
4. **Trust the user's `~/.ssh/known_hosts`** as well as NetShares' own list (read only).
