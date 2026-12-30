# Mattekar

**Mattekar** (named for the AC snow shark) is a modern client for **Asheron's Call**, the
long-defunct MMO, built on **Unreal Engine 5**. It plays on community
[ACE](https://github.com/ACEmulator/ACE) emulated servers with a modern renderer, native UI and
modern controls, while the game itself aims to play as retail did: the server stays the
authority, and retail's own behaviour is the default. Each release is also smoke-tested on a
GDLE server, and players use it on community servers such as Derptide, Dreamweave and Dark
Destiny (which has its own game files).

## How it works

The Unreal client is the AC client. It speaks the game's UDP protocol to the server itself,
decodes every server message into its own object model, and runs physics and motion ported to
match retail's, checked against the retail client (a few known differences are still open). It draws the world from content that setup builds out of the player's own game files.

```
ACE/GDLE server <--UDP--> Mattekar (Unreal Engine 5, 64-bit)
                            native core: login, messages, object model, physics, motion
                            presentation: world, effects, UI, audio, input, camera
                                 ^
                                 | runtime content, built locally from the
                                 | player's own Asheron's Call DATs (datpipe, setup)
```

The native core is engine-free C++ (`AcClientCore`); Unreal domains present what it holds.
The original arrangement is still in the repository: the 32-bit retail `acclient.exe` running
hidden, with an injected bridge DLL feeding Unreal through shared memory. Developers keep it
for side-by-side comparisons with the stock client and for bridge work. Player builds run
native only.

## How it looks

- **Remastered**, **Restored** and **Classic** are the presentation renditions, chosen per
  family of content: Mattekar's own authored art, the retail assets cleaned up with their
  identity kept, and the retail assets as exported. Content without a Remastered version
  falls back to Restored, then Classic.
- **Original View** reproduces the retail client's look and is the reference every
  rendition is compared against.
- **Modern behaviour switches** let a player choose, per retail quirk (a creature that
  rubber-bands, a snap when a jump lands), between Faithful (retail exactly) and Modern
  (smoothed on screen only); Original View is always Faithful, and a switch never changes
  what the server sees.
- **Weather and seasons** dress the world on top of the retail sky and terrain, and the
  native UI offers an **ACUI** theme modelled on the retail interface beside Mattekar's own.

## Getting it

Players install and update through the Mattekar setup app, which builds the game's content
from their own Asheron's Call installation; no Turbine assets are shipped. The public beta
downloads from [mattekar.ac](https://mattekar.ac). Mattekar opens its own server lobby, with
the community server directory, saved servers and saved accounts, and can load Decal plugins
through a bundled plugin host and RynthSuite through RynthLink.

To add another release channel, run that channel's current Setup and select the same Asheron's
Call game files. Each channel has its own Start menu shortcut, settings and updates. Setup's first
page also chooses the install folder, and moves an install to another drive.

## Developers

- [docs/setup.md](docs/setup.md) provisions a machine (`setup.bat`; `setup.bat --check`
  says what is missing). The Unreal engine fork is Epic-gated:
  [ue/README.md](ue/README.md) explains the access it needs.
- [docs/running.md](docs/running.md) gets a character in-world from the editor.
- [docs/architecture.md](docs/architecture.md) explains how the pieces fit.

| Path | What |
|---|---|
| `ue/` | The UE5 project (`Mattekar.uproject`); the `AcBridge` plugin carries the native core (`AcClientCore`), its Unreal adapters and the presentation domains |
| `datpipe/` | Clean-room DAT reader and exporter (meshes, textures, terrain, animation) |
| `wizard/` | The player setup app |
| `bridge/` | The `MattekarHost.exe` launcher and `Mattekar.exe` front door; the x86 retail bridge DLL and injector |
| `shared/` | The retail bridge's shared-memory contract (`ac_bridge_protocol.h`) |
| `stack/`, `mcp/` | Live-stack Python library and the debug MCP server |
| `tools/` | Setup, build, content and packaging tools; `tools/harness/` holds the offline tests |
| `re/` | Reverse-engineering notes for the retail client and the wire protocol |
| `tests/`, `docs/` | Fixtures and contract data; guides and ADRs |

## Contributing

Pull requests are welcome. This repository is a published mirror: a maintainer applies
an accepted PR to the development repository, and it comes back here in the next sync
commit, which credits you with a `Co-authored-by:` line. The PR is then closed with a
pointer to that commit.

This repository's CI (`python tools/public_ci.py`, Linux only) runs the portable checks:
the ASCII and vendored-binary gates, the Python suites, and the fixture replays. It does
not build the Win32 bridge, the UE editor or setup, because those need MSVC, the engine
fork and retail game data. The maintainer runs them when the PR is applied. Please run
`python tools/public_ci.py` before opening a PR. Code and docs are ASCII only.

## Thanks

With thanks to the [ACEmulator (ACE)](https://github.com/ACEmulator/ACE) project and its
contributors. Their server emulator keeps Asheron's Call alive, and without it Mattekar
would not be possible. Thanks also to the GDLE project, another community server that
keeps the game running.

## Legal / preservation

See [NOTICE.md](NOTICE.md). This is a fan preservation project targeting dead
retail servers via community emulators. It ships no Turbine/WB assets or
binaries.
