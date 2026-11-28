# NetShares

Browse SMB network shares from an M5Stack CardputerZero, and move files between them and the device, without pulling the SD card or going through a phone.

> **Status:** early development. The project is set up from the official
> [CardputerZero Template](https://github.com/CardputerZero/Template); the SMB features are not built yet.
> See [docs/ROADMAP.md](docs/ROADMAP.md).

## What it does

- Save SMB servers (a NAS, Unraid, TrueNAS, Synology, or a Windows or macOS computer) with a user login or guest access
- List a server's shares and browse their folders
- Download files and whole folders to the CardputerZero
- Upload files and folders from the CardputerZero to a share
- Create folders, rename and delete on the share
- Shows transfer progress and lets you cancel, and asks before overwriting

NetShares talks SMB 2 and 3 itself (through [libsmb2](https://github.com/sahlberg/libsmb2)), so it never mounts
anything and never needs root.

## Keys

| Key | Action |
| --- | --- |
| `F` `X` `Z` `C` or arrows | Move |
| `Enter` / `OK` | Open |
| `Esc` | Back (hold to quit to HOME) |
| `4` to `8` | Actions shown on the bottom bar |
| `Tab` | Action menu |
| `Fn`+`H` | Help |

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
