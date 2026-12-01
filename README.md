# NetShares

Browse SMB network shares, SFTP servers and WebDAV servers (Nextcloud and others) from an M5Stack
CardputerZero, and move files between them and the device, without pulling the SD card or going
through a phone.

![Server list](screenshot/servers.png) ![Browsing a share](screenshot/browse.png)
![Downloading a folder](screenshot/transfer.png) ![Choosing files to upload](screenshot/upload.png)

## What it does

- **Servers:** save SMB servers (a NAS, Unraid, TrueNAS, Synology, or a Windows or macOS computer)
  with a login or guest access, and SFTP servers (anything with SSH: a Raspberry Pi, a Linux machine,
  most NASes) with a password or an SSH key from `~/.ssh`, and WebDAV servers (Nextcloud, ownCloud,
  NAS WebDAV servers; paste the WebDAV address Nextcloud shows). Passwords and key passphrases can be
  remembered or asked for each time.
- **Browse:** list a server's shares and browse their folders, sorted by name, size or date. An SFTP
  server opens at your home folder, or a folder you choose; a WebDAV server at its WebDAV path.
- **Server keys (SFTP):** the first connection shows the server's key fingerprint to check and trust,
  as `ssh` does; keys you already trust in `~/.ssh/known_hosts` count too. If a server's key ever
  changes, NetShares refuses to connect and warns you.
- **Certificates (WebDAV):** HTTPS by default, checked against the system's trusted authorities. A
  self-signed certificate (common on NASes) is shown with its fingerprint to check and trust once; if
  it later changes, NetShares refuses to connect. Plain HTTP works too, with a warning that the
  password then crosses the network unencrypted.
- **Download** files and whole folders to `~/Downloads/NetShares` on the CardputerZero, or to another
  folder you choose (Tab on the server list). To save one download somewhere else, press `Tab` in the
  download dialog, or choose "Download to..." from the `Tab` menu: pick a folder on the CardputerZero
  (`6` makes a new one) and press `5` to save there.
- **Upload** files and folders from the CardputerZero into the folder you're browsing. The picker
  opens in your home folder, or a folder you choose.
- **Manage:** create folders, rename, and delete files and folders on the share.
- **Several at once:** mark items with `Space` to download, upload or delete them together, with one
  question and one progress bar (`Tab` has Select all).
- **Safe transfers:** progress with speed and a cancel key. Files are written under a temporary name
  and only renamed once complete, so a cancelled or failed transfer never leaves a half-written file
  (if the app is closed mid-download, the leftover is cleared the next time it starts; one left on a
  server by an interrupted upload is cleared the next time you open that folder, and a file that was
  being replaced is put back).
  Files that already exist get one question for all: keep both, replace or skip (or set one answer
  for every time in Settings).
- **Settings** (Tab on the server list): the download and upload folders, what to do with files that
  already exist, and forgetting all saved passwords or server keys. The browser remembers your sort
  order and hidden-files choice. **About** (at the bottom of Settings) shows the version, the licenses
  and a QR code for this repository.
- **Sounds on Gh0st:** on the [Gh0st](https://github.com/therezor/CardPuterZeroOS) community OS,
  soft ticks as you move and choose, and a chime when a transfer finishes, played by Gh0st itself, so
  they follow its System sounds switch, volume and mute. The stock OS has no system sounds, so
  NetShares is silent there.

NetShares speaks SMB 2 and 3 itself (through [libsmb2](https://github.com/sahlberg/libsmb2)), including
shares that require SMB 3 encryption, SFTP through [libssh](https://www.libssh.org/), and WebDAV through
[libcurl](https://curl.se/libcurl/). Nothing is mounted and it never needs root.

### Planned

- **WebDAV uploads over 100 MB through Cloudflare** and similar proxies (Nextcloud's chunked upload)
- **NFS**: through a user-space client, so still no root
- **FTP / FTPS**

## Keys

| Key | Servers | Browsing a share |
| --- | --- | --- |
| `F` `X` / arrows | Move | Move (hold to scroll) |
| `Enter` | Connect | Open a folder / download a file |
| `Space` | | Mark or unmark an item and move down (to download, upload or delete several) |
| `Esc` | Hold to exit | Clear the marks; up a folder, then back to the shares (SFTP, WebDAV: the servers) |
| `4` | Connect | Download (the marked items, or the one under the cursor) |
| `5` | Add a server | Upload into this folder |
| `6` | Edit server | New folder |
| `7` | | Rename |
| `8` | Delete server | Delete (the marked items, or the one under the cursor) |
| `Tab` | Settings and About | Download to another folder, details, sort, hidden files, select all, refresh |
| `R` | | Refresh (also on the list of shares) |
| `Fn`+`H` | Help for the current screen | Help for the current screen |

In the server form, choose SMB, SFTP or WebDAV on the Type row (`Space`), type into the fields and use
`Tab` to move between them, `Space` to tick a box, `Enter` to save and `Esc` to cancel. For an SFTP
login key, press `Space` on the Key file row and pick one of the keys in `~/.ssh` (or type a path). For
WebDAV, paste the whole address (`https://cloud.example.com/remote.php/dav/files/me/`) into Host: it's
split into host, HTTPS and path when saved.

## Install

From the CardputerZero Store, or build it yourself: see [docs/BUILDING.md](docs/BUILDING.md).

Saved servers are stored in `~/.config/netshares/servers.conf`, readable only by your user. Remembered
passwords are kept there in plain text, protected by the file permissions; turn off "Remember password"
on a server to be asked each time instead. Trusted SFTP server keys are kept in
`~/.config/netshares/known_hosts`; to forget one (after reinstalling a server), edit the server and
press `Space` on its Server key row. Key files stay where they are; only their path is saved. Trusted
WebDAV certificates are kept in `~/.config/netshares/trusted_certs` (the server's Certificate row
forgets one).

## Heads up: this is vibe coded

To be upfront: as of now, NetShares is almost entirely vibe coded, built with an AI coding assistant
doing nearly all of the writing. That's not because I can't code. I built this mainly for myself because
I needed it quickly, and I'm sharing the result in case it's useful to anyone else.

So if parts of it feel a bit vibe-codey, that's because they are. I'm not hiding it or pretending otherwise.
The main testing it gets is on my own CardputerZero against my own Unraid server, so treat it accordingly.
Bug reports and pull requests are welcome.

## Building and contributing

- [docs/BUILDING.md](docs/BUILDING.md): desktop simulator, device builds, tests, the local Samba test server
- [docs/ROADMAP.md](docs/ROADMAP.md): design, decisions and what's next
- [CONTRIBUTING.md](CONTRIBUTING.md): ground rules for changes

## License

MIT. See [LICENSE](LICENSE). Derived from the MIT-licensed
[CardputerZero Template](https://github.com/CardputerZero/Template).
Bundled icons are under their own license ([assets/fonts/LICENSE.txt](assets/fonts/LICENSE.txt)).
libsmb2 and libssh (LGPL-2.1), libcurl, expat and OpenSSL are linked dynamically, from Debian's
packages; LVGL is compiled in. Details and license texts: [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
