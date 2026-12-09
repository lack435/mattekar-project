# Setup & machine refresh

How to provision a fresh machine and keep an existing one's content current. Day-to-day
running is [running.md](running.md).

Paths are relative to the repo root, shown as `<repo>` where an absolute path is
unavoidable. Clone anywhere, but keep the path short (UBT and the engine's deep paths
hit Windows' path limits) and do not move it once the engine is built: the path is baked
into UBT's build cache, so moving it forces a full engine rebuild. The engine fork is
cloned to `<repo>/engine/` and ACE to `<repo>/ACE/` (both gitignored); the retail client
stays outside the repo at `C:\Turbine\Asheron's Call`.

The repository's Git LFS objects (the authored world art) live on the private art
repository's LAN-only server (ADR 0053, `.lfsconfig`), not GitHub. Clone with
`GIT_LFS_SKIP_SMUDGE=1`, add the art repository credential described under the music bank
below, and run `setup.bat`: it configures this checkout's git to authenticate from that
credential (`py -m tools.lfs_credential install`) and runs `git lfs pull`, which needs the
LAN. Without the objects the tree has pointer files where that art would be. The public
mirror has neither the objects nor that configuration. When the art-lab checkout sits beside
this one, setup points its git at the same credential too
(`py -m tools.lfs_credential install <art-lab checkout>`), so pushing an art-lab branch never
stops at a login prompt.

Setup's git-hooks step (`python tools/install_hooks.py`) also sets `push.negotiate` in this
checkout. Without it, pushing a new branch after `main` moved on GitHub but before your next
fetch sends the branch's entire history (gigabytes, minutes) instead of its new commits.
Negotiation finds the shared history first; if it ever fails, git warns and pushes the old
way, so a slow push with that warning wants a `git fetch` and a retry. Every Claude Code and
Codex session start also sets it when the checkout has no value
(`tools/hooks/push_negotiate.py`), so a checkout set up
before that step existed is covered once an agent opens it. Codex runs a new project hook
only after you trust it once in its hook review (`codex exec` skips untrusted hooks). For a
push from your own terminal on such a checkout, run the script once or `git fetch` before
pushing.

The hooks themselves are copies, so they go stale when `tools/hooks/` changes (or when
`git lfs install --force` puts Git LFS's stock `pre-push` back), and a stale `pre-push` skips
the content gate without a word. Every Claude Code and Codex session start reinstalls a repo
hook whose installed copy is missing or differs (`tools/hooks/refresh_git_hooks.py`), and
`setup.bat --check` names one. From your own terminal, re-run `python tools/install_hooks.py`
after pulling a hook change.

## One command: set up a machine

**Fresh machine -> `setup.bat`** ([`tools/bootstrap.py`](../tools/bootstrap.py), ADR 0009).
It clones and builds the UE engine fork and editor Program tools, installs
Python dependencies, fetches the AMD FSR runtime DLLs and the ACE world database dump,
copies the DATs, builds the bridge/datpipe/wizard, and registers the nightly below. Run `setup.bat --check` first to
see which base-toolchain prereqs (VS + C++ with v143 or newer, .NET 10 SDK, git, gh) you
still need. `--with-re` adds the RE toolchain + frida; `--skip-engine` iterates without
the engine build; `--no-nightly` skips the scheduled task and `--nightly-at HH:MM` moves it
  (default 03:00). The scheduled refresh requires a clean `main` and a closed editor.
  A detached release pin or `release/` work branch holds off the nightly until the cut is
  done. The task logs skips in `ue/Saved/Logs/nightly_launcher.log` and exits successfully.

> **Epic gate (the one prereq nothing can auto-check):** the engine fork
> `lack435/UnrealEngine` is a fork of Epic's UnrealEngine, which GitHub serves only to
> accounts **linked to Epic Games with the UE EULA accepted**. Until you link your GitHub
> account (unrealengine.com/account/connections) the engine clone 404s, even with `gh`
> authenticated. Provide the credentials via `gh auth login` or the git credential
> manager. Linking sends an email invitation to join the `@EpicGames` GitHub
> organization; access starts once you accept it. No separate invitation to this fork is
> needed: private forks inherit the upstream's team permissions.

> **NVIDIA DLSS / Reflex / Frame Generation are yours to download (ADR 0042).** The AMD
> FSR plugin is vendored and its DLLs are fetched automatically, but NVIDIA's package is
> licence-gated: its EULA forbids this repository from committing or hosting it, while
> every developer may download it under their own acceptance. Get the package
> `setup.bat --check` names (exact file, version, sha256 and download page) and run
> `setup.bat --nvidia-zip "<path>"`, or leave the zip in `Downloads`, or set
> `MATTEKAR_NVIDIA_DLSS_ZIP`. Skipping it is fine: the client falls back to FSR, then TSR.
> Details: [ue/Plugins/third_party/README.md](../ue/Plugins/third_party/README.md);
> `py tools/third_party_plugins.py status` at any time.

> **Music recordings come from the private art repository's LFS store (ADR 0048).** On a
> maintainer checkout `setup.bat` fetches them when Windows Credential Manager holds the
> **Generic** credential that `tools/music/fetch_bank.py` names (your user name and an access
> token for that repository); add it in Control Panel -> Credential Manager -> Windows
> Credentials, never through a command line or an agent. Without it, and in a public
> checkout, everything builds and runs except music. The nightly refresh keeps the bank in
> step with the checkout's manifest; fetch or verify by hand with
> `py -m tools.music.fetch_bank` (`--check` only reports). The Remastered item icon textures
> come from the same store with the same credential (ADR 0051):
> `py -m tools.interface_art.fetch_item_icons`; without them the inventory shows retail icons.
> So do the Remastered item payloads (ADR 0052): `py -m tools.items.fetch_payloads`; without
> them items draw their retail meshes. The Remastered worn clothing payloads (ADR 0056) the same way:
> `py -m tools.garments.fetch_payloads`; without them worn clothing draws Restored.

> **The ACE world database dump comes from the public ACE-World-16PY-Patches releases.**
> `py -m tools.ace_world fetch` downloads the latest `ACE-World-Database-<version>.sql.zip`
> into the gitignored `out/ace-world/` when no local dump is as new, indexes it, and deletes
> older dumps; `setup.bat` and the nightly run it. It is about 20 MB zipped and 155 MB
> extracted, needs no credential, and only warns when GitHub is unreachable. The weenie lookups
> (`lookup_weenie`) and the icon ranking read it; nothing in the build does.

## The refresh (and the nightly)

[`tools/setup_and_refresh.py`](../tools/setup_and_refresh.py) is the recurring refresh
over a bootstrapped machine, and what the nightly runs:

1. **Pull and build deltas.** It fast-forwards the Mattekar checkout on `main` (switching
   a clean feature-branch checkout to `main` first) and the engine checkout on `release`
   (a non-release engine branch or tracked engine edits are left alone with a warning;
   untracked machine-local engine plugins do not block the sync). While an editor holds
   `Mattekar.uproject` it skips both syncs with a warning, since git would leave a half
   checkout around the files the editor holds open; the editor is never closed. When the engine revision advances it runs the full
   `build_engine.py --skip-clone` path so GitDependencies, generated project files, the
   editor, and runtime Program tools match; a failed engine refresh leaves a retry marker
   so later nightlies retry. It then fetches any music recordings the checkout's manifest
   names that are missing or changed (ADR 0048), the item icon textures its
   provenance pins (ADR 0051) and the item payloads its Items manifest pins (ADR 0052) and the worn payloads its Worn manifest pins (ADR 0056);
   without the art repository credential this only warns. It also brings the ACE world
   database dump up to the latest release (`py -m tools.ace_world fetch`, one API request
   when it is current), warning when GitHub is unreachable.
2. **Reconcile DAT-derived Classic content.** The full cookless export
   (fingerprint-gated: a no-op when the DATs, datpipe binary and tree are unchanged) via
   `cookless_content_pack_v1.py --editor-reconcile`, then reassembly of the editor Local
   set against the checked-in Base identity (no cook). The export deletes loose files that
   a retired contract entry left in `ue/Content/AcAssets` (`RETIRED_LOOSE_PATHS`) and warns
   about any other file it does not produce.
3. **Publish the world map.** Builds and deep-validates the map pack from the same loose
   terrain and placement blobs and atomically publishes the pair to `engine/map/active`,
   the editor runtime's default installed-map location.
4. **Author the shipped meshrep tier** (ADR 0041): `AcBridgeEditor.AcMeshRepPrecompute`
   runs headless over the reconciled corpora into
   `ue/Content/Mattekar/Rendition/MeshRepCache`, so the dev editor pays no first-visit
   distance-field or Lumen-card generation for props (terrain stays runtime-generated).
   Incremental; a `GMeshRepBuilderVersion` bump clears the directory and walks
   everything once.
5. **Bake the biome tiers.** First `ground_cover_fields_v1.py --tier` rasterizes the
   ground-cover region files (`tools/biome/data/ground_cover/`, ADR 0049) into
   `ue/Content/Mattekar/Rendition/BiomeGroundFields` (no DATs needed, well under a
   second). Then the world biome production source is exported once
   (`datpipe export-biome-production-source --all`), `compact_coverage_v1.py --tier`
   writes `ue/Content/Mattekar/Rendition/BiomeCoverage` and `family_dressing_v1.py --tier`
   writes `ue/Content/Mattekar/Rendition/BiomeFamilyDressing`. A tier whose version
   marker matches its producer (and, for the two world tiers, the regions' bake channels)
   and holds every chunk is kept; a format, recipe or region change rebakes it.

The nightly is the per-machine **reconciler**: every machine converges to the same
editor content and map data for the same DATs + commit. If `Mattekar.uproject` is open,
the content reconcile and map publication defer to a later night. The refresh assumes
the engine and ACE exist (it fails fast otherwise; `bootstrap.py` puts them there).
After a fresh `setup.bat`, `launch_editor` prepares a private accepted Local set from
the DAT cache; no generated Classic `.uasset` tree is required.

```
py tools/setup_and_refresh.py --check      # prerequisites only: report + exit, no builds
py tools/setup_and_refresh.py              # full run (bootstrap or nightly)
```

An open client locks the bridge DLL, so the bridge build is skipped; the client is never
killed. Exit 0 = every fatal build succeeded; 2 = a blocking prerequisite is missing;
1 = a build step failed. Each run logs to `ue/Saved/Logs/setup_refresh_<ts>.log` when it ends,
and tees its console live to `ue/Saved/Logs/setup_refresh_live.log` (`nightly_launcher.log` for a
`--nightly-log` run), which the Claude Code `bake-progress` band
(`.claude/skills/bake-progress`) reads to show tier bake progress above the prompt.
`setup.bat` registers a task named after the checkout's path, such as
"Mattekar nightly (C_dev_mattekar ad13b532)" (the flattened path and a short hash of it), at 03:00, running the absolute `python.exe` with
`--nightly-log`. Re-running it replaces only that checkout's task, and retires the old shared
"Mattekar nightly" task when that one runs this checkout's refresh. To register it by hand:

```
schtasks /create /f /tn "Mattekar nightly (<flattened repo path>)" /sc daily /st 03:00 /ru <user> /it ^
    /tr "\"<abs-python.exe>\" \"<repo>\tools\setup_and_refresh.py\" --nightly-log"
```

Prerequisites: the refresh provisions the auto-fixable ones (DAT copy via
`copy_dats.py`, git hooks) and fails fast on the heavy one-time ones (engine fork built,
MSVC/build config), which `setup.bat` provides.

## A second checkout on the same machine

A second full clone (for example on a second drive, beside the first clone's path) lets more
sessions run at once without git worktrees. Each clone has its own engine under
`<repo>/engine` (never junction one: AGENTS.md "Hazards"), its own `ue/Saved`, DAT copy and
build outputs, so it costs about as much disk as the first one. What has to differ:

- **Its instance.** Each checkout on a machine needs its own **bridge instance** (its own live
  AC client, shared memory and client slot) and its own **editor MCP port**. The first keeps the
  defaults (instance 0, port 8000). Give each further one a number, with its editor closed:

  ```
  py tools\checkout_instance.py set 1     # instance 1, editor MCP port 8010
  py tools\checkout_instance.py show      # what this checkout uses, and where it is set
  ```

  That writes two keys into the checkout's own, gitignored
  `ue/Saved/Config/WindowsEditor/EditorPerProjectUserSettings.ini`:

  ```
  [/Script/ModelContextProtocolEngine.ModelContextProtocolSettings]
  ServerPortNumber=8010
  [Mattekar.DevCheckout]
  BridgeInstance=1
  ```

  Restart the checkout's agent sessions afterwards. The `unreal-mcp` proxy, `launch_game`
  (`-game` port = editor port + 1), the harness editor tools, the ac-bridge server, the client
  it launches and the checkout's editor all read them (`stack/checkout_settings.py`);
  `AC_BRIDGE_INSTANCE` in the environment overrides `BridgeInstance`. Without its own port the
  second editor cannot bind 8000 and that checkout's agent drives the first checkout's editor;
  without its own instance it shares the first checkout's client slot (safe: its
  `launch_client` refuses while the other holds the client).
- **Its account.** Two clients need two accounts: a second login for an account disconnects
  the first. Add a profile (`py tools\ac_credentials.py add <profile>`) and `select_account` it
  from the second checkout; each instance remembers the profile it last selected, falling back
  to the machine-wide active one. A launch refuses an account another checkout has in-world.
- **Nightly.** Each clone registers its own task; stagger the second
  (`setup.bat --nightly-at 04:30`) so the two do not build at once. An editor opened with an
  absolute project path holds off only that checkout's nightly.
- **Sibling checkouts.** Sibling repositories such as `mattekar-art-lab` resolve beside the
  clone, in its parent folder, so clone them there too, or point their environment variables
  (`MATTEKAR_ART_LAB`, ...) elsewhere.
- **Not copied by git:** `.claude/settings.local.json`, the NVIDIA DLSS zip (setup finds it in
  `Downloads`), and Codex's trust of the new project folder.

Shared on purpose: the local ACE server, Credential Manager entries and the account index in
`~/.mattekar`. Each checkout's tools act only on its own client: a client another instance's
lease or shared memory names is left out of `client_status`, `launch_client`, `restart_client`,
`rebuild_bridge` and the Frida action session (`client_status` lists it under
`other_instance_clients`), and a checkout's editor reads and drives only its own instance's
client. The plain dev launch applies the same "second client" patches as MattekarHost (no
"client already running" dialog, a unique UDP port). The `re/tools/frida` scripts attach to their
checkout's client by pid too (`ac_frida_target.attach()`). Kanboard stack reservations record
`<host>#<n>` for instance n, so each checkout holds its own.

## Whole-world placement and envcell exports

`export-objects --all` / `export-envcells --all` sweep the 255x255 grid (town buildings,
procedural scenery, dungeon interiors) into packed
`landblock_objects/scenery/envcells.bin` blobs (offset table per landblock word; format in
`datpipe/PlacementBin.cs`). The runtime seek-reads a block's placements on stream-in and
drops them on stream-out. Envcell geometry is exported one mesh per shape (u32 shape
key, 8-hex filenames); each cell's surface tileset rides in the bin and the runtime
retextures the spawned mesh per cell via the shared per-surface MICs, with the slot map
from `envcell_shapes.json` (details in `datpipe/EnvCells.cs`). `export-objects` also writes
`landblock_object_cells.bin`: the landblock statics standing inside a building cell, which
the runtime lights as interior fixtures (`datpipe/LandblockObjectCells.cs`). `export-envcells`
also writes `landblock_envcell_portals.bin`: every cell's openings, which the dungeon room
kits read a room's walls, arches and ceiling from (`datpipe/EnvCellPortals.cs`). Its planar
patches are what the run-time dungeon generation derives floors, wall bases and regions from;
nothing is fitted or generated at install.

The portal sidecar's ACEP v2 also carries complete recognized arch profiles,
placement frames and surface roles. The first two authored arch kits
are selected by geometry plus actual finish; an older v1 sidecar still supplies
portals but no arch replacements. Regenerate exports to activate this coverage.

`export-runtime-rig-corpus` uses `--map re/tools/data/setup_motiontable.world.json` for
creature motion tables the DAT Setup does not store; see
[skeletal-import.md](skeletal-import.md).
