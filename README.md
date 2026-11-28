# NetShares

Browse SMB network shares from an M5Stack CardputerZero, and move files between them and the device, without pulling the SD card or going through a phone.

> **Status:** early development. The project is set up from the official
> [CardputerZero Template](https://github.com/CardputerZero/Template); the SMB features are not built yet.
> See [docs/ROADMAP.md](docs/ROADMAP.md).

## Heads up: this is vibe coded

To be upfront: as of now, NetShares is almost entirely vibe coded, built with an AI coding assistant
doing nearly all of the writing. That's not because I can't code. I built this mainly for myself because
I needed it quickly, and I'm sharing the result in case it's useful to anyone else.

So if parts of it feel a bit vibe-codey, that's because they are. I'm not hiding it or pretending otherwise.
The main testing it gets is on my own CardputerZero against my own Unraid server, so treat it accordingly. Bug reports and pull requests
are welcome.

## What it does

- Save SMB servers (a NAS, Unraid, TrueNAS, Synology, or a Windows or macOS computer) with a user login or guest access
- List a server's shares and browse their folders
- Download files and whole folders to the CardputerZero
- Upload files and folders from the CardputerZero to a share
- Create folders, rename and delete on the share
- Shows transfer progress and lets you cancel, and asks before overwriting

NetShares talks SMB 2 and 3 itself (through [libsmb2](https://github.com/sahlberg/libsmb2)), so it never mounts
anything and never needs root.

### Planned

SMB comes first. The app is built so other protocols can be added alongside it later:

- **SFTP**: for any NAS or Linux machine with SSH
- **WebDAV**: Nextcloud and similar, plus NAS WebDAV servers
- **NFS**: through a user-space client, so still no root
- **FTP / FTPS**

## Keys

| Key | Action |
| --- | --- |
| `F` `X` `Z` `C` or arrows | Move |
| `Enter` / `OK` | Open |
| `Esc` | Back (hold to quit to HOME) |
| `4` to `8` | Actions shown on the bottom bar |
| `Tab` | Next field in forms (action menu in the file browser, planned) |
| `Fn`+`H` | Help for the current screen |

The final key layout is described in [docs/ROADMAP.md](docs/ROADMAP.md#ui-and-keys).

## Install

Once published, install it from the CardputerZero Store. To install a build by hand, see
[docs/BUILDING.md](docs/BUILDING.md).

## Building

See [docs/BUILDING.md](docs/BUILDING.md). In short: desktop simulator builds for UI work,
`cp0-cross` presets for the device, all from Linux (WSL on Windows).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md).

## License

MIT. See [LICENSE](LICENSE). Derived from the MIT-licensed CardputerZero Template.
Bundled fonts and icons are under their own licenses ([assets/fonts/LICENSE.txt](assets/fonts/LICENSE.txt)).
libsmb2 is LGPL-2.1 and is linked dynamically.
