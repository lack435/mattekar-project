// use.js -- verify object selection & use by calling the client's own use path.
//
// Chain (re/offsets/object-selection-use.md; static-verified on-disk 2026-07-02):
//   ACCWeenieObject::SetSelectedObject(iid, reselect)  0x0058D110  __cdecl
//   ItemHolder::UseObject(iid, 0, 0)                   0x005898B0  __cdecl
//     -> client gating -> CM_Inventory::Event_UseEvent -> GameAction 0x0036 (Use)
//     -> the SERVER does move-to + door motion + UseDone.
// Selection readout: selected-object-iid global at 0x00871E54 (written by
// SetSelectedObject), so select success is verifiable without the server.
//
//   EndScene  d3d9.dll, resolved AT RUN TIME (device-free via `Inject.dll!EndSceneO`
//             when Decal is loaded -- ADR 0008 B0(a) -- else throwaway HAL device ->
//             vtbl[42]) -- per-frame, MAIN THREAD; queued calls run here.
//             Never hardcode its RVA: d3d9.dll is a system dll and Windows Update moves
//             it. See _endscene.js, which is where that resolver and its whole rationale
//             now live -- this file includes it rather than carrying a copy.
'use strict';
const m = Process.getModuleByName('acclient.exe');
// Examine/identify (v19 EXAMINE verb): ClientUISystem::ExamineObject(iid) is a THISCALL
// on the UI-system singleton returned by GetUISystem (cdecl). It sends
// CM_Examine::SendNotice_ExamineObject -- the appraise/identify request that sets the
// player's CurrentAppraisalTarget SERVER-side, which is what ACE's "last appraised"
// commands act on. Same call chain the bridge's EXAMINE verb uses (input_apply.cpp).
const RVA = { SetSelectedObject: 0x18D110, ItemHolderUseObject: 0x1898B0,
              GetWeenieObject: 0x1583F0, GetUISystem: 0x164D30, ExamineObject: 0x1657B0 };
const SELECTED_IID = m.base.add(0x471E54);

const fSetSelected = new NativeFunction(m.base.add(RVA.SetSelectedObject),
  'void', ['uint32', 'int'], 'mscdecl');
const fUseObject = new NativeFunction(m.base.add(RVA.ItemHolderUseObject),
  'void', ['uint32', 'uint32', 'uint32'], 'mscdecl');
const fGetWeenie = new NativeFunction(m.base.add(RVA.GetWeenieObject),
  'pointer', ['uint32'], 'mscdecl');
const fGetUISystem = new NativeFunction(m.base.add(RVA.GetUISystem),
  'pointer', [], 'mscdecl');
const fExamineObject = new NativeFunction(m.base.add(RVA.ExamineObject),
  'void', ['pointer', 'uint32'], 'thiscall');  // (this=UISystem, iid)

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard, and the incident.
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no pump,
// honest error, live client.
// #include _endscene.js

// main-thread call queue, drained inside EndScene (game functions must run there)
const g_pending = [];
// null once the pump is live; otherwise why we refused to install it.
let g_pumpError = 'EndScene not resolved';
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  // The module-range part of that check is the load-bearing guard: it rejects an address
  // that is not in d3d9.dll at all -- e.g. a plugin's detour sitting in vtbl[42] -- which
  // we must never hook. Correctness rests on RESOLVING rather than guessing an RVA.
  const es = resolveEndScene();
  Interceptor.attach(es, { onEnter() { while (g_pending.length) { const j = g_pending.shift();
    try { j(); } catch (e) { send({ type: 'callerr', msg: '' + e }); } } } });
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: es.toString(), rva: endSceneRva(es) });
} catch (e) {
  // No fallback RVA on purpose: a guessed address is what broke this in the first place.
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}
function onMain(fn) {
  return new Promise((res, rej) => {
    // Without a pump nothing drains this queue, so the caller would block until its
    // watchdog fired and then be told the client "is not rendering" -- a misdiagnosis.
    if (g_pumpError !== null) { rej(new Error('no main-thread pump: ' + g_pumpError)); return; }
    g_pending.push(() => res(fn()));
  });
}

rpc.exports = {
  // hex prologues so the py side can sanity-check the addresses point at real code
  prologues: () => { const out = {};
    for (const k in RVA) { const b = new Uint8Array(m.base.add(RVA[k]).readByteArray(8));
      out[k] = Array.from(b).map((x) => ('0' + x.toString(16)).slice(-2)).join(' '); }
    return out; },
  selectedIid: () => SELECTED_IID.readU32(),
  // does the iid resolve to a live weenie? (null pointer = unknown object)
  weenie: (iid) => onMain(() => fGetWeenie(iid >>> 0).toString()),
  select: (iid) => onMain(() => { fSetSelected(iid >>> 0, 0); return SELECTED_IID.readU32(); }),
  use: (iid) => onMain(() => { fUseObject(iid >>> 0, 0, 0); return true; }),
  // Retail EXAMINE = select + identify: sets the server-side CurrentAppraisalTarget so
  // ACE's "last appraised" commands (modifyvital, getproperty, ...) act on this object.
  examine: (iid) => onMain(() => {
    fSetSelected(iid >>> 0, 0);
    const ui = fGetUISystem();
    if (ui.isNull()) throw new Error('UI system singleton is null (not in-world?)');
    fExamineObject(ui, iid >>> 0);
    return SELECTED_IID.readU32();
  }),
};
send({ type: 'ready', selected: SELECTED_IID.readU32() });
