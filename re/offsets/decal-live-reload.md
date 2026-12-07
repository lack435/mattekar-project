# Decal live-reload contract

Layout facts for `Inject.dll` 2.9.8.3 that `bridge/src/overlay_capture.cpp`
checks before it will hot-reload the bridge under Decal. They are compatibility
facts for that one build, not a general Decal ABI: any other layout keeps bridge
updates on the graceful client-restart path.

## Layout

- PE `SizeOfImage`: `0x6b000`.
- `HookVTable` RVA: `0x34520`; its two exits use plain `RET` at function
  offsets `0x5a` and `0x63`, so the four arguments are caller-cleaned (`__cdecl`).
- `UnhookVTable` RVA: `0x344c0`; its exit uses plain `RET` at function offset
  `0x51`.
- Exported `EndSceneO` data RVA: `0x56b1c`.
- The saved Reset target is the adjacent pointer at RVA `0x56b18`.
- The plugin EndScene and Reset detours are at RVAs `0x33ca0` and `0x33b60`.
- Before the bridge overlay wrapper is installed, device slots 42 and 16 point
  at those plugin detours. The saved targets point into `d3d9.dll`.
- With overlay capture active, slots 42, 34, and 16 point into `acbridge.dll`;
  `EndSceneO` and the adjacent Reset target still point into `d3d9.dll`.

`re/tools/frida/decal_reload_contract_probe.js` (one-off probe runner) records the
loaded module, helper signatures and exits, saved targets, and current
device-vtable owners without writing client state. It attaches only to the plugin
EndScene detour (RVA `0x33ca0`); do not stack another inline hook on the
bridge-patched `d3d9!EndScene` entry.

## Unload rule

Only EndScene is temporarily detached for the render-thread proof. Reset stays
plugin-owned throughout the fence. Saved-target repair is a compare-and-swap
that changes a pointer only when it equals the bridge's own wrapper. A foreign
owner or any signature/layout mismatch refuses unload before `FreeLibrary`.
