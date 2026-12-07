# bridge/

The **x86 DLL injected into `acclient.exe`**, plus the small native tools that host it.
The DLL is the writer side of the IPC contract ([`shared/`](../shared/README.md)): it
publishes the client's live world state to shared memory and applies input and semantic
requests back through the client's own functions. It loads into the 32-bit client, so it
is built with standalone MSBuild projects, **not** UnrealBuildTool.

## Build

```
msbuild bridge/acbridge.vcxproj /p:Configuration=Release /p:Platform=Win32
msbuild bridge/acinject.vcxproj /p:Configuration=Release /p:Platform=Win32
msbuild bridge/acbridgeboot.vcxproj /p:Configuration=Release /p:Platform=Win32
msbuild bridge/achost.vcxproj /p:Configuration=Release /p:Platform=Win32
msbuild bridge/frontdoor.vcxproj /p:Configuration=Release /p:Platform=Win32
```

Outputs land in `bridge/Release/`: `acbridge.dll` (PE machine `0x14C`, x86), `acinject.exe`
(injector), `acbridge_boot.dll` (the loader-launch boot DLL, #3127; built by
`acbridgeboot.vcxproj`), `MattekarHost.exe` (client host, built by `achost.vcxproj`) and
`Mattekar.exe` (the player install's front door, ADR 0047). The DLL is locked on disk while a
client has it loaded: eject it or close the client gracefully before rebuilding.

The **loader launch** (#3127, `loader_launch=1` in `MattekarHost.cfg`) is an alternative to the
remote-injection path above: the host writes a copy of `acclient.exe`
(`acclient_mattekar.exe`) that statically imports `acbridge_boot.dll` (`bridge/tools/import_inject.h`),
so the Windows loader brings the bridge in with no remote memory writes or threads. The boot DLL
(`bridge/src/boot_dll.cpp`) applies the byte patches in-process, loads Decal at the client entry
point, and the bridge at the character list. Off by default pending the anti-virus comparison in
#3127.

**Backend** (ADR 0059 stage 5, `tools/host_backend.h`). `MattekarHost.exe` starts the native
backend by default: the UE game alone, with no `acclient.exe`. A developer's host
(`bridge/Release`) starts the retail backend (the injected client) for one launch with
`-MattekarBackend=retail`, for every launch with `backend=retail` in `MattekarHost.cfg`. A host
in a player install runs native only (#6607): the player bundle ships no injector or bridge, so
either request starts native and the host log says it was ignored. Launcher logins (`-a`/`-h`, optional `-user`) also use native:
the host delivers credentials once over its private login pipe, never through UE arguments or a
file ([launcher boundary](../re/wire/native-launcher-login.md)). Load Decal does not choose the backend: the native lobby starts the
shipped Decal plugin host itself (#5875). The switch
wins over the config line. The host forwards neither switch to the client, and its retail launches
pass `-MattekarBackend=retail` to the game.

The policy tests (`bridge/tests/*_test.cpp`, each a self-contained program) run with
`py bridge/tests/run_policy_tests.py --arch x86` (or `x64`) from a shell with `cl` on PATH.

## How the DLL works

`DllMain` starts an init thread that maps the shared region and installs its hooks.

- **Main-thread tick.** A MinHook detour on the client's `DoFrameSleep` runs the bridge's
  per-iteration work (publish, input, mailboxes) once per client loop iteration, throttled
  to about 100 Hz. It runs whether or not the client renders (ADR 0044 sim-only mode).
- **EndScene hook (`src/present_hook.cpp`).** AC presents through
  `IDirect3DSwapChain9::Present` / `EndScene` with per-instance vtables, so a vtable swap
  cannot work: the bridge inline-hooks `IDirect3DDevice9::EndScene`, taking the shared code
  address from a throwaway HAL device's `vtable[42]`. Render-thread work (captures, overlay)
  runs there, and it carries the main-thread tick only as a fallback when the
  `DoFrameSleep` hook is not enabled.
- **Object walk (`src/object_walk.cpp`).** Reads `CObjectMaint`, walks its `LongHash`, and
  double-buffers each object's id, cell, transform, `setup_id` and presentation state. The
  walk is SEH-guarded, so a transient freed object skips a frame instead of crashing the
  client. Offsets: [re/offsets/bridge-hot-path.md](../re/offsets/bridge-hot-path.md). The
  per-channel gathers it drives (camera/lighting/weather/sky, inventory, map player, external
  container, vendor, vitals, selection) are `src/object_walk_<channel>.cpp`, sharing the client
  layout in `src/object_walk_internal.h`.

`control.status` bits: `1` mapped, `2` hook installed, `4` install failed, `8` hook firing,
`0x10` last portal release was a fail-safe, `0x20` sim-only, `0x40` world-skip (sim-only
with Decal), `0x80` REALTIME GPU scheduling class.

## Hosting the hidden client

- **Window hide (`src/window_hide.cpp`).** With `AC_BRIDGE_HIDE=1` in the client's
  environment the bridge hides the game window. The client's own style rewrites
  (`Device::ChangePresentation`) keep the window's current visibility, and the hide is
  re-asserted on the character-select -> in-world edge as a fallback. The launcher keeps
  the window hidden until the bridge is in (`tools/hidden_start_patch.h`,
  `re/offsets/hidden-client.md`). If
  the host named by `AC_HOST_PID` dies, the bridge re-shows the window so the client is
  never left hidden and unowned. Never re-show from `DllMain` detach (`ShowWindow` under
  the loader lock re-enters the client WndProc); `tools/eject.py` re-shows out of process.
  `tools/winctl.py --show|--hide` toggles the window by hand.
- **`MattekarHost.exe` (`tools/achost.cpp`, ADR 0006; the project and sources keep the
  achost name).** The exe that stands in for `acclient.exe`; a player install's front door
  starts it. It forwards the login arguments (forcing `-rodat on`), creates the client
  suspended with the intro-movie skip, injects the bridge, launches the UE client
  (`mattekar=` in `MattekarHost.cfg`, else a sibling `Mattekar.exe`/`AC.exe`) as soon as the
  bridge mapping connects, and monitors both processes: closing either closes the pair.
  The hidden client is always closed with `WM_CLOSE`, never a task-kill, and teardown
  un-hides it first because `WM_CLOSE` completes only on a shown window. Settings:
  [`MattekarHost.cfg.example`](MattekarHost.cfg.example). The optional `MattekarHost.cfg` is
  read from the install root in a player install (`%LocalAppData%\Mattekar\MattekarHost.cfg`,
  so every version reads it and an update keeps it), found from the host's own path
  `<root>\versions\<version>\game\`; anywhere else (`bridge\Release`) it sits beside the host
  (`tools/host_config.h`). The client it starts is `acclient=` from that config, else (in a
  player install) `acclient.exe` in the game folder setup recorded as `"dat"` in the root's
  `update.json`, else, with no folder recorded, `C:\Turbine\Asheron's Call\acclient.exe`. A
  missing chosen client fails the launch with a message; the host never starts another
  installation's client, which would read other DATs than Mattekar was built from. A client
  that exits before its window appears fails the launch too, with a message naming its path and
  exit code. Every launch-failure message names the log. Actions are
  logged to `MattekarHost.log` beside the host (the launch before keeps its log as
  `MattekarHost.previous.log`); its first line names the config read, or the
  path looked for, and a `[host] acclient <path> (<why>)` line follows.
- **ThwargLauncher.** Point its client path at the `Mattekar.exe` front door
  (`%LocalAppData%\Mattekar\Mattekar.exe`, ADR 0047). Default simple-launch mode needs nothing more.
  Advanced mode with ThwargFilter registered needs the opt-in heartbeat emitter
  (`tools/thwarg_filter.cpp`; `thwarg_heartbeat=1`, `thwarg_server=`,
  `thwarg_never_kill_clients_confirmed=1`, see the example config), otherwise
  ThwargLauncher kills the launched exe on its login-confirm timeout. The heartbeat reports
  the PID of the process ThwargLauncher started: the front door's, handed down as
  `MATTEKAR_FRONT_DOOR_PID` (else the host's own).
- **Front door (`tools/front_door.cpp`, ADR 0047).** `%LocalAppData%\Mattekar\Mattekar.exe`
  runs setup's launch-time update check, then starts the current version's `MattekarHost.exe`
  with the launcher's arguments. It never logs its arguments (the password is among them).

## Injection

`acinject.exe` (`tools/acinject.cpp`) is a same-arch 32-bit injector:
`OpenProcess` + `VirtualAllocEx` + `WriteProcessMemory` + `CreateRemoteThread` ->
`LoadLibraryW`, with an `--eject` mode that calls `FreeLibrary` remotely after the bridge's
unload gates agree (a refusal prints a `reason:` line). `tools/inject.py` and
`tools/eject.py` are thin wrappers, so the rebuild/reload loop never has to close the
client.

```
python bridge/tools/inject.py [--pid <n>]          # inject into a running client
python bridge/tools/eject.py                        # unload it again
python bridge/tools/shmem_read.py --objects 8       # read what the bridge publishes
```

A dev client launch looks like
`acclient.exe -a <account> -v <password> -h <host>:<port> -rodat on`. See
[docs/running.md](../docs/running.md) for running the whole stack.
