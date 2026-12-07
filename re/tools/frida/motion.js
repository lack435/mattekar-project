// motion.js -- PROBE: read the local player's live motion state by DIRECT memory walk
// (the Chorizite MovementManager getter addresses -- InqInterpretedMotionState etc. --
// are mid-instruction in our 2015 build, the known-bad 0x524000-0x52A000 cluster, so
// we can't call them). We instead identify CMotionInterp by its physics_obj==player
// signature and dump its bytes; forward_command's offset is found empirically by
// diffing a standing dump against a walking one (the dword that becomes a WalkForward
// MotionCommand 0x..0005). That offset is what object_walk.cpp will read directly.
//
//   player_object global   0x00844D68  CPhysicsObj**
//   CPhysicsObj + 196       -> movement_manager (MovementManager*)
//   MovementManager field0  -> motion_interpreter (CMotionInterp*)  [+0 or +4 if a vptr]
//   CMotionInterp: initted, weenie_obj, physics_obj(==player), raw_state{..}, interpreted_state{..}
'use strict';
const m = Process.getModuleByName('acclient.exe');
const PLAYER_PP = m.base.add(0x444D68);
const P_MOVEMENT_MGR = 196;
const DUMP = 0x140; // bytes of CMotionInterp to dump (covers raw + interpreted state)

function player() { try { const p = PLAYER_PP.readPointer(); return p.isNull() ? null : p; } catch (e) { return null; } }
function rp(ptr) { try { return ptr.readPointer(); } catch (e) { return null; } }
function hex(ptr, n) {
  try { const b = new Uint8Array(ptr.readByteArray(n));
    return Array.from(b).map((x) => ('0' + x.toString(16)).slice(-2)).join(' '); }
  catch (e) { return 'ERR ' + e; }
}

// Find the CMotionInterp* inside MovementManager: the field (at +0 or +4, depending on a
// possible vptr) that points at an object whose +8 (physics_obj) == the player.
function findMinterp(mm, p) {
  for (const off of [0, 4]) {
    const cand = rp(mm.add(off));
    if (cand && !cand.isNull()) {
      const phys = rp(cand.add(8));
      if (phys && phys.equals(p)) return { minterp: cand, mmOff: off };
    }
  }
  return { minterp: null, mmOff: -1 };
}

// Interpreted-state field offsets within CMotionInterp (base of interpreted_state is +72,
// where object_walk.cpp already reads current_style). PREDICTED past +96 -- the point of
// sample() is to confirm where `actions` lives and what an ActionNode looks like.
const IS = {
  current_style: 72, forward_command: 76, forward_speed: 80,
  sidestep_command: 84, sidestep_speed: 88, turn_command: 92, turn_speed: 96,
  actions: 100, // PREDICTED LList<ActionNode> base
};
function u32(ptr, off) { try { return ptr.add(off).readU32(); } catch (e) { return null; } }
function f32(ptr, off) { try { return ptr.add(off).readFloat(); } catch (e) { return null; } }

// Heap pointer test: this process's heap is roughly 0x03000000-0x18000000; exclude code
// (0x004xxxxx-0x008xxxxx) and float bit-patterns like 1.0f (0x3f800000) that masquerade as
// addresses. 4-byte aligned, in the heap band.
function looksHeap(v) { return v !== null && (v & 3) === 0 && v > 0x01000000 && v < 0x20000000; }

// One labeled snapshot: the interpreted-state header, the raw-state command pair (so we see
// a local-initiated action that lands in raw_state first), the actions LList head/tail for
// BOTH states, and any node they point at (candidate ActionNode). dedupe key = the full
// 0x140 struct dump so ANY change registers; we decode offline from the dump if needed.
function snapshot(minterp) {
  const s = {
    raw_style: u32(minterp, 28), raw_fwd: u32(minterp, 32),
    raw_actions: [u32(minterp, 16), u32(minterp, 20)].map((v) => '0x' + (v >>> 0).toString(16)),
    style: u32(minterp, IS.current_style), fwd: u32(minterp, IS.forward_command),
    fwd_speed: f32(minterp, IS.forward_speed), ss: u32(minterp, IS.sidestep_command),
    turn: u32(minterp, IS.turn_command),
    int_actions: [u32(minterp, IS.actions), u32(minterp, IS.actions + 4)].map((v) => '0x' + (v >>> 0).toString(16)),
  };
  // chase the actual LList head/tail fields only: raw_state.actions @ +16/+20,
  // interpreted_state.actions @ +100/+104. Read 8 dwords of any node found.
  const follows = {};
  for (const off of [16, 20, IS.actions, IS.actions + 4]) {
    const v = u32(minterp, off);
    if (looksHeap(v)) {
      const node = ptr(v); const nd = [];
      for (let k = 0; k < 8; k++) { const x = u32(node, k * 4); nd.push('0x' + (x >>> 0).toString(16)); }
      follows['@+' + off + '->' + node] = nd;
    }
  }
  if (Object.keys(follows).length) s.follows = follows;
  s.dump = hex(minterp, DUMP);
  return s;
}

rpc.exports = {
  // Hook CPhysicsObj::DoMotion(uint motion, MovementParameters*, int send_event) -- the entry
  // the client calls to play ANY motion (loco + actions) on ANY object. thiscall on x86:
  // this=ECX, stack args after the return addr (esp+4 = motion, +8 = mvp, +12 = send_event).
  // Catches actions regardless of how briefly they queue, and tells us WHICH object + command.
  // Logs the playing object's id (CObjectMaint node id is at this->? -- we just tag isPlayer by
  // comparing `this` to the player global). Collect for durationMs, then detach and return.
  hookmotion: (durationMs) => {
    // Wide net: DoMotion/DoInterpretedMotion handle stance+locomotion; the ACTUAL playing
    // animation (incl. attacks/casts + creature motions) is started lower down by
    // set_sequence_animation(anim_id, interrupt, start_frame, frame_rate). All are thiscall
    // (this=ECX) on CPhysicsObj; arg0 at esp+4, arg3 at esp+16. We capture obj/oid always,
    // arg0 (motion id OR anim DID), arg3 as float (frame_rate for set_sequence_animation),
    // and the current_style (for the published key) -- the exact reads the MinHook detour does.
    const fns = [
      { name: 'DoMotion', rva: 0x110AF0, kind: 'motion' },
      { name: 'DoInterpretedMotion', rva: 0x0F540, kind: 'motion' },
      { name: 'set_sequence_animation', rva: 0x1101C0, kind: 'anim' },
    ];
    const calls = [];
    let last = '';
    const handles = [];
    for (const fn of fns) {
      try {
        handles.push(Interceptor.attach(m.base.add(fn.rva), {
          onEnter() {
            try {
              const self = this.context.ecx;
              const sp = this.context.esp;
              const a0 = sp.add(4).readU32() >>> 0;
              const a3f = sp.add(16).readFloat();
              let oid = null, style = null;
              try { oid = self.add(8).readU32() >>> 0; } catch (e) {}
              try {
                const mm = self.add(P_MOVEMENT_MGR).readPointer();
                if (!mm.isNull()) {
                  const mi = mm.readPointer();
                  if (!mi.isNull() && (mi.add(8).readU32() >>> 0) === (self.toUInt32() >>> 0)) {
                    style = mi.add(72).readU32() >>> 0;
                  }
                }
              } catch (e) {}
              let pl = null; try { pl = PLAYER_PP.readPointer(); } catch (e) {}
              const rec = { fn: fn.name, oid: oid !== null ? '0x' + oid.toString(16) : null,
                            isPlayer: pl ? self.equals(pl) : null };
              if (fn.kind === 'anim') {
                rec.anim_id = '0x' + a0.toString(16);     // Animation DAT DID (0x03/0x04..)
                rec.frame_rate = a3f;
              } else {
                rec.motion = '0x' + a0.toString(16);
                rec.style = style !== null ? '0x' + style.toString(16) : null;
                rec.key = style !== null ? '0x' + ((((style << 16) >>> 0) | (a0 & 0xFFFFF)) >>> 0).toString(16) : null;
              }
              const sig = rec.fn + rec.oid + (rec.motion || rec.anim_id) + (rec.style || '');
              if (sig !== last) { calls.push(rec); last = sig; }
            } catch (e) { calls.push({ err: '' + e }); }
          },
        }));
      } catch (e) { return { err: 'attach ' + fn.name + ' failed: ' + e }; }
    }
    Thread.sleep((durationMs || 20000) / 1000);
    for (const h of handles) h.detach();
    return { hooked: fns.map((f) => f.name + '@0x' + f.rva.toString(16)), count: calls.length, calls: calls.slice(0, 400) };
  },

  // Sample ALL movers' motion state (not just the player). Walks CObjectMaint exactly like
  // the bridge, resolves each object's CMotionInterp, and polls a window of its motion struct
  // (raw_state cmd fields @ +28/+32, interpreted_state @ +72.., actions LList @ +100). Records
  // a per-object snapshot whenever it changes; returns only objects that changed (idle objects
  // are dropped as noise). Provoke a creature during the window -> its action shows up as a new
  // snapshot, revealing whether the attack lands in forward_command, the actions list, or elsewhere.
  samplemovers: (durationMs, intervalMs) => {
    const OBJMAINT_PP = m.base.add(0x442adc);
    function objs() {
      const out = [];
      try {
        const om = OBJMAINT_PP.readPointer(); if (om.isNull()) return out;
        const hb = om.add(132);
        const size = hb.add(16).readU32() >>> 0;
        const mask = hb.add(4).readU32() >>> 0;
        if (size === 0 || size > 65536 || (size & (size - 1)) !== 0 || mask !== size - 1) return out;
        const buckets = hb.add(12).readPointer(); if (buckets.isNull()) return out;
        for (let i = 0; i < size; i++) {
          let node = buckets.add(i * 4).readPointer();
          let guard = 0;
          while (!node.isNull() && guard++ < 2000) {
            const id = node.add(8).readU32() >>> 0;
            out.push({ node: node, id: id });
            node = node.add(4).readPointer();
          }
        }
      } catch (e) {}
      return out;
    }
    function miOf(node) {
      try {
        const mm = node.add(P_MOVEMENT_MGR).readPointer();
        if (mm.isNull()) return null;
        const mi = mm.readPointer();
        if (mi.isNull() || (mi.add(8).readU32() >>> 0) !== (node.toUInt32() >>> 0)) return null;
        return mi;
      } catch (e) { return null; }
    }
    function snap(mi) {
      const d = [];
      // dwords from +24 (raw cmd region) through +116 (past interpreted actions head/tail)
      for (let off = 24; off <= 116; off += 4) { try { d.push((mi.add(off).readU32() >>> 0)); } catch (e) { d.push(-1); } }
      const f = {};
      for (const off of [16, 20, 100, 104]) { // raw + interpreted actions head/tail
        try { const v = mi.add(off).readU32() >>> 0;
          if ((v & 3) === 0 && v > 0x01000000 && v < 0x20000000) {
            const nd = []; for (let k = 0; k < 8; k++) nd.push(ptr(v).add(k * 4).readU32() >>> 0);
            f['@+' + off] = nd.map((x) => '0x' + x.toString(16));
          }
        } catch (e) {}
      }
      return { d: d, f: f };
    }
    const seen = {};        // id -> last sig
    const rec = {};         // id -> [snapshots]
    const start = Date.now();
    const deadline = start + (durationMs || 20000);
    const iv = intervalMs || 50;
    while (Date.now() < deadline) {
      for (const o of objs()) {
        const mi = miOf(o.node); if (!mi) continue;
        const s = snap(mi);
        const sig = JSON.stringify(s);
        if (seen[o.id] !== sig) {
          seen[o.id] = sig;
          (rec[o.id] = rec[o.id] || []).push({ t: Date.now() - start,
            d: s.d.map((x) => '0x' + (x >>> 0).toString(16)), f: s.f });
        }
      }
      Thread.sleep(iv / 1000);
    }
    // return only objects that changed >1 time (idle objects emit a single baseline snapshot)
    const changed = {};
    for (const id of Object.keys(rec)) if (rec[id].length > 1) changed['0x' + (id >>> 0).toString(16)] = rec[id];
    return { layout: 'd[0]=mi+24 .. d[n]=mi+116 (step 4); +28 raw_style +32 raw_fwd +72 style +76 fwd +80 fwdspd +100/+104 int actions',
             changed_objects: Object.keys(changed).length, changed: changed };
  },

  // Watch the local player's CMotionInterp tail (past interpreted_state) for a per-action
  // counter that ticks on each swing -- the signal we need to distinguish a repeated identical
  // action from a held one. Dumps dwords +100..+160 (actions LList, current_speed_factor,
  // standing_longjump, jump_extent, server_action_stamp, my_run_rate, pending_motions head).
  // Auto-attack the SAME height during the window and look for the dword that increments per swing.
  actionstamp: (durationMs, intervalMs) => {
    const p = player();
    if (!p) return { err: 'no player' };
    let mm; try { mm = p.add(P_MOVEMENT_MGR).readPointer(); } catch (e) { return { err: 'mm' }; }
    if (mm.isNull()) return { err: 'null mm' };
    const { minterp } = findMinterp(mm, p);
    if (!minterp) return { err: 'no minterp' };
    const out = [];
    let last = '';
    const start = Date.now();
    const deadline = start + (durationMs || 20000);
    const iv = intervalMs || 40;
    while (Date.now() < deadline) {
      const d = {};
      // label the known fields; dump raw dwords +100..+156
      d.style = '0x' + (u32(minterp, 72) >>> 0).toString(16);
      d.fwd = '0x' + (u32(minterp, 76) >>> 0).toString(16);
      const dw = [];
      for (let off = 100; off <= 156; off += 4) dw.push('0x' + (u32(minterp, off) >>> 0).toString(16));
      d.dw = dw; // dw[0]=+100 ... dw[14]=+156
      const sig = d.fwd + '|' + dw.join(',');
      if (sig !== last) { d.t = Date.now() - start; out.push(d); last = sig; }
      Thread.sleep(iv / 1000);
    }
    return { minterp: minterp.toString(), layout: 'dw[i] = minterp+100+4*i; +120 ~ server_action_stamp',
             distinct: out.length, snaps: out };
  },

  // Measure the client's ACTUAL animation playback rate: poll CPhysicsObj::get_curr_frame_number
  // (RVA 0x110250, thiscall) on the local player over the window. During a looping idle the frame
  // index cycles 0..N; the wall-clock period of one cycle = the client's real idle loop time, which
  // we compare to our baked clip (idle = 32 frames @ 30fps = 1.033s). If the client's loop is
  // longer, AnimData.Framerate is NOT the client's playback fps and our rate-1.0 idle is too fast.
  // Stand still in the combat stance during the window (do not move/attack).
  framewatch: (durationMs, intervalMs) => {
    const p = player();
    if (!p) return { err: 'no player' };
    let fn;
    try { fn = new NativeFunction(m.base.add(0x110250), 'uint', ['pointer'], 'thiscall'); }
    catch (e) { return { err: 'NativeFunction: ' + e }; }
    // Resolve the CMotionInterp once so each sample can also tag the current forward_command --
    // lets us isolate which motion (e.g. Reload = the bow arrow-draw) a frame run belongs to and
    // measure THAT motion's real client playback rate.
    let mi = null;
    try {
      const mm = p.add(P_MOVEMENT_MGR).readPointer();
      if (!mm.isNull()) { const c = mm.readPointer(); if (!c.isNull() && (c.add(8).readU32() >>> 0) === (p.toUInt32() >>> 0)) mi = c; }
    } catch (e) {}
    const out = [];
    let last = '';
    const start = Date.now();
    const deadline = start + (durationMs || 8000);
    const iv = intervalMs || 16;
    while (Date.now() < deadline) {
      let f = -1, fwd = 0;
      try { f = fn(p) >>> 0; } catch (e) { f = -2; }
      if (mi) { try { fwd = mi.add(76).readU32() >>> 0; } catch (e) {} }
      const sig = f + '|' + fwd;
      if (sig !== last) { out.push({ t: Date.now() - start, frame: f, fwd: '0x' + fwd.toString(16) }); last = sig; }
      Thread.sleep(iv / 1000);
    }
    return { fn: '0x110250', samples: out.length, frames: out };
  },

  // Poll the local player's interpreted motion state and return every DISTINCT snapshot
  // over `durationMs` (deduped by the interpreted-state + actions-region signature). Drive
  // an attack/cast during the window -- the transient action shows up as a new snapshot.
  sample: (durationMs, intervalMs) => {
    const p = player();
    if (!p) return { err: 'no player (logged in?)' };
    let mm; try { mm = p.add(P_MOVEMENT_MGR).readPointer(); } catch (e) { return { err: 'mm read: ' + e }; }
    if (mm.isNull()) return { err: 'null movement_manager' };
    const { minterp } = findMinterp(mm, p);
    if (!minterp) return { err: 'no CMotionInterp (physics_obj!=player)' };
    const out = [];
    let lastSig = null;
    const deadline = Date.now() + (durationMs || 12000);
    const iv = intervalMs || 40;
    const start = Date.now();
    while (Date.now() < deadline) {
      const s = snapshot(minterp);
      if (s.dump !== lastSig) { s.t = Date.now() - start; out.push(s); lastSig = s.dump; }
      Thread.sleep(iv / 1000);
    }
    return { minterp: minterp.toString(), interpreted_state_base: minterp.add(IS.current_style).toString(),
             distinct: out.length, snapshots: out };
  },

  read: () => {
    const p = player();
    if (!p) return { err: 'no player (logged in?)' };
    let mm;
    try { mm = p.add(P_MOVEMENT_MGR).readPointer(); } catch (e) { return { err: 'mm read: ' + e }; }
    if (mm.isNull()) return { player: p.toString(), mm: null };
    const { minterp, mmOff } = findMinterp(mm, p);
    const out = {
      player: p.toString(),
      mm: mm.toString(),
      mm_head: hex(mm, 16),
      mm_minterp_off: mmOff,           // which MovementManager field holds the CMotionInterp*
      minterp: minterp ? minterp.toString() : null,
    };
    if (minterp) out.minterp_dump = hex(minterp, DUMP); // offset 0 = CMotionInterp base
    return out;
  },
};
send({ type: 'ready' });
