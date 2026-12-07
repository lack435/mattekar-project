# Running Mattekar from the editor

This page gets a character in-world with the UE editor. It assumes [setup.md](setup.md) has
run: the engine, editor and content are built. Mattekar runs on one of two backends (see
[architecture.md](architecture.md)): **native**, the default, where the editor is the AC client
itself, and **retail**, the hidden `acclient.exe` with the injected bridge, which is for
comparisons with the stock client and bridge work.

## Once per machine

- **An ACE server** you can reach (GDLE is untested on the native backend).
- **A login profile**, added from a terminal:

  ```
  py tools\ac_credentials.py add <profile> --server <host>:<port>
  ```

  It prompts for the account, character and password. The password goes to the
  Windows Credential Manager; the account, character and server go to
  `~/.mattekar/accounts.json`, which holds no secret. `py tools\ac_credentials.py list`
  shows the profiles and which one is active, and `select <profile>` changes it. The server
  is the profile's `server`; for a profile without one, `AC_SERVER`, then `127.0.0.1:9000`.
- **For the retail backend only:** the retail client installed at
  `C:\Turbine\Asheron's Call` (set `AC_EXE` to the full path of `acclient.exe` if it lives
  elsewhere).

## Native (the default)

1. **Open the editor** (the command is in [building-ue.md](building-ue.md#run-the-ue-mirror)).
2. **Check the backend selector beside Play says Native.** It is read when Play starts; the
   console command `ac.NativeBackend 1` selects it too.
3. **Press Play.** The native lobby opens in the viewport and no `acclient.exe` starts. Log in
   from the lobby, or run `ac.Native.Login` in the console to log in with the active profile.
4. **Pick a character** at the character list and enter the world. Chat and admin commands
   work as in retail; `ac.Native.Say <line>` sends one from the console.
5. **Log off** from the game, or run `ac.Native.Logoff`, then stop Play. Stopping Play in the
   world also ends the session.

Scenery the nightly's meshrep tier does not cover generates distance fields and cards on
first visit, so it can take minutes to fill in; later runs use the disk cache.

## The retail stack

1. **Open the editor** (the command is in [building-ue.md](building-ue.md#run-the-ue-mirror)).
2. **Set the backend selector beside Play to Retail, then start the client from the toolbar.**
   Next to Play, the AcBridge controls are:

   | Control | What it does |
   |---|---|
   | `AC:` dropdown | the client's render policy: `visible, rendering` (the default), `visible, sim only` or `hidden, sim only`. Sim only stops the client rendering so the mirror keeps up while the editor is busy; hidden also hides its window, and the client re-shows itself if the editor exits. Pick it before **Start AC**, or change it on a running client |
   | `Decal` | inject Decal at process creation on the next Start |
   | **Start AC** / **Close AC** | launch, log in with the active profile, inject the bridge at the character list and enter the world with the currently-selected character / close the client gracefully |
   | **Inject Bridge** / **Eject Bridge** | load or unload `acbridge.dll` in the running client, e.g. around a rebuild |
   | **Build Bridge** | build the Win32 Release bridge (eject it first if it is loaded) |

   The status text beside them refreshes every 5 seconds, e.g.
   `ACE ok | AC running | bridge injected | world ready` (green when all four are up);
   its tooltip shows the last action's result.
3. **Press Play.** The mirror maps the bridge's shared memory and streams the world
   around the character. Meshes the nightly's meshrep tier does not cover (terrain, and
   props before the first refresh) generate distance fields and cards on first visit,
   so scenery can take minutes to fill in; later runs use the disk cache.

The same actions work without the editor. `py stack\editor_stack_control.py <command>`
takes one of `status`, `build`, `inject`, `eject`, `start`, `close` or `render-policy`,
and prints one JSON result. For example:

```
py stack\editor_stack_control.py status
py stack\editor_stack_control.py start --render-policy hidden-sim-only
py stack\editor_stack_control.py render-policy --render-policy visible-render
```

`start` also takes `--decal`. The policy names are `visible-render`,
`visible-sim-only` and `hidden-sim-only`.

### Rules that save you a lockout

- **Never kill `acclient.exe`** (Task Manager, `Stop-Process`). The server keeps the
  account logged in and locks it until the session times out. Use **Close AC**.
- **Rebuild both sides after a protocol change.** The shared-memory section name carries
  `AC_BRIDGE_PROTOCOL_VERSION` from `shared/include/ac_bridge_protocol.h`; a bridge and
  editor built from different versions open different sections, so the mirror shows
  nothing and reports no error. Rebuild the bridge (and re-inject) and the editor.
- **Decal is chosen at launch.** Tick `Decal` before **Start AC**; it cannot be added to
  a running client.

The player-facing build (the `Mattekar.exe` front door starting `MattekarHost.exe`, which
starts the game on the native backend) is covered in [packaging.md](packaging.md). It opens no
console window; `-console`, or Shift held at launch, shows the host's log live in one. That log
is `MattekarHost.log` beside the host (`versions\<version>\game\` in a player install); the
launch before keeps its log as `MattekarHost.previous.log` in the same folder.
