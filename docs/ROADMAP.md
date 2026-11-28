# NetShares roadmap and design

## Goal

Get files between SMB shares (mainly a home NAS) and the CardputerZero directly on the device,
with the basic file operations anyone would expect. It doesn't need to be fancy.

## Decisions so far

| Decision | Choice | Why |
| --- | --- | --- |
| Base | CardputerZero Template (C++17, LVGL 9.5, CMake) | Official starting point; matches the store's packaging checks and the look of the official apps. |
| SMB implementation | libsmb2, in user space | Apps must not run as root, which rules out `mount -t cifs`. libsmb2 is small, supports SMB 2/3 including SMB 3 encryption, and can list shares. |
| libsmb2 delivery | `Depends: libsmb2-6` (Debian 13 main, version 6.2) | Confirmed on a device on 2026-11-27. Installed automatically by apt; nothing bundled. LGPL-2.1, linked dynamically. The cross build needs the arm64 headers and `.so` in the BSP sysroot. |
| Protocol scope | SMB only for v1, behind a `RemoteFs` interface | SFTP, WebDAV, NFS and FTP/FTPS are planned as later backends, added without touching the UI. |
| Name | NetShares / `netshares` (provisional) | Generic, so it doesn't lock the app to SMB. The package name and share code are **permanent after the first publish**. |
| Downloads go to | `~/Downloads/NetShares/` by default, changeable | `~/Downloads` is what other store apps (ZeroSend) use. |
| Settings and servers | `~/.config/netshares/` (store guideline), servers file mode `0600` | |
| Background running | None (`background_service: false`) | Transfers stop when the app closes; partial files must be cleaned up. |

## Architecture

The Template's MVVM layers, plus a remote file system layer:

```text
src/
  remote/      RemoteFs interface (list, stat, read, write, mkdir, rename, delete)
    smb/       libsmb2 backend
  transfer/    worker thread: download/upload queue, progress, cancel, temp-file-then-rename
  model/       servers, browsing state, transfer state (no LVGL types)
  viewmodel/   UI actions and LVGL subjects
  view/        screens and widgets
  platform/    input, display, screenshot (from Template)
  app/         lifecycle, screen routing (from Template)
```

Rules:

- **SMB calls never run on the LVGL thread.** Every network call blocks, so it runs on a worker thread
  and posts results back. The UI must stay responsive and ESC must always work.
- **Downloads and uploads write to a temporary name and rename on success**, so a cancelled or interrupted
  transfer never leaves a truncated file under the real name.
- The UI knows only `RemoteFs`, never libsmb2.

## UI and keys

Based on the store's key specification and the official Files app.

**Screen:** 320×170. The system status bar covers the top 20 px. The bottom key bar icons are 22×22,
centred at x = 49/105/161/217/273, y = 153, each pointing at keys 4 to 8.

**Look:** follow the official Files app: black background, dark grey (`#313131`) path bar, white
selected text and grey (`#9A9A9A`) unselected text. Confirmation dialogs offer "ESC: Cancel" and
"Enter: OK", with a red confirm button for destructive actions. Fonts: DejaVu Sans for the UI and
JetBrains Mono where alignment helps, at least 12 px (store guideline; the Template defaults to Noto CJK
and needs changing).

**Keys:**

| Context | Keys |
| --- | --- |
| Everywhere | `Esc` back / cancel (a long press is the system's: quit to HOME). `Fn`+`H` help. |
| Lists (outside text entry) | `F`/`X` or Up/Down move, `Z`/`C` or Left/Right, PgUp/PgDn page, `Enter` open |
| Server list | `4` connect, `5` add, `6` edit, `7` (unused), `8` delete |
| Remote file browser | `4` download, `5` upload here, `6` new folder, `7` rename, `8` delete. `Tab` opens the full action menu (info, sort, show hidden, refresh, select several) |
| Forms (server edit, rename) | Letters type text. A text hint bar at the bottom: `Tab` next field, `Enter` save, `Esc` cancel |

Because `F`/`X`/`Z`/`C` are arrows in lists, list shortcuts must not use those letters.

## Screens

1. **Servers:** the saved list, plus "Add server". Shows the last connection result.
2. **Server edit:** name, host, port, share (optional), user, password, domain, guest toggle, SMB 3 encryption toggle.
3. **Shares:** the share list on the server (skipped if the server entry names a share).
4. **Remote browser:** path bar, file list with icon, name, size and date; the bottom key bar.
5. **Local picker:** browse the device for uploads, and choose a download folder.
6. **Transfers:** current item, bytes and speed, overall progress, cancel. Asks on overwrite: replace, skip, rename, apply to all.
7. **Help:** fn+H overlay with keys for the current screen.
8. **Settings:** download folder, show hidden files, sort order, theme.

## Phases

1. **Foundation:** strip the Template demo screens; theme, fonts and bottom key bar matching the guidelines; app shell with screen routing and help.
   *Done in the simulator, pending a device check:* full keyboard input (Shift, sym-layer symbols, repeat),
   key bar, list, confirm dialog, per-screen help, server list and add/edit form (servers kept in memory
   until phase 3).
   *Saving servers to disk (from phase 3) was pulled forward:* `~/.config/netshares/servers.conf`,
   mode 0600 in a 0700 folder, written atomically, with a per-server "Remember password" option.
2. **SMB core:** build libsmb2 (desktop and cross); `RemoteFs` and the SMB backend; worker thread; a test command-line tool against a local Samba server.
   *Done, pending a device check:* plus Connect in the UI (share list, error messages, Retry, a
   password prompt when it isn't remembered). libsmb2 6.2 quirks handled: NTLM is requested
   explicitly (Debian's build tries Kerberos first), guest sessions use SMB 3.0.2 (a 3.1.1 guest
   tree connect is wrongly signed), and NT status codes are read from the error text.
3. **Servers:** server list and edit form, config storage (`0600`), connect and error messages.
   *Done, built across other phases rather than as one:* list and form in phase 1, saving in its own
   commit ahead of phase 2, connecting and error messages in phase 2. Showing each server's last
   connection result in the list moved to Later.
4. **Browse:** share list, folder navigation, sort, file info.
   *Done, pending a device check:* browser with folders first, type icons, sizes; Esc/Z up (reselecting
   the folder you left), Enter/C into folders; Tab menu (details, sort by name/size/date, show hidden,
   refresh); servers saved with a share open straight into it; one connection reused across folders,
   reconnecting once if the server dropped it. Sort and hidden settings last for the session.
5. **Downloads:** single files then folders, progress, cancel, temp-file-then-rename, overwrite prompt.
   *Done, pending a device check:* 4 (or Enter on a file) downloads the selected file or folder to
   `~/Downloads/NetShares`. Plan first (walk folders, total size, free-space check), confirm, then a
   progress panel (bar, bytes, speed, file count) with Esc to cancel. Existing files: one menu for all
   (keep both as "name (1)", replace, skip). Files land as `.netshares-part` and are renamed when complete
   and fsynced; remote modified times are kept. Engine unit-tested, plus a live byte-for-byte test.
6. **Uploads:** local picker, single files then folders.
   *Done, pending a device check:* 5 in the browser switches the list to a picker over the device's home
   folder (title "~/x → share/y"); 5 or Enter on a file uploads into the remote folder it was opened from.
   Server free-space check, the same conflict menu and progress panel as downloads. Uploads land as
   `.netshares-part` and are renamed when complete; "Replace" moves the old file aside, moves the new
   one in, then deletes the old one (restoring it if that fails), so a failure never loses both copies.
7. **File management:** new folder, rename, delete (with confirmation; recursive delete for folders).
   *Done, pending a device check:* 6 new folder (then selects it), 7 rename (prompt pre-filled), 8 delete
   (red confirm; folders "and everything in it", deepest first; the cursor stays in place). Names are
   checked against SMB's rules (no \ / : * ? " < > |, no trailing dot/space) and refused if taken;
   case-only renames are allowed. On the server only: the local picker has no file management.
8. **Store release:** our own icon (`assets/images/netshares*.png` are still the Template's), 320×170 screenshots, app-builder.json complete, test on the device, demo video, `czdev publish`.

Later: more `RemoteFs` backends (SFTP via libssh, WebDAV, NFS via libnfs in user space, FTP/FTPS),
server discovery (mDNS / WS-Discovery), last connection result in the server list, resuming transfers, a transfer queue,
selecting several files at once, text and image preview.

## Open questions

- Final app name, package name and share code (all permanent after the first publish).
- GitHub owner and repository, for `source_repo` and `author`.
- USB drives: the SD card is the root file system (so `$HOME` is on it), but a USB stick would mount elsewhere. Worth offering in the local picker later.
