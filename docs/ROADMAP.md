# NetShares roadmap and design

## Goal

Get files between file servers (SMB shares on a home NAS, SFTP, WebDAV) and the CardputerZero
directly on the device, with the basic file operations anyone would expect. It doesn't need to be fancy.

## Decisions

| Decision | Choice | Why |
| --- | --- | --- |
| Base | CardputerZero Template (C++17, LVGL 9.5, CMake) | Official starting point; matches the store's packaging checks and the look of the official apps. |
| SMB implementation | libsmb2, in user space | Apps must not run as root, which rules out `mount -t cifs`. libsmb2 is small, supports SMB 2/3 including SMB 3 encryption, and can list shares. |
| libsmb2 delivery | `Depends: libsmb2-6` (Debian 13 main, version 6.2) | Installed automatically by apt; nothing bundled. LGPL-2.1, linked dynamically. Cross builds fetch the arm64 packages from Debian with pinned SHA-256. |
| Protocol scope | SMB in 1.0; SFTP (libssh, see [SFTP.md](SFTP.md)) and WebDAV (libcurl + expat, see [WEBDAV.md](WEBDAV.md)) from 1.1; behind a `RemoteFs` interface | NFS and FTP/FTPS can be added as further backends. |
| Name | NetShares / `netshares`, share code `NSHR` | Generic, so it doesn't lock the app to SMB. The package name and share code are **permanent after the first publish**. |
| Downloads go to | `~/Downloads/NetShares/` | `~/Downloads` is what other store apps (ZeroSend) use. Changeable in Settings (Tab on the server list); saved in `~/.config/netshares/settings.conf`. |
| Servers | `~/.config/netshares/servers.conf` (store guideline), mode `0600` in a `0700` folder | Remembered passwords are plain text, protected by the file permissions; per-server "Remember password" can turn that off. |
| Background running | None (`background_service: false`) | Transfers stop when the app closes; partial files are removed on cancel or error. |

## Architecture

The Template's MVVM layers, plus a remote file system layer:

```text
src/
  remote/        LVGL-free, unit-tested
    remote_fs.h    RemoteFs interface (list, stat, read, write, mkdir, rename, delete, free space)
    smb/           libsmb2 backend (and its workarounds for libsmb2 6.2)
    sftp/          libssh backend (host-key checks, pipelined transfers)
    webdav/        libcurl backend; dav_protocol.* (PROPFIND XML, URLs), dav_cert.* and
                   trusted_certs.* (self-signed certificates trusted on first use)
    routing_fs.*   sends each call to the SMB, SFTP or WebDAV backend
    worker.*       background thread for every network call; results posted back to the UI thread
    download.*     plan + run downloads (temp-file-then-rename, conflicts, progress, cancel)
    upload.*       plan + run uploads (same, plus a safe replace on the server)
    file_ops.*     new folder, rename, recursive delete
    listing.*      sorting, hidden files, sizes/dates, names and paths
    error_text.*   SMB, SSH, SFTP and HTTP errors as short messages
  model/         servers and their storage, settings, known SSH hosts, SSH key files, the Gh0st
                 sounds switch (no LVGL types)
  viewmodel/     UI actions and LVGL subjects
  view/          screens and widgets
  platform/      keyboard input (software key repeat), display, screenshot, Gh0st system sounds
  app/           lifecycle, screen routing, key dispatch, desktop simulator and key-script test hook
```

Rules:

- **Network calls never run on the LVGL thread.** Every call blocks, so it runs on the worker and posts
  results back. The UI must stay responsive and Esc must always work.
- **Transfers write to a temporary name (`.netshares-part`) and rename on success**, so a cancelled or
  interrupted transfer never leaves a truncated file under the real name. Replacing a file on the server
  never risks losing both copies.
- The UI knows only `RemoteFs`, never libsmb2, libssh or libcurl.

## UI and keys

Based on the store's key specification and the official Files app.

**Screen:** 320×170. A 22 px title bar (title, Wi-Fi, battery, clock) at the top; the content area; a
bottom key bar whose 22×22 icons are centred at x = 49/105/161/217/273, y = 153, above keys 4 to 8.
Long titles (deep paths) scroll.

**Look:** follows the official Files app: black background, dark grey (`#313131`) bars, white selected
text and grey (`#9A9A9A`) unselected text, yellow (`#FED40D`) accent. Dialogs offer "Esc: Cancel" and
"Enter: OK", with a red confirm button for destructive actions. Fonts: DejaVu Sans for the UI and
DejaVu Sans Mono for sizes, at least 12 px (store guideline).

**Keys:**

| Context | Keys |
| --- | --- |
| Everywhere | `Esc` back / cancel (on the server list, hold to exit). `Fn`+`H` help for the current screen. |
| Lists | `F`/`X` or Up/Down move (hold to scroll), `Z`/`C` or Left/Right, PgUp/PgDn page, `Enter` open |
| Server list | `4` connect, `5` add, `6` edit, `8` delete, `Tab` settings |
| Shares | `Enter` open, `R` refresh |
| Share browser | `4` download, `5` upload here, `6` new folder, `7` rename, `8` delete, `R` refresh. `Space` marks several items for `4`, `5` (in the picker) and `8`; `Esc` clears marks first. `Tab`: download to..., details, sort, show hidden, select all, refresh |
| Download folder picker | Folders on the device only. `Enter` open, `5` save here, `6` new folder, `Esc` up / cancel at the top. Opens from "Download to..." or `Tab` in the download dialog (or "Save somewhere else" when files already exist); starts in the download folder |
| Upload picker | `5` (or `Enter` on a file) upload, `Enter` open folder, `Esc` up / back to the share |
| Forms | Letters type. A hint bar at the bottom: `Tab` next field, `Enter` save, `Esc` cancel. `Space` ticks a box |

Because `F`/`X`/`Z`/`C` are arrows in lists, list shortcuts must not use those letters.

**Sounds:** none of our own (no audio permission or library). On Gh0st, which gives each app a socket
to its shell (`GH0ST_SHELL_FD`), we ask the shell for its system sounds: `move` when a list's or form's
selection moves, `select` for `Enter`, a live key-bar key, `Space` and `Tab`'s menu, `back` for `Esc`,
`notice` when a transfer finishes and `error` when one fails or a folder won't open. Only while Gh0st's
System sounds switch (`gh0st.sounds` in `~/.config/cardputerzero/config.json`) is on. Typing makes none.
See `src/platform/system_sounds.h`.

## Screens

1. **Servers:** the saved list (empty state: "Press 5 to add one").
2. **Server edit:** type (SMB, SFTP or WebDAV), name, host (optionally `host:port`; WebDAV: or a
   pasted URL), HTTPS (WebDAV), share or (SFTP) folder or (WebDAV) path, guest access (SMB), user, key
   file (SFTP: Space picks one from `~/.ssh`), password or passphrase, remember password, domain (SMB),
   saved server key (SFTP) or trusted certificate (WebDAV; Space forgets it).
3. **Shares:** the server's shares, without hidden and system ones (skipped if the server names a share,
   and for SFTP servers).
4. **Browser:** folders first, type icons, sizes; the upload picker is a mode of this screen, over the
   device's home folder or the folder chosen in Settings. The sort order and hidden files are remembered.
5. **Settings:** one row per setting, its value on a second line (Tab on the server list); the rows
   scroll. Download folder, upload picker folder (an empty folder means the default), when a file
   already exists (ask, keep both, replace, skip), forget saved passwords, forget server keys, About.
6. **About:** version (the full package version on test builds), license and author, the libraries
   and assets used, and a QR code for the source repository.
7. **Overlays:** progress panel (bar, bytes, speed, file count, cancel), confirm and info dialogs, text
   prompt, Tab action menu, help.

## Phases

All built and confirmed on a CardputerZero (Gh0st) against an Unraid server, unless noted.

1. **Foundation:** app shell, full keyboard input (Shift, sym-layer symbols, software key repeat), key bar,
   list, dialogs, per-screen help, Files-app look.
2. **SMB core:** libsmb2 for desktop and device, `RemoteFs`, worker thread, share list, plain-language
   errors. libsmb2 6.2 quirks handled: NTLM requested explicitly (Debian's build tries Kerberos first),
   guest sessions on SMB 3.0.2 (a 3.1.1 guest tree connect is wrongly signed), NT status read from the
   error text.
3. **Servers:** list, add/edit form, saving to disk, password prompt when not remembered.
4. **Browse:** folders, sorting, hidden files, details, one connection reused (reconnecting once if the
   server dropped it).
5. **Downloads:** files and folders; free-space check; one keep-both/replace/skip question; progress
   and cancel. Also fixed: the main loop busy-waited (a core at ~97% even when idle; now ~1%).
6. **Uploads:** picker over the home folder; server free-space check; safe replace. (From 1.1,
   leftovers of an interrupted upload are tidied up when the folder is next listed, once over an hour
   old: unfinished parts deleted, a file caught mid-replace put back.)
7. **File management:** new folder, rename, delete (folders recursively), names checked against SMB's rules.
8. **Store release:** version 1.0.0 (SMB only) approved in the store on 2026-12-01.

Guest access is tested against a local Samba server but not yet against Unraid.

### Release 1.1

Built and tested in the desktop simulator (and, where noted, on the CardputerZero with Gh0st):

- **SFTP** with passwords or key files and host-key checking ([SFTP.md](SFTP.md)); speed measured on
  the device.
- **WebDAV** over HTTPS or HTTP, with self-signed certificates trusted on first use ([WEBDAV.md](WEBDAV.md)).
- **Settings and About:** download and upload folders, the answer for existing files, forgetting
  passwords and server keys; the download-folder settings were confirmed on the device.
- **Several items at once:** Space marks and moves down, Esc clears the marks first, marks stay in the
  current folder; Enter, rename and details act on the cursor item.
- **Leftover cleanup:** unfinished downloads on the device at startup (confirmed on the device), and
  interrupted uploads on servers when their folder is listed.
- **Download to another folder** for one download (Tab menu, or Tab in the download dialog).
- **Gh0st system sounds.**

Before publishing: a check of the whole build on the device and once on the stock OS.

## Later

- NFS (libnfs, user space), FTP/FTPS.
- Server discovery (mDNS / WS-Discovery); last connection result in the server list.
- Resuming transfers; a transfer queue. Maybe: carrying a selection across folders.
- WebDAV: Nextcloud's chunked upload, for files over a proxy's size limit (Cloudflare: 100 MB).
- USB drives in the upload picker (the SD card is the root file system; a stick mounts elsewhere).
- Text and image preview.
