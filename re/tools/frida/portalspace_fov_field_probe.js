// portalspace_fov_field_probe.js -- is CreatureMode::m_fFOVRadians the portal-collapse driver?
//
// Context: portalspace_collapse_probe.js established that acclient's portal collapse is a PROJECTION
// FOV ramp (normal -> ~180 deg, ~950 ms smoothstep) that happens INSIDE portal space and ends at CM_OFF
// -- so CM_OFF is the MIDPOINT of the client's exit, not its start (which is ADR 0012 P2's error).
// It also established, decisively, that this ramp is INVISIBLE at EndScene: GetTransform(PROJECTION)
// there stays pinned at the normal world projection for the whole collapse, because the creature-mode
// projection is bound transiently inside CreatureMode_Render and reset before EndScene. The bridge polls
// at EndScene, so it cannot read the FOV from D3D at all.
//
// This probe tests the way out. CreatureMode_Render @ 0x052A10 picks the portal FOV from a plain float
// FIELD (static analysis):
//     if (self->m_bUseSmartboxFOV == false) fVar5 = self->m_fFOVRadians;   <-- the creature-mode path
//     else                                  fVar5 = SmartBox.m_fGameFOV / (aspect - 0.1);
//     Render_SetFOVRad(self_03, fVar5);
// m_fGameFOV is constant, so the ramp must live in m_fFOVRadians (+0x68; the PDB struct database, size-
// asserted 112/0x70). If so, the bridge needs no D3D hook: it can latch `this` from an observe-hook on
// CreatureMode_Render -- the same pattern it already uses to latch SmartBox from HandlePlayerTeleport --
// and read one float.
//
// Method: hook CreatureMode_Render (thiscall, this in ECX) and read this+0x68 on entry, and SEPARATELY
// sample the tunnel-draw PROJECTION as the collapse_probe did. Emitting both from ONE recall is the whole
// point: agreement proves the field DRIVES the projection rather than merely correlating with it, and
// pins the exact conversion. Reading in the hook (not at EndScene) is deliberate -- it mirrors what the
// bridge would do, so a match here is evidence about the bridge's real read site, not a lab artifact.
//
// Also latches SmartBox's own fields via the DAT_0083da58 global (+0xC0 m_fGameFOV, +0xC8
// m_bUseViewDistance) to confirm the else-branch really is static, i.e. that m_fFOVRadians is the ONLY
// moving part. That global is itself notable: ADR 0012 claims "there is no SmartBox global RVA".
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RENDER_NORMAL_MODE = 0x053B40;
const CREATUREMODE_RENDER = 0x052A10;
const SMARTBOX_GLOBAL     = 0x43DA58;   // DAT_0083da58 (image base 0x400000) -- SmartBox*
const CM_FOV_RADIANS = 0x68;            // CreatureMode::m_fFOVRadians
const CM_USE_SB_FOV  = 0x6C;            // CreatureMode::m_bUseSmartboxFOV
const SB_GAME_FOV    = 0xC0;            // SmartBox::m_fGameFOV
const SB_VDIST_FOV   = 0xC4;            // SmartBox::m_fViewDistFOV
const SB_USE_VDIST   = 0xC8;            // SmartBox::m_bUseViewDistance
const TELE_LIFESTONE = 0x2A29B0;
const fTeleLife = new NativeFunction(m.base.add(TELE_LIFESTONE), 'bool', [], 'mscdecl');
const PSZ = Process.pointerSize;
function vslot(o, i) { return o.readPointer().add(i * PSZ).readPointer(); }
function vfn(o, i, ret, args) { return new NativeFunction(vslot(o, i), ret, args, 'stdcall'); }
const D_DRAWIP = 82, D_GETTRANSFORM = 45;
const TS_PROJ = 3;

const r4 = (x) => Math.round(x * 1e4) / 1e4;
const t0 = Date.now();
let fr_rnm = 0;
Interceptor.attach(m.base.add(RENDER_NORMAL_MODE), { onEnter() { fr_rnm++; } });

// --- the candidate driver: CreatureMode::m_fFOVRadians, read where the bridge would read it ---
let cmThis = null;
let lastFov = null;
Interceptor.attach(m.base.add(CREATUREMODE_RENDER), {
  onEnter(args) {
    try {
      const self = this.context.ecx;      // thiscall
      cmThis = self;
      const fov = self.add(CM_FOV_RADIANS).readFloat();
      const useSb = self.add(CM_USE_SB_FOV).readU8();
      let sbFov = null, sbVdstFov = null, sbVdst = null;
      try {
        const sb = m.base.add(SMARTBOX_GLOBAL).readPointer();
        if (!sb.isNull()) {
          sbFov = sb.add(SB_GAME_FOV).readFloat();
          sbVdstFov = sb.add(SB_VDIST_FOV).readFloat();
          sbVdst = sb.add(SB_USE_VDIST).readU8();
        }
      } catch (e) {}
      // Emit when ANY candidate moves -- not just m_fFOVRadians. An earlier run gated the SmartBox reads
      // on m_fFOVRadians changing, which is exactly backwards: m_fFOVRadians is pinned at pi/4 and
      // m_bUseSmartboxFOV is 1, so the LIVE path is the else-branch (m_fGameFOV / (aspect-0.1)) and that
      // gate meant the only field that can ramp was sampled once and never again.
      const key = [fov, sbFov, sbVdstFov, sbVdst].join(',');
      if (lastFov !== key) {
        lastFov = key;
        send({ type: 'fov', t: Date.now() - t0, fov: r4(fov), useSmartboxFov: useSb,
               sbGameFov: sbFov === null ? null : r4(sbFov),
               sbViewDistFov: sbVdstFov === null ? null : r4(sbVdstFov), sbUseVdst: sbVdst });
      }
    } catch (e) {}
  }
});

// --- ground truth: the PROJECTION actually bound for the tunnel draw ---
function readProj(dev) {
  const buf = Memory.alloc(64);
  if (vfn(dev, D_GETTRANSFORM, 'int', ['pointer', 'uint', 'pointer'])(dev, TS_PROJ, buf) !== 0) return null;
  return [buf.add(0).readFloat(), buf.add(20).readFloat()];   // m00, m11
}
let framePicks = 0, lastP11 = null;
function onDIP(dev, a) {
  const numVtx = a[4].toUInt32();
  if (numVtx < 200 || numVtx > 600 || framePicks >= 1) return;
  framePicks++;
  const p = readProj(dev);
  if (!p) return;
  if (lastP11 === null || Math.abs(p[1] - lastP11) > 1e-4) {
    lastP11 = p[1];
    send({ type: 'proj', t: Date.now() - t0, p00: r4(p[0]), p11: r4(p[1]) });
  }
}

let installed = false, frame = 0, firedFrame = -1, lastInPortal = false;

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA.
// #include _endscene.js

let fOrig = null;
const cb = new NativeCallback(function (dev) {
  if (!installed) {
    installed = true;
    Interceptor.attach(vslot(dev, D_DRAWIP), { onEnter(a) { if (fr_rnm === 0) { try { onDIP(a[0], a); } catch (e) {} } } });
    send({ type: 'installed' });
  }
  if (installed && firedFrame < 0 && frame === 10) {
    firedFrame = frame;
    try { const ok = !!fTeleLife(); send({ type: 'fired', dest: 'lifestone', ok }); } catch (e) { send({ type: 'fireerr', e: String(e) }); }
  }
  const inPortal = fr_rnm === 0;
  if (inPortal !== lastInPortal) {
    send({ type: 'state', t: Date.now() - t0, inPortal, cmThis: cmThis ? cmThis.toString() : null });
    lastInPortal = inPortal;
  }
  frame++; fr_rnm = 0; framePicks = 0;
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
