# Hidden-client patches (the legacy window never shows)

Retail 2015 `acclient.exe` (`SizeOfImage 0x56D000`, no `/DYNAMICBASE`, fixed base
`0x400000`). A launch that hides the client (`AC_BRIDGE_HIDE=1`: `MattekarHost.exe`, and
`ac_login.py` / `acinject.exe --launch` when that variable is set) patches two bytes while
the client is suspended, next to the intro skip ([intro-movies.md](intro-movies.md)) and
the windowed-mode patch ([windowed-mode.md](windowed-mode.md)), so its window is never
visible (#1939). Verified 2026-09-28 by disassembly (Frida `Instruction.parse` on the live
client; addresses below) and live with a window watcher (below).

## Where the client shows its own window

Without the patches a hidden launch showed the window twice before the bridge (injected
at the character list) could hide it, and again on world entry:

1. **`Device::Init` (`0x43BA60`)** creates the window. Its fifth argument (`[esp+0x11C]`
   after the prologue) is a "show" flag read twice and nowhere else:
   - `0x43BC00..0x43BC26`: ORs `WS_VISIBLE` into the `CreateWindowExA` style (`0x43BD30`);
   - `0x43BDA5..0x43BE0B`: `ShowWindow(SW_SHOWNORMAL)`, `UpdateWindow`,
     `SetForegroundWindow`, `SetActiveWindow`, `SetWindowPos(flags 0x153, incl.
     SWP_SHOWWINDOW)`.

   Its one caller (`0x4119EF`, in the client's startup) pushes a constant 1:

   ```
   0x4119D7  68 B4 83 81 00  push 0x8183B4
   0x4119DC  6A 01           push 1          ; show
   0x4119DE  85 C9           test ecx, ecx
   0x4119E0  0F 95 C1        setne cl
   0x4119E3  68 58 02 00 00  push 600
   0x4119E8  68 20 03 00 00  push 800
   0x4119ED  50              push eax
   0x4119EE  51              push ecx
   0x4119EF  E8 6C A0 02 00  call Device::Init
   ```

   These are the only direct `call [import]` sites of `ShowWindow`, `SetForegroundWindow`,
   `SetActiveWindow` and `UpdateWindow` in `.text`; `STARTF_USESHOWWINDOW` + `SW_HIDE` in the
   creation `STARTUPINFO` did not help (#1937), because the window is visible from its
   creation style.

2. **`Device::ChangePresentation` (`0x43A510`)** runs when the character list first comes
   up, on world entry, and on the way back to the character list (live Frida trace: return
   addresses `0x43A58B`, `0x43A5A4`, `0x43A714`). It rewrites the window style with
   `WS_VISIBLE` through the `SetWindowLongA` pointer at `0x8373B0` (verified live to hold
   `user32!SetWindowLongA`), then `SetWindowPos(HWND_NOTOPMOST, flags 0x27 =
   SWP_FRAMECHANGED | NOZORDER | NOMOVE | NOSIZE)` and a sizing `SetWindowPos` (flags
   `0x100`). A hidden window became visible at the `SetWindowLongA` (Frida:
   `IsWindowVisible` 0 before, 1 after) and stayed so until the bridge's in-world edge
   re-hide about 1.5 s later; on the way back to the character list nothing re-hid it.

   ```
   0x43A569  8A 44 24 68        mov  al, byte ptr [esp+0x68]   ; presentation.FullScreen
   0x43A56D  8B 0D A4 81 83 00  mov  ecx, dword ptr [0x8381A4] ; the game hwnd
   0x43A573  F6 D8              neg  al
   0x43A575  1B C0              sbb  eax, eax
   0x43A577  25 00 00 36 7F     and  eax, 0x7F360000
   0x43A57C  05 00 00 CA 12     add  eax, 0x12CA0000  ; windowed 0x12CA0000, fullscreen 0x92000000
   0x43A581  50                 push eax
   0x43A582  6A F0              push -16 (GWL_STYLE)
   0x43A584  51                 push ecx
   0x43A585  FF 15 B0 73 83 00  call [0x8373B0]       ; SetWindowLongA
   ```

## The patches (hidden launches only)

| RVA | Stock -> patched | Effect |
|---|---|---|
| `0x119DD` | `01` -> `00` | `Device::Init` is told not to show: the window is created without `WS_VISIBLE`, never shown, activated or given the foreground |
| `0x3A580` | `12` -> `02` | `ChangePresentation`'s style loses only `WS_VISIBLE` (windowed `0x02CA0000`, fullscreen `0x82000000`) |

A visible developer launch is not patched. Each site fails open on its own: an
unrecognized build is left untouched and logged (`[host] startup window: ...` and
`[host] presentation style: ...` in `MattekarHost.log`).

## What the bridge adds once injected

`bridge/src/window_hide.cpp` `AcBridge_WindowHideOnStyleChanging`, called from the hooked
`Device::WndProc` (`legacy_input.cpp`) on `WM_STYLECHANGING(GWL_STYLE)`, makes every style
rewrite keep the window's **current** visibility (`AcClientStyle`). So a patched client the
bridge re-shows (host death, a render-policy flip to visible) stays visible through the
next `ChangePresentation`, and an unpatched client hidden at run time stays hidden.

`ChangePresentation`'s `SetWindowPos` (flags `0x27`) activates the hidden window on world
entry and the way back (Frida: `WM_ACTIVATEAPP` / `WM_ACTIVATE` inside that call, even with
`SWP_NOACTIVATE` forced in `WM_WINDOWPOSCHANGING`); a rehearsal launch saw the hidden client
keep the foreground from Mattekar there for about 30 s. So the same hook records the thread
in `WM_ACTIVATEAPP`'s `lParam` while the hide policy holds the window hidden
(`AcShouldReturnForeground`), and the next tick hands the foreground back to that thread's
visible top-level window (in the rehearsal launch: back to Mattekar within 0.2 s). The
in-world edge re-hide stays as the fallback when the `Device::WndProc` hook is not
installed.

## Teardown

Verified live 2026-09-28: a hidden client exits cleanly on `WM_CLOSE` both in-world (2.5 s)
and at the character list (2.9 s), so the host closes a hidden client hidden when the player
quits Mattekar and shows it only if it has not exited halfway through the wait.

A host that dies before the bridge is injected leaves a client that nothing inside it will
re-show (the bridge's `AC_HOST_PID` watch starts at injection). The front door
(`bridge/tools/front_door.cpp`), which waits on the host, shows any `acclient.exe` child of
the host that is still running hidden once the host has exited.

## Evidence

Window watcher (`IsWindowVisible` on the `Turbine Device Class` window every 10 ms, plus
the foreground process at each change), dev hidden launch with both patches and the
bridge: created hidden, never visible through the character list, world entry, a log-off
to the character list and a second world entry. After a runtime flip to visible the window
stayed visible through the same cycle (bridge log: "client style rewrite kept the window
visible (WS_VISIBLE restored)").

## Where it is implemented

- `bridge/src/hidden_client_policy.h` -- both signatures (the patched byte is the
  wildcard), the pure exhaustive scan, and `AcClientStyle`.
- `bridge/tools/hidden_start_patch.h` -- the Win32 applier used by `MattekarHost.exe` and
  `acinject.exe --launch`; it shares the image validation and write/read-back of
  `bridge/tools/intro_skip.h`.
- `re/tools/frida/ac_intro_skip.py` (`start_hidden`) -- the same patches for
  `ac_login.py`; mirror-checked by `tools/harness/test_intro_skip.py`, which also checks
  the one real match of each in the installed `acclient.exe`.
