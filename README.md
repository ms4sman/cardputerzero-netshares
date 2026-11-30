# NetShares

Browse SMB network shares and SFTP servers from an M5Stack CardputerZero, and move files between them
and the device, without pulling the SD card or going through a phone.

![Server list](screenshot/servers.png) ![Browsing a share](screenshot/browse.png)
![Downloading a folder](screenshot/transfer.png) ![Choosing files to upload](screenshot/upload.png)

## What it does

- **Servers:** save SMB servers (a NAS, Unraid, TrueNAS, Synology, or a Windows or macOS computer)
  with a login or guest access, and SFTP servers (anything with SSH: a Raspberry Pi, a Linux machine,
  most NASes) with a password or an SSH key from `~/.ssh`. Passwords and key passphrases can be
  remembered or asked for each time.
- **Browse:** list a server's shares and browse their folders, sorted by name, size or date. An SFTP
  server opens at your home folder, or a folder you choose.
- **Server keys (SFTP):** the first connection shows the server's key fingerprint to check and trust,
  as `ssh` does; keys you already trust in `~/.ssh/known_hosts` count too. If a server's key ever
  changes, NetShares refuses to connect and warns you.
- **Download** files and whole folders to `~/Downloads/NetShares` on the CardputerZero, or to another
  folder you choose (Tab on the server list).
- **Upload** files and folders from the CardputerZero into the folder you're browsing. The picker
  opens in your home folder, or a folder you choose.
- **Manage:** create folders, rename, and delete files and folders on the share.
- **Safe transfers:** progress with speed and a cancel key. Files are written under a temporary name
  and only renamed once complete, so a cancelled or failed transfer never leaves a half-written file
  (if the app is closed mid-download, the leftover is cleared the next time it starts).
  Files that already exist get one question for all: keep both, replace or skip (or set one answer
  for every time in Settings).
- **Settings** (Tab on the server list): the download and upload folders, what to do with files that
  already exist, and forgetting all saved passwords or server keys. The browser remembers your sort
  order and hidden-files choice. **About** (at the bottom of Settings) shows the version, the licenses
  and a QR code for this repository.

NetShares speaks SMB 2 and 3 itself (through [libsmb2](https://github.com/sahlberg/libsmb2)), including
shares that require SMB 3 encryption, and SFTP through [libssh](https://www.libssh.org/). Nothing is
mounted and it never needs root.

### Planned

- **WebDAV**: Nextcloud and similar, plus NAS WebDAV servers
- **NFS**: through a user-space client, so still no root
- **FTP / FTPS**

## Keys

| Key | Servers | Browsing a share |
| --- | --- | --- |
| `F` `X` / arrows | Move | Move (hold to scroll) |
| `Enter` | Connect | Open a folder / download a file |
| `Esc` | Hold to exit | Up a folder, then back to the shares (SFTP: the servers) |
| `4` | Connect | Download |
| `5` | Add a server | Upload into this folder |
| `6` | Edit server | New folder |
| `7` | | Rename |
| `8` | Delete server | Delete |
| `Tab` | Settings and About | Sort, hidden files, details, refresh |
| `Fn`+`H` | Help for the current screen | Help for the current screen |

In the server form, choose SMB or SFTP on the Type row (`Space`), type into the fields and use `Tab` to
move between them, `Space` to tick a box, `Enter` to save and `Esc` to cancel. For an SFTP login key,
press `Space` on the Key file row and pick one of the keys in `~/.ssh` (or type a path).

## Install

From the CardputerZero Store (once published), or build it yourself: see [docs/BUILDING.md](docs/BUILDING.md).

Saved servers are stored in `~/.config/netshares/servers.conf`, readable only by your user. Remembered
passwords are kept there in plain text, protected by the file permissions; turn off "Remember password"
on a server to be asked each time instead. Trusted SFTP server keys are kept in
`~/.config/netshares/known_hosts`; to forget one (after reinstalling a server), edit the server and
press `Space` on its Server key row. Key files stay where they are; only their path is saved.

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
libsmb2 and libssh are LGPL-2.1 and are linked dynamically, from Debian's `libsmb2-6` and `libssh-4`
packages.
