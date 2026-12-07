# Windowed-mode patch (Device::LoadDisplayPreferences)

Retail 2015 `acclient.exe` (`SizeOfImage 0x56D000`, no `/DYNAMICBASE`, fixed base
`0x400000`). Every acclient spawn in this repo keeps the client's D3D9 device windowed
(#1937), next to the intro-movie skip ([intro-movies.md](intro-movies.md)). Verified
2026-09-28 by disassembly (addresses below) and live: a client whose preferences say
`FullScreen=True` comes up as a 1024x768 overlapped window (style `0x06CA0000`) and
reaches the world hidden.

## Where the display mode lives

The player's `%USERPROFILE%\Documents\Asheron's Call\UserPreferences.ini`:

```
[Display]
Resolution=1024x768
FullScreen=True      ; a fresh AC install's default
```

`Device::InitializeDisplayPreferences` (`0x43B2D0`) defaults the in-memory preference
byte `0x818B68` to 1 (`0x43B648`) and then reads the ini into it. On this machine,
`FullScreen=True` made the hosted client stop on "The game encountered a fatal DirectX
issue while attempting to start" before its character list; on the maintainer's fresh
PC it stayed fullscreen on screen and the bridge never became ready. Mattekar never
edits the file.

## The gate the client already has

`g_bAllowFullScreenMode` (byte `0x818B02`, `.data` initializer 1) gates fullscreen.
`Device::AllowFullScreenMode(bool)` (`0x43AB10`) is its setter; its one caller
(`0x46B6EF`) drops it while a modal UI is up and restores it afterwards.
`Device::LoadDisplayPreferences` (`0x439370`) copies the preferences into the
`RenderDevicePresentation` (`FullScreen` at `+0x0C`) that every device creation and
reset uses -- its callers are `Device::Init` (`0x43BB5B`), `StartupGraphicsEngine`
(`0x43AD3A`), `ChangePresentation` (`0x43A559`) and `ForceDisplayResolution`
(`0x43AA15`); `Render::UpdateFromPreferences` reaches it through `ChangePresentation`.
It ends:

```
0x4393E4  8A 0D 02 8B 81 00  mov  cl, byte ptr [0x818B02]  ; g_bAllowFullScreenMode
0x4393EA  84 C9              test cl, cl
0x4393EC  75 04              jne  0x4393F2                 ; allowed -> keep FullScreen
0x4393EE  C6 40 0C 00        mov  byte ptr [eax+0x0C], 0   ; presentation.FullScreen = 0
0x4393F2  B0 01              mov  al, 1
0x4393F4  C3                 ret
```

## The patch

One byte at RVA `0x393ED`: the JNE's displacement `04` -> `00`. Both outcomes then fall
through to the store, so every presentation is windowed. `Device::Init` derives its
window style from the same presentation (`0x43BB6B`: windowed = !(allowed &&
FullScreen)), so the window is created overlapped too. The preference byte `0x818B68`
is never written, so the player's `FullScreen=` is saved back unchanged. The other
reader of the allow flag, the Alt+Enter toggle in `Device::DoEventLoop` (`0x439EF1`),
flips the preference byte, but the next presentation is still windowed.

## Where it is implemented

- `bridge/src/windowed_policy.h` -- the byte signature (the displacement is the
  wildcard) and the pure, exhaustive scan (one match in the first `0x40000` bytes).
- `bridge/tools/windowed_patch.h` -- the Win32 applier used by the host
  (`MattekarHost.exe`) and `acinject.exe --launch` (the Decal path); it shares the image
  validation and the write/read-back of `bridge/tools/intro_skip.h`.
- `re/tools/frida/ac_intro_skip.py` (`force_windowed`) -- the same patch for
  `ac_login.py`'s plain launch; mirror-checked by `tools/harness/test_intro_skip.py`.

Timing and failure policy are the intro skip's: the process is created suspended and
patched before it runs (the device is created in `Device::Init`, long before the bridge
is injected at the character list), and an unrecognized build is left untouched and
logged (`[host] display mode: ...` in `MattekarHost.log`).
