// portalspace_vdst_endscene_probe.js -- the design gate for driving UE's exit warp from acclient's own
// FOV. Poll SmartBox's view-distance override fields FROM ENDSCENE, across the WHOLE transition.
//
// Established so far (portalspace_collapse_probe.js, portalspace_fov_field_probe.js):
//  - acclient's portal collapse is a projection FOV ramp INSIDE portal space ending at CM_OFF, so CM_OFF
//    is the MIDPOINT of the client's exit -- ADR 0012 P2 treats it as the START, which is the bug.
//  - The ramp is NOT visible in D3D at EndScene: GetTransform(PROJECTION) there stays pinned at the
//    normal world projection all the way through (the creature-mode projection is bound transiently
//    inside CreatureMode_Render). So the bridge cannot read the FOV from D3D.
//  - The driver is SmartBox::m_fViewDistFOV (+0xC4): it EQUALS the bound cot term exactly, sample for
//    sample, with m_bUseViewDistance (+0xC8) flipping 0->1 as the collapse starts. Both are plain struct
//    fields, so they should not share the projection's staleness -- but "should not" is exactly the kind
//    of assumption that has cost this feature three wrong turns, so it gets measured.
//
// Three questions, one recall:
//  1. READ SITE. Are the fields live at ENDSCENE? The bridge polls there (it already reads
//     SmartBox.creature_mode at +0xBC on that tick). If they are stale here the whole approach dies and
//     we are back to hooking the tunnel draw.
//  2. SPAN. Does m_fViewDistFOV keep ramping AFTER CM_OFF? SmartBox_GetOverrideFovDistance returns this
//     same field when the override is on, and per the RE reference that is the WORLD's FOV source -- so
//     one field may drive the collapse AND the ~990 ms world uncollapse, i.e. the entire arc across the
//     cut. If so UE needs no durations and no edges at all: Warp = 1 - vdst/cot_normal, always.
//     The prior probe read inside CreatureMode_Render, which stops being called at CM_OFF, so it was
//     structurally blind to this half. An EndScene poll is not.
//  3. TEARDOWN. When does m_bUseViewDistance clear? That is the honest "transition over" signal, and it
//     tells UE when to stop driving warp rather than guessing a duration.
//
// Emits on change only, plus the rnm/portal-state transition (CM_OFF) for alignment. `rnm` is included
// per sample so each row is self-locating: rnm==0 is portal space, rnm>0 is the world.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RENDER_NORMAL_MODE = 0x053B40;
const SMARTBOX_GLOBAL    = 0x43DA58;   // DAT_0083da58 -- SmartBox* (note: ADR 0012 claims no such global)
const SB_CREATURE_MODE = 0xBC;
const SB_GAME_FOV      = 0xC0;
const SB_VDIST_FOV     = 0xC4;
const SB_USE_VDIST     = 0xC8;
const TELE_LIFESTONE = 0x2A29B0;
const fTeleLife = new NativeFunction(m.base.add(TELE_LIFESTONE), 'bool', [], 'mscdecl');

const r4 = (x) => Math.round(x * 1e4) / 1e4;
const t0 = Date.now();
let fr_rnm = 0;
Interceptor.attach(m.base.add(RENDER_NORMAL_MODE), { onEnter() { fr_rnm++; } });

let installed = false, frame = 0, firedFrame = -1, lastKey = null, lastInPortal = false;

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA.
// #include _endscene.js

let fOrig = null;
const cb = new NativeCallback(function (dev) {
  if (!installed) { installed = true; send({ type: 'installed' }); }
  if (installed && firedFrame < 0 && frame === 10) {
    firedFrame = frame;
    try { const ok = !!fTeleLife(); send({ type: 'fired', dest: 'lifestone', ok }); } catch (e) { send({ type: 'fireerr', e: String(e) }); }
  }

  // THE MEASUREMENT: read the SmartBox fields from EndScene -- the bridge's real read site.
  try {
    const sb = m.base.add(SMARTBOX_GLOBAL).readPointer();
    if (!sb.isNull()) {
      const cm    = sb.add(SB_CREATURE_MODE).readS32();
      const gfov  = sb.add(SB_GAME_FOV).readFloat();
      const vdst  = sb.add(SB_VDIST_FOV).readFloat();
      const useV  = sb.add(SB_USE_VDIST).readU8();
      const key = [cm, r4(gfov), r4(vdst), useV].join(',');
      if (key !== lastKey) {
        lastKey = key;
        send({ type: 'sb', t: Date.now() - t0, rnm: fr_rnm, cm, gameFov: r4(gfov), vdstFov: r4(vdst), useVdst: useV });
      }
    }
  } catch (e) { send({ type: 'readerr', t: Date.now() - t0, e: String(e) }); }

  const inPortal = fr_rnm === 0;
  if (inPortal !== lastInPortal) { send({ type: 'state', t: Date.now() - t0, inPortal }); lastInPortal = inPortal; }
  frame++; fr_rnm = 0;
  return fOrig ? fOrig(dev) : 0;
}, 'int', ['pointer'], 'stdcall');

let g_pumpError = 'EndScene not resolved';
try {
  const addr = resolveEndScene();
  const orig = Interceptor.replaceFast(addr, cb);
  fOrig = new NativeFunction(orig, 'int', ['pointer'], 'stdcall');
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: addr.toString() });
  send({ type: 'ready' });
} catch (e) {
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}
