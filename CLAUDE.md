# NetShares: project rules

NetShares is an open-source (MIT) CardputerZero store app for browsing SMB, SFTP and WebDAV servers and
moving files between them and the device. C++17 + LVGL 9.5 + CMake, derived from the official CardputerZero Template.
Design, phases and key layout: [docs/ROADMAP.md](docs/ROADMAP.md). Builds: [docs/BUILDING.md](docs/BUILDING.md).

## Hard platform constraints (store will reject otherwise)

- **Never run as root, never need root.** No `mount`, `sudo`, setuid, polkit, or systemd service.
  `APP_INSTALL_SYSTEMD_SERVICE` stays OFF. SMB goes through libsmb2 in user space.
- `package_name` = CMake `project()` name = Debian package name: lowercase, digits, `.+-`, no underscores.
  It and `store.share_code` are **permanent after the first publish**. Do not change them without the owner.
- `app-builder.json` `version` must equal `project(... VERSION ...)`. Each published version must be higher.
- `.deb` filename: `packagename_version-revision_arm64.deb` (set in `cmake/cm0-package.cmake`).
- Store permissions: `network: true`, everything else false unless a feature truly needs it.
- Screenshots exactly 320×170 PNG; icon square PNG 128–512 (256 recommended), no built-in rounded corners.
- Never leave `TODO` placeholders, a Template/M5Stack author, or the Template maintainer in a release.
- Config lives in `$HOME/.config/netshares/`.

## UI rules (store key specification + official Files app)

- 320×170 screen. The app draws everything, including its 22 px title bar (title, Wi-Fi, battery, clock).
- Bottom key bar for keys `4` to `8`: 22×22 icons centred at x = 49/105/161/217/273, y = 153.
  Forms use a text hint bar ("Tab Next  Enter Save  Esc Cancel") instead.
- Outside text entry, `F`/`X`/`Z`/`C` act as Up/Down/Left/Right without fn, so don't bind those letters to anything else in lists.
- Short `Esc` = back or cancel. A long `Esc` is the system's (quit to HOME): the app can be killed at any time.
- `Fn`+`H` toggles help. `Fn`+`J` is the system screenshot.
- Fonts: DejaVu Sans (UI) and DejaVu Sans Mono (sizes), at least 12 px, Regular or heavier. JetBrains Mono,
  which the guidelines also mention, isn't installed on the device.
- Labels need a fixed one-line height: with automatic height LVGL wraps long text instead of cutting it.
- Everything must work keyboard-only.

## Engineering rules

- No blocking network or large disk I/O on the LVGL thread. Use `remote::Worker` and post results back.
- The main loop must sleep between frames (the device build sets `lv_delay_set_cb`); LVGL's default
  `lv_delay_ms` busy-waits, which kept a core at ~97% even when idle.
- The CardputerZero keyboard driver has no autorepeat: held keys repeat in software (`platform/linux_input.cpp`).
- Transfers write to a temporary name and rename on success; clean up partial files on cancel, error or exit.
- UI code depends only on the `RemoteFs` interface, never on libsmb2, libssh or libcurl directly.
  Network calls go through `remote::Worker`; completions check the screen's `alive_token()`.
- libsmb2 is Debian's 6.2 (`Depends: libsmb2-6`). Its quirks are documented in
  `src/remote/smb/smb_fs.cpp` (forced NTLM, guest on SMB 3.0.2, no `smb2_get_nterror` export).
  Test SMB changes with `NETSHARES_TEST_SMB_HOST=localhost` against `scripts/test-samba-setup.sh`.
- Passwords: stored only in `~/.config/netshares/` with mode `0600`; never logged, shown or included in errors.
- Keep the Template MVVM split: `model` (no LVGL types), `viewmodel` (subjects/actions), `view`, `platform`, `app`.
  The Template's own guidance is in `.agents/skills/` (UI architecture, identity map, release contract);
  read the relevant one before changing those areas.
- New dependencies need an MIT-compatible license; LGPL (libsmb2) is linked dynamically. Record third-party notices.
- Don't claim something works on the device based on the desktop simulator. Say what was actually tested.
- Run the unit tests (`ctest`, see docs/BUILDING.md) after model changes, and add tests for new model logic.
  Check UI changes with a scripted run (`NETSHARES_TEST_KEYS`) and look at the screenshots, with
  `XDG_CONFIG_HOME` pointed at a scratch folder.

## Environment

- Builds run on Linux (WSL Debian on Windows); see docs/BUILDING.md. Packages for testing on a device are
  built with `-DNETSHARES_DEV_BUILD=ON`, or apt may skip installing them as "already the newest version".
- Machine-specific notes belong in `CLAUDE.local.md` (git-ignored), not here.
- `docs/reference/` holds local copies of the cardputer.cc developer docs (key spec, development guidelines,
  submission guide). It is git-ignored and must never be committed: it isn't ours to redistribute.
  Summarize what's needed in our own docs, with links to https://cardputer.cc/#/documents.
- Upstream references: CardputerZero/Template, CardputerZero/AppBuilder (`czdev`), CardputerZero/packages,
  CardputerZero/Files (official file manager: reference for look and behaviour).

## Git

- Commit only when asked. No AI attribution of any kind in commits, PR descriptions or code comments.
- Never commit credentials, test server configs or `docs/reference/`.
