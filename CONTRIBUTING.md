# Contributing to NetShares

Thanks for helping. Issues and pull requests are welcome.

## Before you start

- Read [docs/ROADMAP.md](docs/ROADMAP.md) for the design and the current phase.
- Build instructions are in [docs/BUILDING.md](docs/BUILDING.md).
- For larger changes, open an issue first so we can agree on the approach.

## Ground rules

- **No root.** The app runs as the logged-in user. Don't add anything that needs `sudo`, a mount,
  setuid, polkit rules or a root service. The store rejects apps that run as root.
- **Keep the UI thread free.** Network and disk work runs on the worker thread. The UI must
  respond and `Esc` must work even when a server is slow or unreachable.
- **Never log or commit secrets.** Passwords must not appear in logs, screenshots, crash output
  or test fixtures. Use a local Samba server with throwaway accounts for testing.
- **Keyboard only.** Every feature must work from the CardputerZero keyboard and follow the key
  layout in the roadmap.
- **Licenses.** New dependencies must have a license compatible with MIT distribution. LGPL
  libraries must be linked dynamically. Note new third-party assets in `assets/fonts/LICENSE.txt`
  or the relevant notice file.

## Code style

- C++17, following the existing Template structure (model / viewmodel / view / platform).
- Model code has no LVGL types; the UI doesn't call libsmb2 or libssh directly (it goes through `RemoteFs`).
- Keep functions small and names descriptive; comment the why, not the what.

## Pull requests

- One topic per pull request, with a clear description of what changed and how you tested it
  (desktop simulator, device, or both).
- Include a screenshot (`Fn`+`J` on the device) for UI changes.
- Don't bump the version or edit `app-builder.json` store metadata unless the change is about releasing.
