# Client display resolution (Device::ForceDisplayResolution)

Retail 2015 `acclient.exe` (`SizeOfImage 0x56D000`, no `/DYNAMICBASE`, fixed base
`0x400000`). In world the bridge renders the hidden client at UE's viewport aspect so
Original View (ADR 0022) and the Decal overlay (ADR 0008) fill the viewport (#2836). It
does so through the client's own temporary resolution override, the same one retail uses
to pin character select to 800x600. Verified 2026-10-09 by disassembly of the installed
client (below); implemented in `bridge/src/client_display.cpp` and
`bridge/src/client_display_policy.h`.

## The override

`Device::ForceDisplayResolution` (`0x43A990`), `void __cdecl(bool force, uint width,
uint height)`, caller pops (`ret`). It stores the size in `0x818B04` / `0x818B08` and the
flag in the byte `0x8381A0`, then, when the render system (`0x86734C`) exists and the
graphics engine is started (byte `0x838196`), compares the frame buffer's size with the
request and calls `Device::ChangePresentation` (`0x43A510`) only when they differ:

```
0x43A990  8B 54 24 08        mov  edx, [esp+8]          ; width
0x43A994  8A 44 24 04        mov  al, [esp+4]           ; force
0x43A998  8A 0D A0 81 83 00  mov  cl, [0x8381A0]        ; previous flag
0x43A99E  89 15 04 8B 81 00  mov  [0x818B04], edx
0x43A9A4  8B 54 24 0C        mov  edx, [esp+0xC]        ; height
0x43A9A8  89 15 08 8B 81 00  mov  [0x818B08], edx
0x43A9AE  8B 15 4C 73 86 00  mov  edx, [0x86734C]       ; Render*
...
0x43A9B9  A2 A0 81 83 00     mov  [0x8381A0], al
...
0x43A9D6  8B 0D 40 03 87 00  mov  ecx, [0x870340]       ; RenderDevice*
0x43A9DC  E8 3F 53 11 00     call RenderDevice::GetDisplayWidth
...
0x43AA5C  E9 AF FA FF FF     jmp  Device::ChangePresentation
```

`Device::LoadDisplayPreferences` (`0x439370`) substitutes `0x818B04`/`0x818B08` for the
preference size whenever the flag is set, so every later presentation (a device Reset,
the player's own options change) keeps the forced size. The preference itself
(`0x818B64`, `[Display] Resolution=` in `UserPreferences.ini`) is never written.

The flag byte holds the force argument's low byte verbatim (`mov al, [esp+4]` ...
`mov [0x8381A0], al`). Its only three readers -- `0x4393C8` in `LoadDisplayPreferences`
and `0x43A998` / `0x43A9CA` here -- test it for nonzero, and retail writes only 0 or 1. The
bridge forces with 2, so the flag itself records that a bridge owns the override, across a
bridge hot-swap and whatever the size (a byte scan of the image finds no other reference
to `0x8381A0`).

Retail's callers: `gmGamePlayUI`'s constructor clears the override on world entry
(`force = 0`, which restores the preference) and its destructor forces 800x600 for
character select as the session ends; the `ForceDisplayResolution` console command takes
any size.

The current size: `RenderDevice::GetDisplayWidth` (`0x54FD20`) and `GetDisplayHeight`
(`0x54FD30`) read `[[0x870340] + 0xB4] + 0xA0` and `+ 0xA4` (the frame buffer surface).
The bridge reads them directly after checking both accessors' bytes.

## The screen ceiling (a fatal limit)

`RenderDeviceD3D::SetupPresentation` (`0x5A3560`), windowed branch: a backbuffer wider
than `GetSystemMetrics(SM_CXSCREEN)` or taller than `SM_CYSCREEN` raises string `0x6C`
through `PlatformString::DisplayString` (a modal "Game Error") and fails, and
`Device::ChangePresentation` answers a failed restart with another dialog and `exit(1)`.
acclient is DPI-unaware, so those metrics are virtualized (a 1080p display at 125% reads
1536x864). The bridge runs in the client process and reads the same metrics, and never
forces past them. Retail's own reset path has a second modal on a failed adapter query
([display-reset.md](display-reset.md)); a forced change goes through it too.

## Where the bridge calls it

`HookedFrameSleep` (`bridge/src/present_hook.cpp`), between frames on the client's main
thread, never while Original View is requested (the reset would cut the live frame), after
the request has been stable for 500 ms, and once per target size. It also waits while the
device is lost or the adapter's display mode does not answer, since retail answers a failed
change with `exit(1)` ([display-reset.md](display-reset.md), "The bridge's forced change").
An unrecognized build (any signature mismatch) is logged and left alone.
