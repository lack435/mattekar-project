# Packaging a distributable build (ADR 0004)

Building the authored Shipping Base, the zero-container user Local set, and the player
bundle. The import tools in [asset-pipeline.md](asset-pipeline.md) serve
developer-authored Base/Restored/Remastered work, not player DAT-derived Classic content.
Releases currently ship without Authenticode signing (ADR 0004); the release channel
itself is signed (below).

## Terms and third-party notices

Every bundle carries `LICENSE`, the player terms (`TERMS.md`, which setup asks players to
agree to) and `THIRD-PARTY-NOTICES.md`, with each third-party licence under `licenses/`.
`make_product_bundle.py` writes them from `licenses/components.json` through
`tools/third_party_notices.py`, after asking UnrealBuildTool which third-party engine
modules the Shipping game links. It stops, naming what is missing, when the bundle ships
a DLL, EXE or PYD, a datpipe NuGet package or an engine module the manifest does not
claim, or a claimed component whose licence file is missing. The fix is always the
manifest: add the component with its licence (a licence text that ships with nothing we
can copy goes under `licenses/third_party/`).

## Crash reports

A crash opens Epic's Crash Reporter Client, which sends a report to the project's Sentry
only when the player chooses "Send and Close"; "Close Without Sending" sends nothing.
Only the Shipping release build stages it (`-crashreporter` in the release runbook's step 3
and in `release_rehearsal.py`), and `ue/Config/DefaultEngine.ini` `[CrashReportClient]`
names the endpoint. That section rides into every crash folder and overrides the engine's
staged CRC config, so the engine fork is untouched. Because this engine is not a licensee
build, the Crash Reporter sends a no-dialog report (an ensure, a hang, an `-unattended` or
`-nullrhi` session) without asking. The game module (`ue/Source/Mattekar/Mattekar.cpp`)
therefore empties the endpoint in the session's crash config unless the build is Shipping
and the session can show the dialog, and `ue/Config/Windows/WindowsEditor.ini` empties it
for editor and `-game` runs from the first frame. Those reports stay in `Saved/Crashes`.
Ensures and other non-crash errors never reach Sentry. Each release's PDBs are archived
and uploaded to Sentry before it is published (`tools/release_symbols.py`, the release
runbook's step 5), so its reports symbolize there.

A player install runs no `acclient.exe` (player builds are native only, #6607), so the
host's prompt to send a legacy-client minidump (`bridge/tools/crash_report.cpp`), which only a
player install offers, has nothing to report. Reports carry the release: the host passes `-MattekarRelease=<version> -MattekarChannel=<channel>`
(its version folder and `current.json`'s channel) to the game, which sets Sentry's `__sentry`
crash-context entry. So reports read release `mattekar@<version>`, environment `<channel>`,
and a `process` tag of `game`.

MattekarHost and the front door report their own crashes a launch later
(`bridge/tools/crash_dump.cpp`). In a player install each arms a crash filter that writes a
`MiniDumpNormal` dump to `%USERPROFILE%\.mattekar\logs` and blanks the password in the file
before anything else can read it. It writes nothing when the password cannot be blanked
safely. On the next launch the front door asks once whether to send those dumps, tagged
`process=mattekarhost` or `frontdoor`, and deletes them whatever the answer. Setup and
datpipe report nothing: they run rarely, mostly during install, and show their own errors.

## Player feedback

Players send feedback and bug reports from the game, with no account anywhere (#7423).
`UMattekarFeedbackSubsystem` posts one Sentry envelope per report to the project's User
Feedback: the player's message, a kind tag (`feedback` or `bug`), release and environment as
crash reports carry them, build, backend, view, quality, resolution, GPU, Windows version, and
the player's landblock and cell. Either kind carries a redacted excerpt of the game log (the last
400 lines, at most 64 KB) and, when one could be taken, a screenshot (JPEG, at most
1 MB), unless the player unticks them.
With the log goes `decal-host.txt` when the native Decal plugin host ran this login: its
summarized lines (below) from the whole login, not just the log's tail, since a plugin fails at
login and the tail is the last minutes (#7498). It keeps the first 150 and last 100 lines and
says how many between them it left out.
With the log also goes `decal-host.dmp.gz` when the plugin host crashed within the last day
(#8961): the host writes a minidump (stacks, the memory they point at, thread and module lists;
`tools/decal_plugin_host/CrashDump.cpp`) to `Saved/DecalHostDumps` when it dies of an unhandled
native exception, keeps the newest three, and logs a `Decal plugin host crashed: exception
0x... at module+0x...; crash dump DecalHost-....dmp` line, which `decal-host.txt` keeps. The
report sends the newest one gzipped, and leaves it out (tag `decal_dump=too_large`) when it would
push the report past its 2 MB limit; `decal_dump=attached` says it went. Open it with
`gunzip` and then WinDbg or Visual Studio against the release's host binaries.
With the log also goes `operation-history.txt` (#8679): the last 200 player operations and
answers this run (`FAcOperationHistory`), each with its UTC time, oldest first, as the log's tail
loses them within minutes of play. It holds the native session's sent raises, trains, casts,
uses, container closes and stance changes, the server's `WeenieError`, `UseDone`,
`ViewContents` and `CloseContainer` codes, and each character sheet state change (a raise's
result, a pause and its end). It names only ids, codes and the game's own words; chat, movement
and attacks are left out. The same lines are in the log as `LogAcOperations`.
It also holds game-thread stalls (#8694): when no frame ends for `ac.StallWatchdog.Seconds`
(5 s; 0 turns it off), a watchdog thread logs the game and render threads' callstacks once as
`module+offset` lines (symbolize them against the release's PDBs), records whether Windows had it
in a move/resize or menu modal loop (`WM_ENTERSIZEMOVE`/`WM_EXITSIZEMOVE`,
`WM_ENTERMENULOOP`/`WM_EXITMENULOOP` and `GetGUIThreadInfo`), captures pre-stall and post-stall
game/render/RHI/GPU/swap frame timings and render-thread frame lag, and records the stall and its
final length here. Map loads, a debugger and a whole-process suspend do not count. Nothing is sent
on its own: it reaches Sentry only in a report the player sends.
With the log also goes `stall-diagnostics.txt` when any stall or window/focus/modal event was
recorded this run: the full game and render thread stacks of up to the last 8 stalls, their
pre/post timings, and the UTC-timestamped window activation, focus and modal-loop timeline (up to
64 events).
Tags that come whatever the player attaches: `screenshot` and `log` (`attached`, `declined`, or
for the screenshot `unavailable` when none could be taken), `stall.detected` (`yes` or `no`; when
a stall occurred, `stall.count` (`1`, `2-3`, `4+`), `stall.duration` (`<5s`, `5-15s`, `15-30s`,
`30s+`), `stall.cause` (`modal_move_size`, `modal_menu`, `render_thread`, `render_or_gpu`,
`game_thread`), `stall.blocked_thread` (`game` or `render`), `stall.gpu_spike` (`yes` or `no`),
and `stall.top_module` (clean module filename without offsets); when a Win32 modal loop lasted at
least 1 s, `stall.modal_loop` and `stall.modal_duration`), `decal` (`off`, `not_installed`,
`host_missing`, `manual`, `running`, `not_running` when the host ran this login and stopped,
`not_started` when none started this login, or `on` on retail), `decal_failed` (the
Decal plugins and services the native plugin host said failed to start), `decal_exit` (how the
host last ended: `running`, `stopping`, `stopped` when the game ended it, its exit code such as
`0xE0434352` for a .NET crash, or `unknown`; absent when no host ran), `contact` (`yes`
or `no`), and under Proton or Wine (which report themselves as Windows 10) `wine` (the Wine
version). The player may give a way to reach them (an e-mail address, a Discord or Reddit name,
at most 100 characters): an address goes in the feedback's `contact_email`, anything else in its
`name`, and a sent one is kept in `[Mattekar.FeedbackHistory]` `Contact` for the next report.
The request runs on the HTTP module's own thread; the log is read and redacted off the game
thread.

**The key.** `ue/Config/DefaultEngine.ini` `[Mattekar.Feedback]` `Dsn` is the public DSN of a
Sentry client key used for feedback only; while it is empty the game hides the feature. It is
set. The Sentry setup in the `mattekar` project, for a new or rotated key:

1. Settings > Client Keys: a key named `feedback`, its DSN in `Dsn`. A key of its own can be
   revoked without touching crash reports. The plan allows no per-key rate limit.
2. Settings > Security & Privacy: turn on **Prevent Storing of IP Addresses** and keep **Data
   Scrubber** on. The envelope names no user, but Sentry would otherwise keep the sender's
   address.
3. Check the organization's event retention, which the privacy note below states.

Only Shipping reads `Dsn`, and not in an unattended session. A developer build sends only to
`ac.Feedback.DevDsn`, and only to a capture on the same machine (127.0.0.1 or localhost), so
editor and agent runs never reach the project. To check a change, run a local capture (any HTTP server that saves the POST body) and in PIE:

```ue-console
ac.Feedback.DevDsn http://key@127.0.0.1:8765/1
ac.Feedback.ResetLimits
ac.Feedback.Send bug The bank door does not open
```

`AcFeedbackTests.cpp` reads an envelope back the way Sentry does.

**When a report cannot be sent (#7489).** A report Sentry never answered (a blocked host, a
refused certificate, a timeout), refused or too large stays in memory until the next send or
the window closes. The window then offers **Save report**, which writes `report.txt`,
`screenshot.jpg` and `mattekar-log.txt` (whichever the player attached) to
`Saved/Feedback/<date_time>/` (`%LOCALAPPDATA%\Mattekar\Saved` in a release), copies
`report.txt`'s text and opens the folder; and **Post on GitHub**, which saves the same way,
then opens `[Mattekar.Feedback]` `IssueUrl` (the public repository's new-issue page) with a
title and body filled in: the message (cut to keep the link under 7000 characters), the version,
Windows, graphics card and tags. The issue never carries the contact or the attachments; the
button is hidden while `IssueUrl` is empty. When Sentry could not be reached, the window names
the usual culprits: an ad blocker, a network filter such as Pi-hole, a firewall, or antivirus
web protection. The game's TLS uses the engine's own CA bundle, not the Windows certificate
store, so an antivirus that re-signs HTTPS breaks it even where a browser works. The log then
has `Feedback: the report was not accepted (HTTP 0, <reason> after <seconds> s)`, with
libcurl's own error in the `LogHttp` warning just before it.

**Where players find it.** In the world, the System Menu's **Send Feedback** and the chat
commands `/feedback` and `/bug` (the rest of the line goes into the message) open the feedback
window (`UAcFeedbackWidget`). Without a key, or before the player is in the world, the menu
shows no button and the commands answer in chat that feedback is not available. The window
takes a screenshot of the game as it was when it opened (the System Menu closes first) and
previews it while it is ticked. Either kind starts with the log excerpt ticked, and
the screenshot when one could be taken (#10299); the player may untick either, a switch between Feedback and Bug Report leaves
the boxes as they are, and the next report starts from the same defaults again (nothing is
remembered). A bug report going without the
screenshot (when one was taken) or the log warns, in the warning tone, that it may not be
fixable without them. In a developer build,
`ac.Feedback.Open [bug|feedback] [message]` opens it as the menu does (`close` closes it).

**Redaction.** The log excerpt drops whole lines that could carry a credential, a chat line or
a console command (the command line; lines naming a password, token or credential; character
creation; `Cmd:` lines and `ac.Native.Say`'s own lines, which carry what the player said). Of
the Decal plugin host's lines (`LogAcDecalHost`), whose pipe also carries whatever its plugins
print, it passes nothing through: each kept line is rebuilt from only what a report uses, and
anything else is dropped (`FRedactor::SummarizeDecalHostLine`). That is a plugin or service
that failed to start (its name, CLSID, HRESULT, the exception's type and, for an assembly that
would not load, its name and version), an inner or host exception's type, a plugin's start by
name, and the host's fixed status lines with the numbers after them. Exception messages, stack
traces, paths and a plugin's own output are never collected: a report needs to know what failed,
not to filter whatever a plugin wrote. The `decal_failed` tag's names are redacted as below.
In the rest it
replaces the saved accounts' user names and aliases, the saved servers' hosts, the account's
character names, the Windows user and computer names and the profile folders, any other
`C:\Users\<name>` path, e-mail addresses and IPv4 and IPv6 addresses. The player's own message
is sent as written. A new log line must still not print chat text or an account value
(`docs/crash-triage.md` "Privacy").

**Limits.** A message is 10 to 2000 characters. One report a minute and 25 a day (the day
turns over at the player's local midnight), kept in `GameUserSettings.ini`
`[Mattekar.FeedbackHistory]`; a report Sentry refused counts. The key is public and has no rate
limit of its own, so these and the Sentry plan's quota and spike protection are the caps.

**Privacy note** (the dialog shows it):

> Your report goes to the Mattekar developers through Sentry, the service that also receives
> crash reports. It includes your message, your game version and basic settings (graphics
> card, resolution, quality), whether you load Decal and which Decal plugins failed to load,
> and where you were in the game world. With the boxes ticked (they start ticked, the
> screenshot's only when one could be taken, and you can untick either), it also includes a
> screenshot of the game as it was when you opened this window and a short excerpt of the game's
> log. Before anything is sent, the excerpt has your account name, character names, password, IP
> addresses, server addresses, your Windows user name and chat removed. If Mattekar's Decal
> plugin host crashed in the last day, the log comes with a crash dump of that program: a
> copy of part of its memory, which is not filtered and may hold names or chat it was
> handling. If you say how to reach
> you, that is sent too, and kept on this computer for your next report. Reports are kept for
> up to 90 days. Nothing is sent unless you press Send.

## Release rehearsal

Before a release -- or to learn what a release costs right now -- run the whole thing
locally:

```
py tools\release_rehearsal.py
```

Phases, in order: `base-catalog`, `cook`, `stage`, `bundle`, `publish`, `install`,
`gate`, `rerun`, `update`, `channels` (the default last phase), then the optional
`launch` and `frontdoor`. `--from`/`--to` run part of it against an earlier `--out`.
Resuming is safe into an `--out` whose later phases already ran: `update`, `channels` and
`frontdoor` each record where they started (`<out>\state-before-<phase>.json`: `current.json`,
`update.json`, the entries under `versions\` and the hosted channel pointers) and put that
back first -- removing only version folders under the rehearsal's own `versions\`, never a
name it did not make. When that start is gone (update and channels retire the version they
began from) the install as it is must meet the phase's needs (on stable; for channels, stable
serving the installed version), else the run refuses before any phase runs and names the
`--from` to use. `install` refuses to continue when it cannot clear the old root (a process
such as a crashed game's `CrashReportClient.exe` still holds it) instead of leaving a stray
version behind.
`<out>/report.md` and `report.json` hold the phase table (wall time, peak memory rise),
bundle and release sizes, download and processor timings, and on-disk sizes (a file with
several hard links counts once). The `install` phase fails when the first-install processor
takes over 5 minutes, naming its slowest steps (ADR 0055).

**Re-cutting a candidate after a small change** (#7454): `--recut-from <earlier rehearsal>`
(a folder name under `dist\rehearsal\`) into a new `--out`. The Shipping build, stage, bundle,
publish, install, gate and launch phases run as always. `publish` first hardlinks the earlier
candidate's published objects into the new `hosted\`, so it stages only the objects the change
made new. `rerun`, `update` and `channels` exercise setup, the processor and the release
   format: each records an input key in the report (the git trees and shipped bytes of setup and
   datpipe; the bundle's processor tools and Python; the rehearsal's own modules and runtime;
   the DAT/overlay and world map bytes), and a re-cut takes
the earlier candidate's result when the key matches and the phase passed there. `frontdoor`
plays the game, whose build has inputs outside git, so like `launch` it always runs. The log and
`report.md` say which phases were reused and from which candidate (through a chain of re-cuts,
the one that ran it), and why each other keyed phase ran. A code- or ini-only change thus costs
the Shipping build, the publish of what changed, the install, the launch smoke and `frontdoor`.
   For a release's first candidate, `--reuse-scenarios-from <earlier rehearsal>` offers the same
   keyed scenario reuse independently of `--reuse-objects-from`. An earlier report without the
   current input key or a passing result causes that scenario to run fresh.

- **publish** publishes the bundle as an ADR 0047 player release into
  `<out>\hosted\player`: content-addressed objects, `release.json` and a signed `stable`
  channel, with the world map the release names staged beside it. It signs with a
  throwaway key (`<out>\release-signing-key.rehearsal.pem`) and verifies over loopback
  the way setup will: channel signature, release SHA-256, every object.
- **install** serves that release on loopback and installs it like a player: a
  standalone `MattekarSetup.exe --auto --accept-terms` installs the stable channel into
  an empty root outside the checkout (`<player-root>\Mattekar`, standing in for
   `%LocalAppData%\Mattekar-stable`), trusting the throwaway key through the loopback-only
  `--trust-key`. Its Apps & Features entry goes under
  `HKCU\Software\Mattekar\ReleaseRehearsal\Uninstall` (the rehearsal sets
  `MATTEKAR_UNINSTALL_REGISTRY` for every setup it starts), never the player's real list. **gate** runs the release gate on the installed version's `game\`;
  **rerun** runs setup again on the same root (every file re-verified, the DAT export
  from the cache).
- **update** publishes the same bundle twice more as newer releases and updates to
  each: it fails unless every file is hardlinked from the installed version,
  `current.json` records the previous version, and each update retires the version it
  replaced, so only the newest is left.
- **channels** adds an independent beta install beside stable, then applies the
   beta update promoted locally from test. The check compares stable's install state
   before and after both operations.
- **launch** (only when named; needs the ACE server and a vault login profile,
  `--profile` / `--character`) is the packaged render check. It starts the installed game
  through the root's `Mattekar.exe` front door, which starts the version's
  `MattekarHost.exe`; once the bridge connects the run records the host and requires that
  name. The login resolves in-process (complete
  `AC_*` environment first, else the vault); the password goes on the front door's
  command line as any player launch does, is never logged, and is masked in the report.
  It requests one rendition for all eight families (`--rendition`, default `Remastered`;
  `keep` leaves the profile alone) through the settings journal, restoring the player's
  profile afterwards. It never takes focus or draws over another window, so the machine
  stays usable while it runs: the game stays in the background and is captured with
  `PrintWindow`. `--focus` brings it to the front at the start and before each capture
  (DLSS frame generation interpolates only a foreground window) and lets a black
  `PrintWindow` fall back to a topmost screen grab; only then does frame generation
  requested but never engaged fail the run. It enters the world, turns on
  `@neversaydie` for the walk (the dungeon spots kill a mortal character; it is persisted,
  so `@neversaydie off` follows however the walk ends), and teleports to Holtburg, Town
  Network, Yaraq, the volcanic caldera, the Training Academy, the reviewed wide Olthoi
  room (cell `0x8C0401A1`), the tomb gallery and the Earth tunnel spots. Before each capture it waits for the game's `[teleport] control gate
  released` (or `reveal complete`) after the hold into that landblock, since the game can
  draw portal space for 15 s after the client arrives. It captures with `PrintWindow`
   into `<out>/launch/` (Shipping has no console), closes with `WM_CLOSE`, and reads
   `<install>\Saved\Logs\Mattekar.log`. The temporary rendition profile and crash report scan
   use the same install's `Saved` folder. It fails on: a launch that stopped
  early, including a host not running as `MattekarHost.exe`; with `--focus`, frame generation requested but never
  engaged by Streamline; `@neversaydie` or `@neversaydie off` not taken by the game's command endpoint (it
  confirms the line was taken, not ACE's answer, which only chat shows); a spot the character
  left (a hold into another landblock, as a death's trip to the lifestone) before its capture,
  which is how a flag that did not hold shows; at the
  Olthoi spot, no `OlthoiWideRoom: generated block 8C04` line or no `block 8C04 ready` line
  (every owner built) in the session's log by the capture (the rooms are generated at run time,
  once per block and session, ADR 0055; a reveal the hold's 25 s budget forced before the block
  was ready passes only if it was ready by the capture); any `OlthoiWideRoom` line that leaves a room native (`unavailable`,
  `geometry failed`, `not packed`, no recipe payload); a spot still in
  portal space; a player profile it could not restore; a native client dialog (the
  report records its title and text); a new `Saved\Crashes\UECC-*` folder; a blank
  capture or a teleport that missed its landblock (a teleport whose arrival times out is
  re-sent once first, since the server sometimes ignores one; the report marks a re-send);
  any missing package; a game that never logged `Enhanced Input bound from action catalog`, or
  logged that it had no Enhanced Input (`input write-back disabled`, no valid `PlayerInput`): it
  runs, but nothing in the world takes input; an `Original View entities unavailable` line;
  anything left running (teardown closes a crashed game's crash reporter with `WM_CLOSE`; one still up
  counts). With `--focus` it also smokes the primary player paths with real keys at Holtburg
  (#7371; keys reach the game only in front, so without `--focus` the report says they were not
  checked): W must log a new `Native player cell`, a select-closest key a nonzero `Native
  selection`, F7 an Original View entry that is ready with `entity_draws` above zero and
  `entity_faults=0` (captured as `original-view.png`) and F7 again `The player's keys are live
  again`, and, after the walk, Shift+Esc `Native character list: ... logoff confirmed=yes`. Code:
  `tools/rehearsal_launch.py`, `tools/rehearsal_player_paths.py`.
- **frontdoor** (only when named; same prerequisites) publishes a newer release and
  launches through the front door five times, with `MATTEKAR_UPDATE_ANSWER` answering
  the prompt. Four quick runs stop at character select and must play the installed
  version: server offline, `-noupdate`, "Play current", and after an update killed
  part-way (it ends that setup's process tree once its content processor starts, never
  the client). A full run then updates, resumes what the killed update left, and plays
  the new version. That run also probes multiboxing: while the game runs it opens
  `Rendition\install.lock` and `Rendition\Local\install.lock` the runtime's way and joins
  the Local lock's shared lease (both must succeed), and opens the Base lock as an
  installer would (must be refused). Before that run it writes a `MattekarHost.cfg` at the
  install root with one harmless setting whose effect the host logs; the new version's
  `MattekarHost.log` must name that file as read and show the effect. The report lists each
  run's config lines from `MattekarHost.log`. Last it moves the install (`--move-to`, into
  `moved` beside it), plays it once from there and closes it: the old copy must be gone within
  two and a half minutes and `move.log` must say so (#10464; `tools/rehearsal_move.py`). The
  install the phase started from is then gone, so run it again with `--from install`.

A rehearsal bundle is built from whatever clean commit is checked out:
`make_product_bundle.py --rehearsal` skips the public source proof and
marks the inventory, and `player_release.py` publishes it only to a local folder (never
R2). The world map comes from the nightly's `engine/map/active` on loopback unless
`--public-map` is given.

Installer lesson: on the system drive the first read of a freshly written file waits on
the antivirus scan (milliseconds per file), so installer code that touches many new
files overlaps those reads on a thread pool (`tools/rendition/tier_files_v1.py`) or
avoids re-reading them.

## Publishing a release

A real release uses the same tool, uploads to the release host and signs with the key in
the Credential Manager. The release host is `https://download.mattekar.ac`, an R2 bucket behind its
custom domain; the tools default to it, and players' channels are
`https://download.mattekar.ac/player/channels/<stable|beta|test>.json`. The apex `mattekar.ac` is
the project website, never a release host. The maintainer's ordered
procedure, from candidate commit to announcement (with roll-forward and emergency stop), is
`docs/release-runbook.md`, kept with the private publishing tools.

- `py tools\player_release.py keygen` created that key; its public key is compiled into
  setup and `player_release.py`. `--force` would replace it and make every installed
  setup reject new releases.
- `py tools\player_release.py publish --bundle <bundle> --channel beta` publishes under the
  bucket's `player/` prefix (`R2_ACCOUNT_ID` or `--r2-account-id` names the account; it is
  never committed). The release names the approved world map as published at the release
  host unless `--map-manifest` says otherwise. `--r2-prefix trial/player` publishes a
  trial no player's setup points at.
- `py tools\player_release.py promote --from beta --to stable` points stable at beta's
  release without publishing a second copy.
- `py tools\player_release.py verify --channel stable` checks what is hosted against the
  production key (or `--public-key`; `--base-url` for another host).
- `py tools\player_release.py setup-package --out <dir> --channel beta` makes the one
  self-contained `MattekarSetup.exe` players download, with the channel URL built in
  (`-p:SetupChannelUrl`; the wizard source names no host). It is built from a clean
  checkout and installs whatever the channel names, so it needs no rebuild per release;
  `--channel-url <url>` points it elsewhere. A release's own `setup\` stays an unpacked
  folder: it runs at every launch, and updates reuse its unchanged files.
- `py tools\player_release.py publish-setup --setup beta=<exe> --site <dir>` hosts that
  exe at `download/<channel>/MattekarSetup.exe` with its SHA-256 beside it, then
  `download/<channel>/latest.json` (`{channel, version, sha256, size, url}`; the version is
  the one the hosted channel names unless `--version <channel>=<v>`). It replaces the hosted
  download in place: the website's download page links the fixed
  `download/<channel>/MattekarSetup.exe` and shows no version, so it needs no rebuild; the
  human page (SmartScreen click-through, requirements) is the website's. It reads the channel built into each exe and refuses one
  that does not match the host's channel for that name; `--dry-run` stages the files and
  prints the upload commands (it needs no account id; without one the commands show a
  placeholder endpoint).
- `py tools\player_release.py check-source --channel beta` fetches the release's
  source commit (`SOURCE.txt`) with git as a stranger runs it --
  no git config, credential helper or prompt -- the check before a release is announced.

`player_release.py` publishes missing objects first, then `release.json`, then the signed
channel pointer, so a client never sees a pointer to a release whose bytes are not all
there; nothing hosted is replaced except the pointer. Content-addressed and versioned keys
are uploaded `Cache-Control: public, max-age=31536000, immutable`; the keys rewritten in
place (channel pointers, the setup download and its `latest.json`) are `no-cache`, so a new release or
an emergency stop is seen at once.

## Build and cook the Base

Before a release cook, publish the authored catalog and its exact UFS sidecars:

```
py -m tools.rendition.build_p2_base
```

This rebuilds `Content/Mattekar/Rendition/Base` and copies only the supported authored
sidecars into `Content/Mattekar/Rendition/Authored`, the directory staged as UFS. The Base
carries project-authored providers only. DAT-derived Restored providers are Local content
the player's installer generates (ADR 0033 section 3): the Restored World Art terrain array
is `runtime-terrain-array-restored.acta` from datpipe `export-runtime-terrain-array-restored`,
and Restored Environment builds its biome species from the Setups in the Local bound-mesh
corpus, named by the set's `biome_species_bindings.json`. The Base only carries the
`LOCAL_ONLY` authority rows that admit their Local records. Restored spell/item icons and
the three representative additive particles come from datpipe
`export-runtime-restored-textures`: `runtime-restored-textures.accontent` plus its three
`runtime-restored-*.json` catalog manifests. The archive uses particle Gfx DIDs at variant 0,
spell icon DIDs at variant 1, and item icon DIDs at variant 2. Chrome and source icons at
least 256 pixels retain Classic art. The Restored spell icon is restored from the
NonReversed-filled icon (below) and serves Reversed spells too, which draw a red rim round it
at run time (#7821).

The Classic spell art is `runtime-spell-icons.accontent` from datpipe
`export-runtime-spell-icons`, keyed by texture DID. Retail paints every exact opaque-white
icon pixel with a fill texture (DidMapper `0x2500000B` key 2, or key 1 for a Reversed
spell, `Bitfield & 0x10`), and the BC encoding cannot carry exact white, so the fill is
baked: variant 0 is the icon with the NonReversed fill, and variant 1, present only for
icons some Reversed spell uses, has the Reversed fill. The spell chrome is in the same
corpus at variant 0 under its own DID, unmodified: the level bubbles (every non-zero
entry of DidMapper `0x2500000A`) and the corner marks (`0x2500000B` keys 3 and 4).

These Local textures need no editor import; the
Python recipes remain developer references for comparison. Characters and animation use
the Local runtime corpus ([skeletal-import.md](skeletal-import.md)).

One command builds, cooks, stages and paks the game:

```
py tools\run_uat.py BuildCookRun -project="<repo>\ue\Mattekar.uproject" ^
  -platform=Win64 -clientconfig=Shipping -build -cook -stage -pak -skipdeploy ^
  -createreleaseversion=Player -unattended -utf8output
```

A release is always Shipping: `make_product_bundle.py` refuses any other stage.
`-createreleaseversion=Player` keeps the build's release data (`ue/Releases/Player/Windows/`):
the bundle packs its `AssetRegistry.bin` and `Metadata/` (about 28 MB) with a `modkit.json`
naming the engine as `modkit.zip` at the bundle's root, and refuses release data missing or
older than the Shipping target receipt. Publishing uploads it to
`releases/<version>/modkit.zip` beside the release (players never download it): the mod kit
a UI mod's pak is cooked against ([ui-mods.md](ui-mods.md)).
`-clientconfig=Development` gives a development package (the Base package proof below).

`tools/run_uat.py` forwards parsed arguments to the checkout's real `RunUAT.bat` and
forces `UBA_ROOT` and UBT's environment XmlConfig `RootDir` to
`ue/Saved/UnrealBuildAccelerator`. It quotes arguments with spaces but rejects literal
quotes and cmd expansion or control characters (Epic's batch files reparse arguments).
Use it instead of the raw batch file: Windows' default UBA root is a machine-global
folder that may be outside a sandbox.

IoStore comes from `bUseIoStore=True` in `DefaultGame.ini` (the single source of truth;
only `-skipiostore` forces loose paks). Output is `ue/Saved/StagedBuilds/Windows/`: a
runnable `Mattekar.exe` plus the authored Base IoStore containers under
`Mattekar/Content/Paks/` -- boot map, authored materials/UI/maps/providers, engine
content, and code-referenced assets, with zero DAT-derived Classic bytes. The Local set is
absent from the stage; the player's packaged datpipe builds it from their DATs.

Gotchas:

- **UAT cooks with the Development editor** (hardcoded, and the default editor build);
  without it the cook fails on a missing `MattekarEditor.target`. Build `MattekarEditor Win64
  Development` once.
- Runtime-streamed blobs such as `terrain_world.bin` are not cooked. The content builder
  copies their exact bytes into the active immutable Local set and records them in
  `install.json`; runtime resolves them only from that artifact table. Do not place
  fallback copies beside the executable or under loose project content.
- UE 5.8's default IoStore fallback load order is discovery-dependent. Keep
  `FallbackOrdering=AlphabeticalClustered` and `bAlphaSortClusterPackageLists=True` in
  `DefaultGame.ini`, or identical inputs can produce different `.utoc`/`.ucas` bytes.
- **Smoke test without a GPU:** `Mattekar.exe -nullrhi -unattended -stdout -ABSLOG=<log>
  -ExecCmds="ac.LoadAsset <objectpath>, quit"`; grep for `ac.LoadAsset OK` and the
  `LogAcBridge` manifest counts. Headless runs spawn no generated terrain geometry, and
  the engine fork's `fix/headless-mesh-description-build` patch keeps runtime-built static
  meshes from initializing render resources.
- **Packaged collision check without a GPU:** run the staged executable with
  `-nullrhi -unattended -stdout -ABSLOG=<log>
  -AcRuntimeContentArchive=<stage>\Mattekar\Content\AcAssets\runtime-bound-mesh-0x02000001.accontent
  -AcRuntimeContentSourceId=0x02000001 -AcRuntimeContentStaticMesh` and grep for
  `MATTEKAR_RUNTIME_CONTENT_PACKAGE PASS ... collision_readable=1`. `collision_readable=0`
  beside a `LogStaticMesh` "isn't flagged as Allow CPU Access" warning means a runtime
  mesh builder set only the build-params flag, not `UStaticMesh::bAllowCPUAccess`; with no
  warning it usually means the mesh was not outered to a game world, so Chaos never cooked
  its trimesh (`FAcRuntimeStaticMesh::RuntimeMeshOuter` exists for this). Check the
  `LogPhysics` / `LogChaos` lines before concluding. The editor cannot reproduce either:
  it skips the flag check and cooks collision through the DDC.
- **Packaging while a Mattekar editor is open:** `-build` cannot relink editor DLLs the
  editor holds (`LNK1104`), and the cook's `UnrealEditor-Cmd` auto-starts the Model
  Context Protocol server on port 8000 and fails. Close the editor, or add
  `-nocompileeditor` and `-AdditionalCookerOptions=-ModelContextProtocolPort=8002`.
- **Base package proof (Development only):** after `build_p2_base` and the Development
  package, run the staged executable with `-MattekarRenditionBaseProof -windowed
  -ResX=1280 -ResY=720 -unattended`. Success logs `MATTEKAR_RENDITION_BASE_PACKAGE PASS`,
  verifies a cooked async Texture2D load from the Base provider, and writes
  `Mattekar/Saved/Screenshots/Windows/rendition_base_proof.png`.

## Build a user content pack

The setup wizard runs the zero-container cookless processor -- DATs in, mounted content
out, no editor import or cook. It requires the four English-client DATs
(`client_portal.dat`, `client_cell_1.dat`, `client_highres.dat`,
`client_local_English.dat`):

```
py -B tools/rendition/cookless_content_pack_v1.py --dat <repo>\dat --out <game-install-root>
```

It runs validate -> Base placement -> parallel datpipe export -> zero-container Local
assembly and recoverable activation. Base placement happens before export, so a failed
export can leave a diagnosable Base-only install with no active Local set; re-run setup
to complete it. `active.json` is the atomic Local commit point.

An ADR 0047 install runs the processor from the version folder's own toolchain, **in
place**:

```
versions\<v>\python\python.exe versions\<v>\tools\rendition\cookless_content_pack_v1.py ^
  --dat <dats> --in-place --cache %LocalAppData%\Mattekar\cache
```

- **No copy:** `--in-place` processes that version's `game\` where it stands; its `base`
  phase only proves the shipped tiers match the Base that binds them.
- **Nothing the release installed changes:** the bundle ships the Base a player runs from
  (`classic_runtime_policy_v1.scope_runtime_base`). `cookless_install_v1.activate_in_place`
  compares the installed Base's source sidecars with the scoped Base before touching
  anything, then activates Local against the validated installed identity. A mismatched
  Base fails with nothing changed.
- **Shared cache:** `--cache` keeps the DAT-export corpora (`AcAssets\`), export manifests
  (`export-source\`), the export cache (`export-cache-v1.json`), the scoped Base and the
  Local work area (`local-work\`) in one folder every installed version shares, one such folder
  for each DAT source (`dat-sources\<slot>\`). The same names directly in `--cache` are from
  before the slots; the first source that finishes deletes them (#10448).
- **Portable fingerprints:** export steps are fingerprinted with the version folder, its
  Python, the cache and the DAT folder replaced by placeholders, so a second version
  reuses every export step unless the DATs, datpipe or a producer input changed. A Python
  producer's code is the modules its script imports, compared as syntax trees without
  docstrings: a comment edit, or an edit to a module it never imports, reruns nothing (#7427).
- **Identical re-exports keep shared files:** a step that reruns moves each output aside
  (`<name>.export-prior`) and, when the new file is byte-identical, puts the old one back, so
  the installed versions' Local sets keep sharing it with the cache. A failed or interrupted
  step, or one that cannot put back or remove its aside file, leaves it (uncached) for the
  step's next run, which reuses it the same way. The particle maps and `preworld_art.json`,
  rebuilt on every run, likewise keep an unchanged file.

### Zero-container installed-set release gate

After the processor has activated Local:

```
py -B -m tools.rendition.cookless_release_gate_v1 ^
  --game-root <game-install-root>
```

The gate validates the active immutable Local record, every loose artifact's size and
hash, the zero-container contract, and the matching fully bound Base identity. It rejects
recorded Local containers and fixed `pakchunk1` staging files. A runtime construction or
budget failure proceeds to an authored provider or terminal missing-asset presentation,
never a packaged cooked-Classic arm.

### Content-pack gotchas

- **Portal-space retail captures are development references, not bundle inputs.**
  `re/assets/portal-space/` is excluded from the shippable toolchain. The Local archive
  derives Setup `0x02000306` and image DIDs `0x06004D8C` / `0x06003F2A` from the user's
  DATs; Base carries only the UE material and compositor masters. The black portal is the
  bounded missing-Local fallback.
- **Base technical-data tiers (ADR 0004).** Three gitignored directories under
  `ue/Content/Mattekar/Rendition/` ship as Base release artifacts; the nightly authors and
  maintains all three on every dev machine ([setup.md](setup.md)).
  `cookless_install_v1 --stage` mirrors each into a `.<Tier>.staging` sibling and
  `publish_base_identity` binds it through its Base sidecar in one swap; the installer,
  bundle assembler and release gate handle them the same way. No tier directory means
  that data is absent from the build (meshrep: the game generates locally; coverage:
  sparse dressing only; family dressing: none).
  - `MeshRepCache` (`rendition_meshrep_cache.json`, ADR 0041): author once per
    `GMeshRepBuilderVersion` with the `AcBridgeEditor.AcMeshRepPrecompute` commandlet
    (unreal-mcp `run_commandlet`). The stage REFUSES a tier without a
    `meshrep_tier_version.txt` matching the compiled builder version; only a complete
    default (props) run writes the marker, so re-run after a bump or after any smoke run
    into that directory. Terrain is not part of the tier; a `-Classes=terrain` projection
    or a `-MaxItems` smoke run must name an `-Out` outside the shipped directory.
  - `BiomeCoverage` (`rendition_biome_coverage.json`): bake once per ACBC format/recipe
    revision --

    ```
    datpipe --dat <dats> export-biome-production-source --all --out <tmp>
    datpipe --dat <dats> export-biome-scenery-footprints --all --out <tmp>
    py -B tools/biome/compact_coverage_v1.py <tmp>/biome_production_source_v1.acbs ^
        <tmp>/biome_scenery_footprints_v1.acbf ue/Content/AcAssets/terrain_control.bin ^
        ue/Content/Mattekar/Rendition/BiomeCoverage --tier --workers 24
    ```

    The stage and bundle REFUSE a tier whose `biome_coverage_tier_version.txt` disagrees
    with the producer's format, recipe or chunk side, or (its `fields=` line) with the
    ground-cover regions' bake channels.
  - `BiomeFamilyDressing` (`rendition_biome_family_dressing.json`, ACBK, ADR 0030):
    `tools/biome/family_dressing_v1.py` with the same three inputs, `--tier`, into
    `ue/Content/Mattekar/Rendition/BiomeFamilyDressing`. Its marker's `recipe=` line is a
    32-bit tag of the recipe hash, so any kit, species or threshold change rebakes; its
    `fields=` line binds the regions as for coverage. Shared mechanics:
    `tools/rendition/biome_tier_v1.py`.
  - `BiomeGroundFields` (`rendition_biome_ground_fields.json`, ACBG, ADR 0049): one
    whole-world chunk, `acbg_0000_255.acbg`, from
    `py -B -m tools.biome.ground_cover_fields_v1 --tier ue/Content/Mattekar/Rendition/BiomeGroundFields`
    (needs no DATs). Its marker binds the raster revision and a tag of every stored field,
    so a region edit without a re-rasterize refuses to stage.
- **Activation fails cleanly while the game runs from `--out`** (the runtime holds
  `install.lock`). Close the game first; the packaged root `Mattekar.exe` is a bootstrap,
  so stop the CHILD (`Mattekar\Binaries\Win64\Mattekar-Win64-Shipping.exe`) too.

## Bundles

**Player product bundle.** `tools/make_product_bundle.py` assembles the packaged Shipping
Base, client host, self-contained datpipe, embeddable Python, cookless processor, and
wizard. It contains no engine, UE project, importer, or cooker. It refuses to finish when a
cookless export step's entry module, any module it imports (the bundled Python has no
site-packages) or a producer input is missing from the bundle (`tools/export_step_closure.py`,
ADR 0055); `tools/harness/test_export_step_closure.py` runs the same check in CI. It builds the client host
(`MattekarHost.exe`, which `bridge/achost.vcxproj` builds) and the front door from the checkout
rather than copying `bridge/Release`, so a stale host never ships. Player builds run native only
(ADR 0059 amendment, #6607): the bundle carries no `acinject.exe`, `acbridge.dll` or
`acbridge_boot.dll`, which stay in a developer's `bridge/Release`. `tools/_provision.py`
`HOST_BINARIES` names each project's binary for the setup and nightly builds; the bundle takes
the host from it. The host ships with `MattekarHost.cfg.example` beside it;
its log is `MattekarHost.log` in the same folder (`versions\<version>\game\` in a player
install). In a player install the host reads its optional config from the install root,
`%LocalAppData%\Mattekar\MattekarHost.cfg`: the player copies the example there, every
version reads it, and no update, repair or retirement touches it (ADR 0047). Anywhere else
the config sits beside the host. The bundle also writes `shipped_plugins.json` beside the
host, the engine version and plugin names from the Shipping target receipt
(`ue/Binaries/Win64/Mattekar-Win64-Shipping.target`): the host checks a player's mods in
`%LocalAppData%\Mattekar\Mods\` against it before passing them to the game, and loads none
without it (ADR 0050, [ui-mods.md](ui-mods.md)). The log's first line names the file read or
the path looked for. A player install starts no `acclient.exe`, so the config's `acclient=` line is
unused; a developer's host on the retail backend reads it (ADR 0006). In the release
rehearsal, a launch the host refuses stops when its "Mattekar could not start" box appears, and teardown
closes that box (WM_CLOSE) so the host and front door exit.
Assembly publishes a fresh loose Base identity bound to the copied Shipping containers;
the player installer validates and preserves those exact bytes. `install.lock` is
forbidden in the payload. A non-empty `--out` must carry `.mattekar-product-bundle`
(written on a first run into an empty directory); inputs are validated before a marked
bundle is refreshed. Every assembly writes `bundle_inventory.json`; validation rejects
PDBs, engine/UE-project trees, generated Local state, and fixed `pakchunk1` files. UAT stages the
payloads `AcBridge.Build.cs` copies from `SourceArt` twice, in the pak and loose; the bundle takes
only the pak's copy, which is the one the game reads, and refuses any file that would ship both
ways (#9251). An
incomplete assembly stays marked invalid and cannot be published.

It also builds the ADR 0047 **front door** (`bridge/frontdoor.vcxproj` -> `Mattekar.exe`)
into the wizard folder (a release's `setup\`; never `game\`, where `Mattekar.exe` is the
game). Setup places it at `%LocalAppData%\Mattekar\Mattekar.exe`, the one path a player
gives their launcher. It:

- deletes front doors an earlier update set aside (`Mattekar.exe.old-*`);
- reads `current.json`;
- strips its own `-noupdate` and `-console` (or `--console`) flags (never the value of `-v`
  or another value option);
- unless `-noupdate` or `update.json` `"checks": false`, runs the current version's
  `setup\MattekarSetup.exe --check-update --root <root>` and waits (it may offer a newer
  release and hand its install to that release's own setup -- ADR 0047's hand-off -- and
  plays the installed one on any failure; it gets none of the launcher's arguments), then
  re-reads `current.json`;
- starts `versions\<version>\game\MattekarHost.exe` with the other arguments, in that
  folder;
- sets `MATTEKAR_FRONT_DOOR_PID` so the host's ThwargLauncher heartbeat reports the
  process the launcher started;
- waits and returns the host's exit code.

A missing or damaged install shows a message box pointing at setup. `frontdoor.log`
records the version and exit code, never the arguments (the password is among them).

**No console window.** The front door is a windowed program and starts the host (a console
program, so a developer running it in a terminal still sees its log) with no console window:
a player sees only the game. The host's lines still go to `MattekarHost.log` and
`MattekarHost.previous.log`, and every launch failure the player must see is a message box.
To watch the host's log live, launch with `-console` (a launcher's extra arguments, or the
shortcut's target) or hold **Shift** as the launch starts: the host then gets its own
console window. `frontdoor.log` names which one asked for it. Closing that window ends the
host; a native game keeps running until the player quits it. Nothing reads the host's stdout: the rehearsal and the tools read
the log files.

**Shipping config** (`-clientconfig=Shipping`) produces authored Base only; a DAT-derived
Classic `pakchunk1` is forbidden. `-ExecCmds` is compiled out (boot for ~30 s and read the
log instead), and logging exists only because `Mattekar.Target.cs` sets
`bUseLoggingInShipping=true` (ADR 0004). The staged root `Mattekar.exe` spawns
`Mattekar\Binaries\Win64\Mattekar-Win64-Shipping.exe`; kill-based harnesses must stop the
CHILD, or the orphan holds the staging dir and the next stage fails with
`Error_FailedToDeleteStagingDirectory`.
