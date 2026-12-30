# wizard/ -- the setup wizard (ADR 0004 Setup app, ADR 0047)

The player's installer: a C#/WPF app that installs Mattekar per user under
`%LocalAppData%\Mattekar` from a signed release channel (ADR 0047) and builds its content from
the player's own Asheron's Call DATs. The flow is **Welcome (Typical/Custom) -> [Custom only:
locate the AC install] -> install (download, content, world map) -> done**.

**Typical vs Custom:** Typical (Welcome's Install button, the one-click path) uses the retail
default `C:\Turbine\Asheron's Call`; if it is absent it falls through to the Custom picker with
an explanation. Custom is Welcome's "Use a different game folder, or the beta channel" link.
The install location is not a choice: every install is the ADR 0047 root. Install, on either
page, stays disabled until the player ticks "I agree to the terms" (`TERMS.md`, ADR 0004);
the sidebar's "Terms and licences" shows them with the licences of what setup carries. The
launch-time update does not ask again.
Custom also picks the release channel: Stable (the default) or Beta. It starts on the channel
the install is already on. Choosing stable while a newer beta build is installed changes only
the channel; the next launch offers Switch to stable <version> / Keep <installed>.

Before an install starts, setup checks the computer (`SystemCheck.cs`, #8128): the graphics card
against the game's own floor (DirectX 12 feature level 12_0, Shader Model 6.6, wave operations,
typed 64-bit atomics, binding tier 2; the game checks the same numbers before its RHI starts, and
`tools/harness/test_gpu_requirements_mirror.py` keeps them equal), the driver, memory, free disk and
Windows. The DirectX 12 probe runs in a child (`MattekarSetup.exe --system-check-probe`), so a driver
that crashes or hangs cannot take setup with it. A shortfall shows found vs needed and what to do,
with Install anyway; a check that cannot run is noted in the run log and setup goes on. A root whose
check passed, or whose player installed anyway, records it in `system-check.json` and is not asked
again until `GpuRequirements.Revision` changes.

What an install does, in order:

1. Fetch the channel (`<base>/channels/stable.json`, named by `--channel` or built into the
   setup players download) and verify its ECDSA P-256 signature
   against the release key compiled into setup (`PlayerRelease.ProductionPublicKey`), then
   `release.json` against the signed SHA-256, then every path against the Windows path rule.
   A rehearsal release is accepted only from loopback.
2. Download every object into `versions\<version>\`, checking each file's size and SHA-256
   before it takes its final name. Files already in place with the right hash are kept, so
   an interrupted install resumes. Sixty-four objects are in flight over pooled keep-alive
   HTTP/1.1 connections (TLS 1.2; `CreateHttpClient` says why): at most eight large ones (1
   MiB and up, largest first), which fill the link, while the thousands of small ones, whose
   cost is the round trip, share it. A failed transfer is tried three times; one of 16 MiB
   and up (stored) resumes with an HTTP Range request from what arrived, and is verified
   whole once complete. Every 10 s the run log notes objects, bytes and the
   rate (MB/s and Mbit/s), and each retried transfer; the completion line gives the whole
   pass's time and rate.
3. Run that version's content processor in place (`--in-place --cache <root>\cache`): the
   DAT export and its cache are shared by all versions. On the version already installed, a
   running game holds that content: the processor stops before it changes anything and names
   the lock (`[ACPACK] install_in_use`). Setup waits up to 60 s for a game with no window (one
   that is still exiting) and runs the processor again; it tells the player at once to close a
   game that has a window (`RunningGame`, #9473). After the 60 s the player can wait again or
   force the close, which ends only a process that runs this version's
   `Mattekar-Win64-Shipping.exe`, holds the lock and has no window. The game hides its window
   before its last saves, so a forced close can lose the last moments of seen places and dungeon
   exploration, the last recalled chat line or an unsaved layout move.
4. Stage and activate the release's world map inside `versions\<version>\game\map\`.
5. Place the `Mattekar.exe` front door at the root, then write `current.json` -- the commit
   point, last, so a failed or cancelled run leaves any earlier install untouched.
6. Write the Apps & Features entry (its uninstaller is this version's setup) and the per-user
   Start-menu shortcuts (the front door, no arguments; an install in another folder takes them
   only when no other install of the channel has them, ADR 0047), then retire version folders that are neither
   current nor previous and not in use. (The channel is recorded in `update.json` before the
   commit.) The uninstaller removes the shortcut only while it still starts this install's
   front door.

When a version is already installed and the channel names a newer one, setup installs it
beside the current version: every file the current version has (listed in its
`versions\<version>.release.json`) is hardlinked instead of downloaded -- and still hashed
against the new release -- the world map is reused when the release names the same one, and
the DAT export comes from the shared cache, so an update costs the changed files plus Local
assembly. Setup never installs a release older than the current one on its own.

The done page says Mattekar is in the Start menu, where it opens its own server list (ADR
0054), and shows `%LocalAppData%\Mattekar\Mattekar.exe`, the path a launcher can still start.

**Your mods** (ADR 0050), linked from the done page and from Welcome when Mattekar is already
installed: the folders in `<root>\Mods\`, each with what the host did with it the last time
Mattekar started (`PlayerMods` reads the current version's `MattekarHost.log`: loaded, or
skipped and why), a button that opens the folder, and "Load mods when Mattekar starts", saved
as `update.json`'s `"mods"` (kept across updates) and obeyed by the host at every launch.

Deliberately THIN: no content logic lives here. The wizard validates the DAT folder for
instant feedback (the processor re-validates authoritatively), renders progress, and writes
the whole run to `<root>\MattekarSetup.log` (the wizard is a WinExe with no console -- that
file is the durable record users share when asking for help). One setup runs per root
(`setup.lock`).

The release signing key's public half is compiled in (`ProductionPublicKey`, created with
`py tools\player_release.py keygen`; the private half is in the maintainer's Credential
Manager). A `--trust-key` is accepted only for a loopback channel (the release rehearsal's
throwaway key).

## Look

The Codex, as in [assets/brand/README.md](../assets/brand/README.md#the-setup-app): `Theme.xaml`
holds the styles, and colours come from the brand palette itself (`CodexTheme.cs` reads the
embedded `assets/brand/codex_palette.json`; XAML writes `{c:Codex hoof}`), so there is no second
copy of it here. The launch-time update prompt and every message are `CodexDialog`s, never the
stock message box. The page's one action is always the button at the bottom right; the run log
stays behind "Show details". Keep version numbers out of IM Fell headings: its old-style 1 and 0
read as I and O.

## Build & run

```
dotnet build wizard -c Release
wizard\bin\Release\net10.0-windows\MattekarSetup.exe
```

The setup players download is `py tools\player_release.py setup-package --out <dir>`: one
self-contained, compressed `MattekarSetup.exe` with its channel URL built in
(`-p:SetupChannelUrl`), published from a clean checkout. A release's own `setup\` is the plain
`dotnet publish` folder the bundle carries (docs/packaging.md).

CLI (all optional; used by the rehearsal, tests and scripted installs):

```
--dat <dir>          pre-fill the AC install / DAT folder
--root <dir>         install root (default: %LocalAppData%\Mattekar-<channel>, or the
                     existing legacy root for its channel). Without Windows long
                     paths (LongPathsEnabled), a root too long for the release's longest path
                     (the Local set excepted) is refused before download, exit 2
--channel <url|stable|beta|test>  a channel URL (<base>/channels/<stable|beta|test>.json; HTTPS, or HTTP
                     on loopback), or just the channel on the usual host. Default: the channel
                     of an explicitly targeted install, else the one built into setup
--trust-key <file>   release public key (SubjectPublicKeyInfo DER or base64); loopback
                     channels only
--map-manifest <p|url> world-map artifact manifest (default: the release's map_manifest)
--map-catalog <p|url> supported-source catalog (default:
                     map-artifact-catalog.json next to the exe, when present)
--map-import <dir>   offline world-map directory containing the manifest and volumes
--auto               headless: install, exit with its code (0 ok / 1 a step failed /
                     2 bad or untrusted input, or refused before download: install root too
                     long, not enough disk space); needs --accept-terms
--accept-terms       agree to the player terms (TERMS.md), as the window's checkbox does
--check-update       the launch-time check the Mattekar.exe front door runs (ADR 0047): offer a
                     newer release on the installed channel and install it if accepted; exits
                     10 when current.json changed,
                     else 0. Offline, slow (3 s),
                     untrusted, skipped or checks-off all exit 0. The root defaults to the one
                     this setup copy lives in (versions\<v>\setup\). MATTEKAR_UPDATE_ANSWER
                     (update / play / skip) answers the prompt without a window.
--uninstall          remove the install (what Apps & Features runs; ADR 0047 "Uninstall"): asks,
                     refuses while Mattekar runs, keeps Saved\, Login\ and MattekarHost.cfg unless the
                     player ticks the box. The root defaults to the installed copy's root or the
                     packaged channel's root.
                     Exits 0 removed, 1 some files left, 2 refused, 3 cancelled; logs to
                     %TEMP%\<entry key>Uninstall.log
--quiet              with --uninstall: no windows; the player's settings are kept
--remove-settings    with --uninstall --quiet: remove Saved\, Login\ and MattekarHost.cfg too
```

Every install that commits `current.json` writes the per-user Apps & Features entry (HKCU
`...\CurrentVersion\Uninstall\Mattekar`) naming that version's setup as the uninstaller, before any
version is retired. `MATTEKAR_UNINSTALL_REGISTRY=<HKCU key path>` writes it under another key
instead: the release rehearsal and scratch installs use it so they never list a program.

## World-map staging and source selection (ADR 0026)

ADR 0026 defines `world-map` as a required artifact. After the base content
pipeline succeeds, setup stages it when `--map-manifest` is supplied or
`map-artifact-manifest.json` exists next to the setup executable. A
`--map-catalog` or adjacent `map-artifact-catalog.json` instead selects exactly
one manifest for the retail DAT source identity. Download and
offline import both use the bounded, resumable map transport and invoke the
deep ACMP validator from `tools/map/map_pack.py` before accepting the staged
pack and identity sidecar. The map validator ships in every release's `tools\`.

Before selecting or accepting any manifest, setup asks the arm's-length
datpipe executable to compute the normalized map source identity directly from
the retail portal/cell records. This writes no map exports and performs no map
cook. Unsupported or ambiguous sources fail with the exact observed/supported
hashes and have no unsafe override.

`--map-import <dir>` selects the offline path. The directory must contain
`map-artifact-manifest.json` and the fixed volume filenames declared by the map
delivery contract; it is not an arbitrary copy source. An explicit
`--map-manifest` may override that manifest. A release's `map_manifest` carries
the accepted compatible map-manifest URL, and setup applies it after the release is
downloaded. Missing map configuration is an installation error rather than a
silent map-less success. The explicit catalog, manifest, and offline-import paths
remain available for development, future sources, and disconnected installs.

All of this happens inside the version's `game\` folder (ADR 0047), so
`current.json` selects a runtime and its compatible map in one commit.
Staging writes content-addressed paths; activation then revalidates and activates
the complete fixed `map/active` directory through a bounded recovery journal.
It retains a compatible `map/last-known-good` pair, restores the prior pair if
map or base activation fails, and repairs a manually removed active pair through
the same download/offline path.

## Tests

`wizard\tests` is a console test runner (build it Release, run its exe):

```
dotnet build wizard\tests -c Release
wizard\tests\bin\Release\net10.0-windows\MapArtifactDownloaderTests.exe
```

The channel tests verify `wizard\tests\fixtures\player-release`, a small release published and
signed by `tools/player_release.py` (regenerate with
`py -m tools.harness.make_setup_release_fixture`; `test_player_release.py` checks it still
verifies in Python), so the C# verifier is pinned to the reference writer's bytes. Gzip
objects, tampering, resume and the front door use releases built in the test.
`wizard/test/rendition/cookless_content_pack_v1.py` is a stub processor that emits the real
marker sequence (or fails via `AC_STUB_FAIL=1` / `AC_STUB_BADINPUT=1`).

The same exe draws every setup page and dialog to PNG, offscreen and with no window shown, for
reviewing the look: `MapArtifactDownloaderTests.exe render-screens <dir>`. The suite lays the
same screens out, so a palette colour or style the windows name that is missing fails a test.

The full install is `py tools\release_rehearsal.py` (docs/packaging.md), which serves a
release on loopback and runs a standalone `MattekarSetup.exe --auto --accept-terms` against it.

## Gotchas

- **Auto mode requires `ShutdownMode.OnExplicitShutdown`** (set in `App.xaml.cs`):
  with no window, WPF's default OnLastWindowClose exits the instant startup returns,
  orphaning the spawned processor.
- **PowerShell does not wait for a WinExe** and cannot capture its stdout -- use
  `Start-Process -Wait -PassThru` (or wait on the process object) for the exit code,
  and read `MattekarSetup.log` for output.
- Cancel kills the whole processor tree via `taskkill /T` (Process.Kill(true) misses
  grandchildren spawned through cmd/bat shims). The tree never contains the original
  `acclient.exe`.
- Files a release installs are never written after install (ADR 0047): the processor's
  in-place mode fails rather than change one, and generated state (the Local set, the map)
  lives beside them.

## Deferred

- Localized clients: the pipeline requires `client_local_English.dat`, and the wizard
  explains that requirement when validation fails. A folder added for a server may lack it and
  `client_highres.dat`: Setup copies the missing ones from the player's normal game folder and
  never replaces the server's own (`DatCompanions.cs`).
