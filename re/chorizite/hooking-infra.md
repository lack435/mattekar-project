# Chorizite Hooking Infrastructure

TECHNIQUE note: how Chorizite hooks acclient.exe -- mechanism types, signature scanning, Win32/D3D9 interop, and every active hooked address by file.

Source: `Chorizite.NativeClientBootstrapper/AcClient/_Hook.cs`, `Lib/SigScanner.cs`, `Lib/SigScanAttribute.cs`, `Lib/Native.cs`, `Lib/IDirect3D9.cs`, `Lib/IDirect3DDevice9.cs`, `Hooks/HookBase.cs`, `Hooks/ACClientHooks.cs`, `Hooks/ACClientDMHooks.cs`, `Hooks/DirectXHooks.cs`, `Hooks/NetHooks.cs`, `Hooks/ChatHooks.cs`, `Hooks/UIHooks.cs`

---

## 1. Hook Mechanism Types

### 1.1 `Hook` -- call-site patch (E8 rel32 rewrite)

File: `AcClient/_Hook.cs`

Patches the rel32 operand of a single `CALL` (opcode `0xE8` or `0xE9`) instruction at a known call-site address. Only the one call-site is redirected; the function prologue is untouched.

**Mechanics:**
1. `ReadCall(callLocation)` -- reads `*(int*)(callLocation+1) + callLocation + 5`; verifies opcode is `0xE8`/`0xE9`.
2. `PatchCall(callLocation, newPointer)` -- computes new rel32 = `newPointer - (callLocation + 5)`, calls `VirtualProtectEx` PAGE_EXECUTE_READWRITE, writes 4 bytes, restores protection.
3. Verify: `ReadCall` must equal the declared `Entrypoint` before setup is allowed.
4. `Remove()` restores original rel32.

**Key constraint:** needs the exact call-site VA, not just the function VA.

### 1.2 `MultiHook` -- same delegate over N call-sites

File: `AcClient/_Hook.cs`

Wraps multiple `Hook` instances sharing one `Entrypoint` and one `Delegate`. All call-sites point at the same target; all are patched atomically via `Setup`/`Remove`.

### 1.3 `VHook` -- vtable slot patch

File: `AcClient/_Hook.cs`

Patches a 4-byte function pointer inside a vtable (or any data pointer).

**Mechanics:**
1. `ReadVCall(vtbl_address)` -- reads `*(int*)vtbl_address`; compares to `Entrypoint`.
2. `PatchVCall(vtbl_address, newPointer)` -- calls `Hook.Write` (same `VirtualProtectEx` wrapper) on the 4-byte vtable slot.
3. `Remove()` restores original slot value.

**Key constraint:** needs the VA of the vtable slot itself, not the vtable base.

### 1.4 `HookBase.CreateHook` -- Reloaded.Hooks inline trampoline

File: `Hooks/HookBase.cs`

All `Hooks/*.cs` files use `HookBase.CreateHook<TFunction>`, which delegates to `ReloadedHooks.Instance.CreateHook<TFunction>(...).Activate()`. This uses **Reloaded.Hooks** (a proper inline-hook library with trampoline): it writes a JMP at the function entry point and generates a trampoline so `OriginalFunction` calls the real code. This is closer to our MinHook approach than the E8-patch `Hook` class.

Two overloads:
- `CreateHook(..., int address)` -- hook by known VA.
- `CreateHook(..., string pattern)` -- calls `SigScanner.Scan(pattern)` first to find VA at runtime.

---

## 2. Signature Scanner

File: `Lib/SigScanner.cs`

P/Invokes an external `SigScan.dll` with three exports:

| export | signature |
|---|---|
| `InitializeSigScan` | `(uint iPID, string szModule)` |
| `SigScan` | `(string Pattern, int Offset) -> UInt32` |
| `FinalizeSigScan` | `()` |

`SigScanner.Scan(pattern)`:
1. Gets `Process.GetCurrentProcess()` -- runs injected inside acclient.exe.
2. Calls `InitializeSigScan(pid, "acclient.exe")`.
3. Strips spaces from pattern string before passing to `SigScan`.
4. Returns raw VA as `uint`.

`SigScanAttribute` (`Lib/SigScanAttribute.cs`): a plain `[Attribute]` carrying a string pattern; used as metadata on generated bindings to annotate where a binding was found. Not processed automatically -- the pattern is a documentation hint.

---

## 3. Win32 / Native Interop

File: `Lib/Native.cs`

| API | purpose in Chorizite |
|---|---|
| `VirtualProtectEx` (kernel32) | Used by both `Hook.Write` and `Native.WriteProtected` to flip pages to `PAGE_EXECUTE_READWRITE (0x40)` before writing; restores old protect after. |
| `GetWindowLong` / `GetWindowLongPtr` (user32) | Read `GWL_WNDPROC` to find the current WndProc VA for hooking. Handles ANSI/Unicode and 32/64-bit variants. |
| `MessageBox`, clipboard APIs | Utility; not part of hooking path. |

`Native.WriteProtected<T>` is the generic protected-write primitive used by `ACClientHooks` to patch the `InactiveTimeBeforeLogout` double.

---

## 4. D3D9 Vtable Index Reference

Files: `Lib/IDirect3D9.cs`, `Lib/IDirect3DDevice9.cs`

Used to index into vtable for `VHook`-style or Reloaded-style device hooks. The relevant indices for EndScene hooking:

| method | vtable index |
|---|---|
| `BeginScene` | 41 |
| `EndScene` | 42 |
| `Reset` | 16 |
| `Present` | 17 |

`Direct3DDevice9Ex` extends with indices 119-133 (PresentEx etc.).

---

## 5. Hooked Functions by File

### 5.1 ACClientHooks.cs -- client lifecycle + DAT I/O

All hooks use `HookBase.CreateHook` (Reloaded.Hooks inline trampoline), thiscall unless noted.

| function | VA | RVA | conv | purpose |
|---|---|---|---|---|
| `Client::Cleanup` | 0x004118D0 | 0x0118D0 | thiscall | Fires `HandleShutdown` before original; graceful teardown. |
| `Client::IsAlreadyRunning` | 0x004122A0 | 0x0122A0 | thiscall (stdcall impl) | Always returns 0 -- allows multiple instances. |
| `CLBlockAllocator::OpenDataFile` | 0x00675920 | 0x275920 | thiscall | ORs `open_flags_l |= 4` -- enables additional DAT open mode. |
| `UIFlow::UseNewMode` | 0x00479AA0 | 0x079AA0 | thiscall | Fires `_OnScreenChanged` event after mode transition. |
| `DiskController::LoadDataEx` | 0x00671B60 | 0x271B60 | thiscall | DAT decompression intercept (currently pass-through). |

**Disabled (commented out):** `DiskController::Decompress` (0x00671A20), `AsyncCache::LoadData` (0x004177A0), several `CRegionDesc` hooks, `AsyncCache::SerializeFromCachePack`.

**Global patched directly:**

| name | VA | RVA | type | note |
|---|---|---|---|---|
| `InactiveTimeBeforeLogout` | 0x007CEB70 | 0x3CEB70 | `double` | Set to `+Infinity` to disable idle logout. |

### 5.2 ACClientDMHooks.cs -- network (datagram/Winsock, alternate IAT)

Hooks Winsock `sendto`/`recvfrom` via IAT pointers stored in acclient's data section. The hook target is **dereferenced** from the pointer table at init time (`*(int*)0x00630644`).

| function | IAT pointer VA | IAT pointer RVA | conv | purpose |
|---|---|---|---|---|
| `sendto` (ws2_32) | 0x00630644 | 0x230644 | stdcall | C2S packet capture; passes bytes to `PacketReader.HandleC2SPacket`. |
| `recvfrom` (ws2_32) | 0x0063063C | 0x23063C | stdcall | S2C packet capture; passes bytes to `PacketReader.HandleS2CPacket`. |

Note: This file appears to be an older/parallel network hook to `NetHooks.cs` (different IAT addresses).

### 5.3 DirectXHooks.cs -- rendering + WndProc

Two hooks found by **signature scan** (pattern strings passed to `HookBase.CreateHook`), plus a dynamic WndProc hook installed after the first display mode change.

| function | address | RVA | conv | find method | purpose |
|---|---|---|---|---|---|
| `RenderDeviceD3D::EndScene` | sig: `"## 56 8B F1 8A 86 AC 00 00 00 84 C0 74 16"` | runtime | thiscall | SigScan | Drives Chorizite's `Render2D()` overlay; skips first 60 frames. |
| `RenderDeviceD3D::OnDeviceDisplayModeChange` | sig: `"## 83 EC 10 53 56 57 8B F1 E8 ?? ?? ?? ?? 8B CE"` | runtime | thiscall | SigScan | Reset handling; also installs WndProc hook + extracts D3D device on first call. |
| WndProc | `*(GWL_WNDPROC)` at runtime | -- | stdcall | `GetWindowLong(HWND, GWL_WNDPROC)` | Input message intercept. |

**Globals read directly:**

| name | VA | RVA | type | note |
|---|---|---|---|---|
| AC window HWND | 0x008381A4 | 0x4381A4 | `int*` | Static window handle. |
| D3D device ptr | `a + 1128` (RenderDeviceD3D field) | -- | `int` | Extracted from `this+1128` of RenderDeviceD3D at first OnDeviceDisplayModeChange. |

**`[FunctionHookOptions(PreferRelativeJump = true)]`** is set on both D3D hooks -- tells Reloaded.Hooks to prefer a 5-byte relative JMP if the hook target is within +/-2 GB.

### 5.4 NetHooks.cs -- network (Winsock, alternate IAT)

Same pattern as ACClientDMHooks but different IAT addresses; likely the newer/canonical network hook.

| function | IAT pointer VA | IAT pointer RVA | conv | purpose |
|---|---|---|---|---|
| `sendto` (ws2_32) | 0x007935A4 | 0x3935A4 | stdcall | C2S packet -> `HandleC2SPacketData`. |
| `recvfrom` (ws2_32) | 0x007935AC | 0x3935AC | stdcall | S2C packet -> `HandleS2CPacketData`. |

### 5.5 ChatHooks.cs -- chat text + commands

| function | VA | RVA | conv | purpose |
|---|---|---|---|---|
| `ClientSystem::AddTextToScroll` | 0x005649F0 | 0x1649F0 | thiscall | Intercepts inbound chat; fires `HandleChatTextAdded`; supports eat. |
| `ClientCommunicationSystem::OnChatCommand` | 0x005821A0 | 0x1821A0 | thiscall | Intercepts typed commands; fires `HandleChatTextInput`; supports eat. |
| `ClientCommunicationSystem::InitializeCommands` | 0x005827F0 | 0x1827F0 | thiscall | Captures `this` pointer as static `ClientCommunicationSystem*`. |

### 5.6 UIHooks.cs -- UI interaction

| function | VA | RVA | conv | purpose |
|---|---|---|---|---|
| `UIElementManager::StartTooltip` | 0x0045DF70 | 0x05DF70 | thiscall | Fires `HandleShowTooltip` with hovered object id + icon. |
| `UIElementManager::ResetTooltip` | 0x0045C440 | 0x05C440 | thiscall | Pass-through with error guard. |
| `UIElementManager::CheckTooltip` | 0x0045B7C0 | 0x05B7C0 | thiscall | Detects tooltip disappearance; fires `HandleHideTooltip`. |
| `UIElementManager::StartDragandDrop` | 0x0045E120 | 0x05E120 | thiscall | Fires `HandleGameObjectDragStart`; supports eat. |
| `UIElementManager::SetCursor` | 0x0045A910 | 0x05A910 | thiscall | Cursor DID override logic. |
| `UIElement::CatchDroppedItem` | 0x00461860 | 0x061860 | thiscall | Fires `HandleGameObjectDragEnd`; supports eat. |
| `UIElement::SetVisible` | 0x00462390 | 0x062390 | thiscall | Intercepts Indicators panel visibility; fires show/hide events. |
| `gmFloatyIndicatorsUI::UpdateLockedStatus` | 0x004D3C20 | 0x0D3C20 | thiscall | Fires `HandleLockUI`. |

**Disabled (commented out):** `ACCWeenieObject::SetSelectedObject` (0x0058D110).

**Direct call (not hooked, used inline):**

| function | VA | RVA | conv | purpose |
|---|---|---|---|---|
| `UIElement::GetFirstChildElement` | 0x00464110 | 0x064110 | thiscall | Used to walk UI tree to find hovered object ID; called as raw function pointer. |

---

## 6. Contrast: Chorizite vs. Our MinHook Approach

| aspect | Chorizite (Reloaded.Hooks) | acbridge.dll (MinHook) |
|---|---|---|
| mechanism | Inline JMP at function entry + trampoline allocation | Inline JMP at function entry + trampoline (MinHook does the same thing) |
| call-site patch (`Hook`/`E8` class) | Also available for single call-site rewrites | Not used |
| vtable patch (`VHook`) | Available | Not used |
| EndScene hook | Hooks `RenderDeviceD3D::EndScene` (AC wrapper) via SigScan | Inline-hooks the actual D3D9 device `EndScene` directly |
| target discovery | Known VA or SigScan at startup | Fixed RVA (no ASLR; constant across launches) |
| language | C# / P/Invoke; runs injected as managed CLR inside acclient.exe | C++; compiled to x86 DLL, injected via Frida |
| trampoline | Reloaded.Hooks allocates trampoline; original callable via `OriginalFunction` | MinHook allocates trampoline |
| network intercept | IAT pointer dereference (two different pointer tables seen) | Not currently done |

**Key difference for EndScene:** Chorizite hooks `RenderDeviceD3D::EndScene` (the AC-internal render manager method, found by byte-pattern scan) rather than the D3D9 COM vtable slot. Our bridge hooks the D3D9 device vtable `EndScene` entry directly. Both fire once per rendered frame. Chorizite's approach is more robust to D3D device recreation; ours is independent of AC internals.

---

## Notes / Gotchas

- **Two separate network IAT hook tables** exist: `ACClientDMHooks` uses `0x00630644`/`0x0063063C`; `NetHooks` uses `0x007935A4`/`0x007935AC`. These are different IAT slots in different sections -- Chorizite appears to have evolved from one to the other. Only one should be active at a time; the DM variant feeds a `PacketReader` pipeline while the plain `NetHooks` passes raw bytes to the backend. Check which is actually `Init()`-ed in the bootstrapper startup sequence before using either address.
- **`InactiveTimeBeforeLogout` at 0x007CEB70 (RVA 0x3CEB70)** is a `double` in a writable data section. Patching to `+Infinity` suppresses the server-side idle logout. Useful for automated test sessions.
- **WndProc hook is dynamic**: installed inside the first `OnDeviceDisplayModeChange` callback, not at startup. The WndProc VA is read from `GetWindowLong(HWND, GWL_WNDPROC)` -- it may be wrapped by AC's own subclassing.
- **D3D device pointer at `RenderDeviceD3D + 1128` (0x468 bytes)**: this offset has a `// TODO: fix` comment in the source. Do not treat it as stable without independent verification.
- **`SigScan.dll`** is a separate native DLL that must be present alongside the managed bootstrapper. The patterns use `??` for wildcard bytes; spaces are stripped before passing to the DLL.
- The `Hook`/`VHook`/`MultiHook` classes in `_Hook.cs` are a **lightweight hand-rolled** alternative to Reloaded.Hooks used for call-site patching. The `Hooks/*.cs` files all use Reloaded.Hooks via `HookBase.CreateHook` instead.
