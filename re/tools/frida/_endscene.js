// _endscene.js -- the ONE d3d9!EndScene resolver. Do not copy this code into a script;
// include it.
//
// This file is not loadable on its own. A script that needs the resolver puts the line
//
//     // #include _endscene.js
//
// at its top level (after 'use strict'), and the loader -- mcp/frida_actions.py or
// re/tools/frida/_load.py -- substitutes this file's text in place of that line. There is
// no module system here: Frida scripts are loaded verbatim as source text, so textual
// inclusion is the mechanism.
//
// WHY THIS FILE EXISTS
//
// NEVER hardcode a d3d9.dll RVA. d3d9.dll is a SYSTEM dll and Windows Update moves its
// internals: the 0x666D0 that eleven scripts used to trust drifted to 0x66720 on this
// machine (2026-07-16), and 0x666D0 now lands in the MIDDLE of a different d3d9 function
// (`mov ecx,[edx+0x2eb4]` -- registers already live, plainly not an entry point).
// Interceptor.replaceFast there wrote a jmp over live mid-function code, so the next frame
// entered a stdcall callback with a stack frame that was never built for it, and the
// callback's `ret` unwound into garbage -- killing acclient.exe on the spot. That is why
// list_spellbook, a read-only spellbook walk, was reliably crashing the client (PR #295).
//
// Note the asymmetry that hid this: Interceptor.attach at a bad address SURVIVES (Frida
// saves/restores the full CPU context and returns to the original code), so the attach-
// based drivers only misbehaved. replaceFast REPLACES -- control never returns to the
// original code -- so a bad address is unconditionally fatal.
//
// The resolver was then duplicated into ~14 files, which is what this file undoes: the
// next d3d9/Decal lesson has exactly one place to land.
//
// FAIL-SAFE CONTRACT
//
// If a loader does not substitute the marker, the marker stays an ordinary comment, the
// names below are never defined, and the including script's resolve step throws a
// ReferenceError. Every caller must run getEndSceneAddr() inside the try/catch that sets
// its g_pumpError, so a missing include degrades to "no hook installed, main-thread
// exports reject with a clear reason" -- never to a patch at a guessed address. That is
// the same fail-safe path a genuine resolve failure takes. Do NOT add a fallback RVA and
// do NOT stub these functions when the include is missing: a loud absence is the point.
//
// USE resolveEndScene(). It is the entry point: it adds the retry CreateDevice needs over
// RDP and the endSceneLooksSane() check on top of getEndSceneAddr(). The lower-level
// getEndSceneAddr / endSceneLooksSane / endSceneRva are public for the odd caller that
// needs them, but a script that resolves an address and patches it should go through
// resolveEndScene rather than reassemble those parts itself.
//
// NAMING: the public names are getEndSceneAddr, endSceneLooksSane, resolveEndScene and
// endSceneRva. Everything else is _es_-prefixed, because this text lands at the top level
// of scripts that already declare their own `d3d9`, `PSZ`, `_exp` and `_vfn`, and a
// duplicate top-level declaration is a SyntaxError that would take the whole script down.

// Lazily resolved and cached: this text is included at top level, and a script that gets
// loaded before d3d9.dll is mapped must not die on the include itself -- it should reach
// its own try/catch and report a resolve failure like any other.
let _es_d3d9_mod = null;
function _es_d3d9() {
  if (_es_d3d9_mod === null) _es_d3d9_mod = Process.getModuleByName('d3d9.dll');
  return _es_d3d9_mod;
}

const _ES_PSZ = Process.pointerSize;
const _ES_SDK_VERSION = 32;
const _ES_V9_CREATEDEVICE = 16;
const _ES_V_ENDSCENE = 42;
const _ES_V_RELEASE = 2;

function _es_exp(mod, name) { return Process.getModuleByName(mod).getExportByName(name); }
function _es_vfn(obj, idx, ret, args) {
  return new NativeFunction(obj.readPointer().add(idx * _ES_PSZ).readPointer(), ret, args, 'stdcall');
}

function _es_addrInD3d9(p) {
  if (p === null || p.isNull()) return false;
  const rel = p.sub(_es_d3d9().base).toInt32();
  return rel >= 0 && rel < _es_d3d9().size;
}

// Resolve the real d3d9!EndScene from a device-creation-hooking plugin's saved original,
// WITHOUT creating a device. Decal saves it as the data export `Inject.dll!EndSceneO`.
// Mirrors present_hook.cpp's PluginSavedEndScene(). Returns null if unresolvable.
function _es_pluginSavedEndScene() {
  const inj = Process.findModuleByName('Inject.dll');  // Decal's injected payload
  if (inj === null) return null;
  let slot = null;
  try { slot = inj.findExportByName('EndSceneO'); } catch (e) { return null; }
  if (slot === null || slot.isNull()) return null;
  let saved;
  try { saved = slot.readPointer(); } catch (e) { return null; }
  return _es_addrInD3d9(saved) ? saved : null;
}

// Replicate present_hook.cpp's GetEndSceneAddr() -- INCLUDING its Decal guard, which is
// the part that took an incident to learn (ADR 0008 B0(a)).
//
// Creating a throwaway HAL device is NOT safe when a device-creation-hooking plugin
// (Decal) is loaded: Decal retargets its renderer onto our short-lived device, we then
// release it, and Virindi's overlay blanks. Worse, a device-creating geometry probe in
// this very directory has already CRASHED the client with the bridge injected. So when
// Decal is present we resolve device-free via its saved original and FAIL if that does
// not resolve -- never falling back to device creation, which would re-arm the bug.
function getEndSceneAddr() {
  if (Process.findModuleByName('Inject.dll') !== null) {  // Decal present -> device-free ONLY
    const real = _es_pluginSavedEndScene();
    if (real === null) {
      throw new Error('Decal present but Inject.dll!EndSceneO unresolved; refusing to ' +
                      'create a device (would blank the overlay -- ADR 0008 B0(a))');
    }
    return real;
  }

  const Direct3DCreate9 = new NativeFunction(_es_exp('d3d9.dll', 'Direct3DCreate9'), 'pointer', ['uint'], 'stdcall');
  const GetModuleHandleW = new NativeFunction(_es_exp('kernel32.dll', 'GetModuleHandleW'), 'pointer', ['pointer'], 'stdcall');
  const CreateWindowExW = new NativeFunction(_es_exp('user32.dll', 'CreateWindowExW'), 'pointer',
    ['uint32', 'pointer', 'pointer', 'uint32', 'int', 'int', 'int', 'int', 'pointer', 'pointer', 'pointer', 'pointer'], 'stdcall');
  const DestroyWindow = new NativeFunction(_es_exp('user32.dll', 'DestroyWindow'), 'int', ['pointer'], 'stdcall');
  const NIL = ptr(0);

  // try/finally: any throw between the window/device creation and the releases (a bad
  // vtable read builds a NativeFunction on an unreadable pointer and throws) would
  // otherwise leak an IDirect3D9 and an HWND -- 3x per load, thanks to the retry loop.
  let d3d = null, hwnd = null, dev = null, addr = null, hr = -1;
  try {
    d3d = Direct3DCreate9(_ES_SDK_VERSION);
    if (d3d.isNull()) throw new Error('Direct3DCreate9 failed');
    hwnd = CreateWindowExW(0, Memory.allocUtf16String('STATIC'), Memory.allocUtf16String('acendscene'),
      0, 0, 0, 1, 1, NIL, NIL, GetModuleHandleW(NIL), NIL);
    const pp = Memory.alloc(64);
    for (let i = 0; i < 64; i += 4) pp.add(i).writeU32(0);
    pp.add(8).writeU32(0);          // BackBufferFormat = D3DFMT_UNKNOWN
    pp.add(24).writeU32(1);         // SwapEffect = D3DSWAPEFFECT_DISCARD
    pp.add(28).writePointer(hwnd);  // hDeviceWindow
    pp.add(32).writeU32(1);         // Windowed = TRUE
    const CreateDevice = _es_vfn(d3d, _ES_V9_CREATEDEVICE, 'int',
      ['pointer', 'uint', 'uint', 'pointer', 'uint', 'pointer', 'pointer']);
    const ppDev = Memory.alloc(_ES_PSZ);
    // HAL only -- must match the game's device so EndScene's address is the same code.
    hr = CreateDevice(d3d, 0, 1, hwnd, 0x20 /*SOFTWARE_VP*/ | 0x4 /*MULTITHREADED*/, pp, ppDev);
    if (hr === 0) {
      dev = ppDev.readPointer();
      addr = dev.readPointer().add(_ES_V_ENDSCENE * _ES_PSZ).readPointer();
    }
  } finally {
    try { if (dev !== null && !dev.isNull()) _es_vfn(dev, _ES_V_RELEASE, 'uint', ['pointer'])(dev); } catch (e) {}
    try { if (d3d !== null && !d3d.isNull()) _es_vfn(d3d, _ES_V_RELEASE, 'uint', ['pointer'])(d3d); } catch (e) {}
    try { if (hwnd !== null && !hwnd.isNull()) DestroyWindow(hwnd); } catch (e) {}
  }
  if (!addr) throw new Error('CreateDevice failed hr=0x' + (hr >>> 0).toString(16));
  // No known plugin, but if SOMETHING still hooked the slot (e.g. another overlay we do
  // not recognize), do not hand back its detour -- fail instead. present_hook.cpp does
  // exactly this at the end of its non-Decal branch, and keeping it HERE (rather than
  // only in resolveEndScene's endSceneLooksSane call) means a direct getEndSceneAddr
  // caller cannot end up inline-patching a foreign detour.
  if (!_es_addrInD3d9(addr)) {
    throw new Error('vtbl[42] (' + addr + ') is hooked by an unrecognized module; ' +
                    'refusing to hand back a foreign detour');
  }
  return addr;
}

// Last line of defence before an inline patch. Be clear about what this does and does NOT
// buy, because it is easy to over-trust:
//   - The MODULE-RANGE check is the load-bearing one. It catches an address that is not
//     in d3d9.dll at all -- e.g. a plugin's detour sitting in vtbl[42] -- which we must
//     never patch (it breaks that plugin's overlay).
//   - The first-byte check is WEAK. It only rejects padding (0x00), int3 fill (0xCC) and
//     0xFF. It would NOT have caught the bug this file exists to fix: the stale 0x666d0
//     decodes to `8b 8a b4 2e 00 00`, and 0x8b sails straight through. It cannot tell a
//     function entry from mid-function code.
// Correctness rests on RESOLVING the address rather than guessing it; this is only cheap
// defence-in-depth on top of that. 0xE9 is expected and healthy -- it is the bridge's own
// MinHook trampoline on the real EndScene, which Frida relocates correctly.
// Returns null when the address looks sane, else a human-readable reason to refuse it.
function endSceneLooksSane(addr) {
  if (addr === null || addr.isNull()) return 'null address';
  if (!_es_addrInD3d9(addr)) return 'outside d3d9.dll (a plugin detour? refusing to patch)';
  let b0;
  try { b0 = addr.readU8(); } catch (e) { return 'unreadable: ' + e; }
  if (b0 === 0x00 || b0 === 0xCC || b0 === 0xFF) {
    return 'padding/int3, not a function entry (first byte 0x' + b0.toString(16) + ')';
  }
  return null;  // sane
}

// Resolve + sanity-check, with the retry every caller was open-coding: CreateDevice is
// flaky over RDP / during a device reset but usually works on retry. Throws with the last
// underlying reason if it never resolves -- callers catch this into their g_pumpError.
function resolveEndScene() {
  let addr = null, lastErr = null;
  for (let i = 0; i < 3 && addr === null; i++) {
    try { addr = getEndSceneAddr(); } catch (e) { lastErr = String(e); }
  }
  if (addr === null) throw new Error('could not resolve EndScene: ' + lastErr);
  const bad = endSceneLooksSane(addr);
  if (bad) throw new Error('resolved EndScene ' + addr + ' rejected: ' + bad);
  return addr;
}

// d3d9-relative RVA of a resolved address, for the `pump` event every script sends.
function endSceneRva(addr) {
  return '0x' + addr.sub(_es_d3d9().base).toString(16);
}
