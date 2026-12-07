# Frida harness -- live probes, autonomous login, offset verification

Opt-in RE toolchain (`setup.bat --with-re`) for probing the live 2015 client. Most
probes run as one-off scripts through the ac-bridge `run_frida_probe` tool (see the
`frida-probe` skill); the Python drivers here attach directly, always through
`ac_frida_target.attach()`, which picks this checkout's own client by pid (with two
checkouts on the machine, attaching by name could hook the other checkout's client, #4718;
the source-hygiene guard's rule 12 refuses a bare `frida.attach`). What each probe
established is recorded in [`../../offsets/`](../../offsets/).

## Prereqs

- `py -m pip install "frida>=16" frida-tools` (the drivers use
  `script.exports_sync`, which needs Frida 16+). Frida 17 dropped the legacy
  `Memory.readU32`/`readUtf8String` free functions: use
  `NativePointer.prototype.readU32()` etc.
- A client running with a character in-world (the object table is only populated
  once logged in). Launch format:
  ```
  acclient.exe -a <account> -v <password> -h <host>:<port> -rodat on
  ```
  Password is `-v`; host and port are combined in `-h <ip>:<port>`. Always use
  `-rodat on`: Decal's `decaldat.dll` opens the dats read-write, and with `-rodat off`
  acclient's own read-write handle collides with it, so Decal's `cDatLibrary::load`
  throws "Unknown exception". `-rodat` does not affect login; the "account name not
  valid" failure comes from `-glsticketdirect` or a separate `-p`, so avoid those.
- Never hardcode a `d3d9.dll` address in a probe; resolve EndScene at run time
  ([camera.md](../../offsets/camera.md)).

## Autonomous launch + enter-world (`ac_login.py`)

`ac_login.py` brings the client into the world with no manual GUI:

```
python ac_login.py --bridge                # launch, inject the bridge, enter, verify
python ac_login.py --bridge --no-close      # skip closing an existing client first
python ac_login.py --bridge --character Re  # enter a specific enter-eligible character
python ac_login.py --preworld --bridge      # stop at the character list, enter nothing
```

`--bridge` is required to enter the world (the bridge mailbox is the only entry
path); a no-bridge, non-preworld run is refused up front.

Pipeline: graceful close (WM_CLOSE; the server releases the account in ~5 s) ->
launch `acclient.exe ... -user <char>` SUSPENDED, skip the intro movies
(`ac_intro_skip`, one byte in `gmIntroUI` --
[intro-movies.md](../../offsets/intro-movies.md)), resume -> wait for the
character-list window -> inject `acbridge.dll` -> publish an ADR 0020 pre-world
ENTER operation to the shared mailbox -> the bridge runs the client-owned
`SelectCharacter` + `EnterGame` from its EndScene pump -> confirm in-world natively
(`ac_worldstate`).

- `--character <name>` enters that exact enter-eligible roster identity (a leading `+`
  may be omitted, case-insensitive); with none given the currently selected character
  is entered. The RE map is
  [pre-world-character-flow.md](../../offsets/pre-world-character-flow.md).
- The ENTER operation is `preworld_enter_operation_logic` in `stack/ac_preworld.py`
  (shared with the ac-bridge MCP server), with its offset math in
  `stack/protocol_layout.py`, the single source of truth for the protocol layout;
  `ac_login.py` imports it rather than re-deriving offsets.
- **Never `Stop-Process`/task-kill the client**: it leaves the account/character locked
  server-side and blocks reconnect. Always close gracefully (WM_CLOSE).
- `ac_wait.py` only waits for and confirms in-world (no entering).

## Manual inspection

```
# scripted:
python ac_drive.py                      # find CObjectMaint, sample, verify
python ac_drive.py --player 0x500000XX  # also locate CPlayerSystem

# interactive REPL:
frida -p <pid> -l ac_inspect.js        # <pid>: `python ac_frida_target.py` (this checkout's client)
# then: rpc.exports.findObjectMaint()
```

- **`findObjectMaint()`** scans writable module memory for the global pointer to
  `CObjectMaint`, testing whether a candidate's `+132` walks as a valid intrusive
  object hash with AC-GUID-like ids. No symbols needed.
- **`sample(objMaint)`** walks that table and reads each `CPhysicsObj` transform
  (origin@132, quat@80, cell@76, scale@276); positions that are finite and track
  movement confirm the offsets.
- **`findPlayerSystem(playerId)`** scans for the `CPlayerSystem` global by matching
  `playerID`@488.

The resulting globals are in [globals.md](../../offsets/globals.md).

## Portal-space RE (ADR 0012)

Portal space is a `CreatureMode`/viewport UI scene, not the world path (writeup:
[portal-space-render.md](../../chorizite/portal-space-render.md)). Each probe fires a
recall via the client's own `Event_TeleTo*` and observes on the EndScene pump:

- **`ac_portalspace_capture.py`** -- backbuffer time-series across the gap plus
  per-frame draw/blit counts (portal space is not black; the wormhole spins up ~640 ms
  in).
- **`ac_portalspace_geom_dump.py`** -- locks the tunnel VB/IB and writes `tunnel.obj` +
  raw buffers.
- **`ac_portalspace_tex_grab.py`** -- render-target readback of the DEFAULT-pool
  animated swirl textures.

Outputs land in `re/assets/portal-space/` (mesh, swirl textures, a reference wormhole
frame); captured client data stays local and is never published. Recall to an
**outdoor** lifestone to isolate the portal environment.
