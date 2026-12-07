// decal_hook_topology.js -- map the EndScene hook chain (ADR 0008 B0(a) blocker).
//
// The bridge's EndScene MinHook suppresses Decal's overlay rendering. To fix the
// chaining we need the actual topology, read-only (NO new hooks):
//   - the shared d3d9!EndScene code address (resolved at run time via _endscene.js, like
//     present_hook.cpp / cam_probe.js) and the bytes/disasm there -- is it inline
//     -patched, and does the jump land in acbridge (our MinHook) or Inject.dll (Decal)?
//   - Decal's saved originals: Inject.dll exports EndSceneO/BeginSceneO as data
//     pointers; reading them shows what Decal calls to "pass through", and whether
//     that points at the real function, a Decal trampoline, or our patch.
// Together these say who is outermost and why our trampoline skips Decal's detour.
'use strict';

// NEVER hardcode a d3d9.dll RVA here -- resolve it at run time. That rule, the Decal
// guard that comes with it (ADR 0008 B0(a)), and the incident that taught us both now
// live in ONE place: _endscene.js, which the line below pulls in. It defines
// resolveEndScene(), getEndSceneAddr(), endSceneLooksSane() and endSceneRva().
//
// This probe used to carry its own resolver with a FALLBACK_ENDSCENE_RVA of 0x666d0.
// That address is now MID-function (Windows Update moved d3d9.dll), so the fallback is
// gone entirely -- and it mattered most HERE: this probe reports the bytes/disasm at the
// address it resolves, so a guessed one would have described a completely unrelated
// stretch of d3d9 code as "the EndScene hook chain". The local copy also predated the
// Decal guard, so it created a throwaway device even when Decal was loaded -- which
// blanks Virindi's overlay, i.e. this probe perturbed the very topology it measures.
// The shared resolver goes device-free under Decal (via Inject.dll!EndSceneO).
//
// If a loader does not substitute this marker, the line stays a comment, resolveEndScene
// is undefined, and main()'s try/catch below reports a `pump` failure -- nothing is
// reported at a guessed address.
// #include _endscene.js

function modOf(p) {
  try { const m = Process.findModuleByAddress(p); return m ? (m.name + '+0x' + p.sub(m.base).toString(16)) : ('?@' + p); }
  catch (e) { return '?@' + p; }
}
function hex(p, n) {
  try { return Array.from(new Uint8Array(p.readByteArray(n))).map(b => ('0' + (b & 0xff).toString(16)).slice(-2)).join(' '); }
  catch (e) { return '<read err>'; }
}
function disasm(p, n) {
  const out = [];
  let a = p;
  for (let i = 0; i < n; i++) {
    try { const ins = Instruction.parse(a); out.push(a + '  ' + ins.mnemonic + ' ' + ins.opStr + '   [' + modOf(a) + ']'); a = ins.next; }
    catch (e) { out.push(a + ' <parse err>'); break; }
  }
  return out;
}

function main() {
  const d3d9 = Process.getModuleByName('d3d9.dll');
  let E = null;
  try {
    // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
    E = resolveEndScene();
  } catch (e) {
    // No fallback RVA: disassembling a guessed address would be a fabricated topology
    // report, which is worse than no report at all.
    send({ type: 'pump', ok: false, error: String(e && e.message ? e.message : e) });
    return;
  }
  // Which branch the shared resolver took -- mirrors its own Decal test.
  const how = Process.findModuleByName('Inject.dll') !== null ? 'decal-saved' : 'throwaway-device';

  send({ type: 'endscene', how, addr: E.toString(), mod: modOf(E), rva: E.sub(d3d9.base).toString(16),
         bytes: hex(E, 16), disasm: disasm(E, 5) });

  // If E's first instruction is a jmp, chase it one hop and disasm the target too.
  try {
    const ins = Instruction.parse(E);
    if (ins.mnemonic === 'jmp') {
      const tgt = ptr(ins.opStr);
      if (!tgt.isNull()) send({ type: 'jmptarget', from: E.toString(), to: tgt.toString(), mod: modOf(tgt), disasm: disasm(tgt, 6) });
    }
  } catch (e) {}

  // Decal's saved originals (exported data pointers in Inject.dll).
  try {
    const inj = Process.getModuleByName('Inject.dll');
    for (const nm of ['EndSceneO', 'BeginSceneO']) {
      try {
        const e = inj.getExportByName(nm);
        const val = e.readPointer();
        send({ type: 'decalSaved', name: nm, exportAddr: e.toString(), ptr: val.toString(),
               ptrMod: modOf(val), disasm: disasm(val, 5) });
      } catch (e2) { send({ type: 'info', note: nm + ': ' + e2 }); }
    }
  } catch (e) { send({ type: 'info', note: 'Inject.dll not found: ' + e }); }

  const mods = {};
  for (const nm of ['d3d9.dll', 'Inject.dll', 'acbridge.dll', 'decalrender.dll']) {
    try { const m = Process.getModuleByName(nm); mods[nm] = m.base + ' .. ' + m.base.add(m.size) + ' (size 0x' + m.size.toString(16) + ')'; }
    catch (e) { mods[nm] = '(not loaded)'; }
  }
  send({ type: 'mods', mods });
}

try { main(); } catch (e) { send({ type: 'fatal', msg: '' + e }); }
