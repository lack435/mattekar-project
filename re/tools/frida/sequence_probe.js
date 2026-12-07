// sequence_probe.js -- read-only live proof for the CPartArray/CSequence playback cursor.
//
// This deliberately observes the sequence that supplies the rendered AnimFrame, rather than
// CMotionInterp.interpreted_state (which is motion intent and can differ from playback). Offsets
// come from the 2015 client's PDB layouts and are validated here by the expected
// 0x03 animation DID category plus sane frame/rate values before they are used by the bridge.
'use strict';

const m = Process.getModuleByName('acclient.exe');
const PLAYER_PP = m.base.add(0x444D68);

const P_OBJECT_ID = 8;
const P_PART_ARRAY = 16;
const P_MOVEMENT_MGR = 196;

const PA_SEQUENCE = 8;
const SEQ_FIRST_CYCLIC = 0x0c;
const SEQ_FRAME_NUMBER = 0x30;
const SEQ_CURR_ANIM = 0x38;
const SEQ_PLACEMENT_ID = 0x40;

const NODE_LIST_ENTRY = 0x04;
const NODE_NEXT = 0x04;
const NODE_PREV = 0x08;
const NODE_ANIM = 0x0c;
const NODE_FRAMERATE = 0x10;
const NODE_LOW_FRAME = 0x14;
const NODE_HIGH_FRAME = 0x18;

const ANIM_DID = 0x28;
const ANIM_NUM_FRAMES = 0x48;

function readPointer(p, off) {
  try { return p.add(off).readPointer(); } catch (e) { return null; }
}

function animationNodeFromListEntry(entry) {
  // Retail GetNext/GetPrev preserve a null link and otherwise return the enclosing node.
  if (entry.isNull()) return entry;
  if (entry.compare(ptr(NODE_LIST_ENTRY)) <= 0) throw new Error('Invalid stock animation list entry');
  return entry.sub(NODE_LIST_ENTRY);
}

function inspectAnimationLink(node, offset) {
  const entry = readPointer(node, offset);
  return entry && !entry.isNull() ? animationNodeFromListEntry(entry).toString() : null;
}

function readU32(p, off) {
  try { return p.add(off).readU32() >>> 0; } catch (e) { return null; }
}

function readS32(p, off) {
  try { return p.add(off).readS32(); } catch (e) { return null; }
}

function readFloat(p, off) {
  try { return p.add(off).readFloat(); } catch (e) { return null; }
}

function readDouble(p, off) {
  try { return p.add(off).readDouble(); } catch (e) { return null; }
}

function hex(v) {
  return v === null ? null : '0x' + (v >>> 0).toString(16);
}

function snapshot(player = readPointer(PLAYER_PP, 0)) {
  if (!player || player.isNull()) return { valid: false, reason: 'no-player' };

  const pa = readPointer(player, P_PART_ARRAY);
  if (!pa || pa.isNull()) return { valid: false, reason: 'no-part-array' };

  const seq = pa.add(PA_SEQUENCE);
  const node = readPointer(seq, SEQ_CURR_ANIM);
  const firstCyclic = readPointer(seq, SEQ_FIRST_CYCLIC);
  const frame = readDouble(seq, SEQ_FRAME_NUMBER);
  const placementId = readU32(seq, SEQ_PLACEMENT_ID);

  let style = null;
  let forward = null;
  const mm = readPointer(player, P_MOVEMENT_MGR);
  if (mm && !mm.isNull()) {
    const mi = readPointer(mm, 0);
    if (mi && !mi.isNull()) {
      const phys = readPointer(mi, 8);
      if (phys && phys.equals(player)) {
        style = readU32(mi, 72);
        forward = readU32(mi, 76);
      }
    }
  }

  const out = {
    valid: true,
    object_id: hex(readU32(player, P_OBJECT_ID)),
    part_array: pa.toString(),
    sequence: seq.toString(),
    node: node && !node.isNull() ? node.toString() : null,
    first_cyclic: firstCyclic && !firstCyclic.isNull() ? firstCyclic.toString() : null,
    frame: frame,
    placement_id: hex(placementId),
    style: hex(style),
    forward: hex(forward),
  };

  if (!node || node.isNull()) return out;

  const anim = readPointer(node, NODE_ANIM);
  const did = anim && !anim.isNull() ? readU32(anim, ANIM_DID) : null;
  const numFrames = anim && !anim.isNull() ? readU32(anim, ANIM_NUM_FRAMES) : null;
  const rate = readFloat(node, NODE_FRAMERATE);
  const low = readS32(node, NODE_LOW_FRAME);
  const high = readS32(node, NODE_HIGH_FRAME);

  out.next = inspectAnimationLink(node, NODE_NEXT);
  out.prev = inspectAnimationLink(node, NODE_PREV);
  out.animation = anim && !anim.isNull() ? anim.toString() : null;
  out.animation_did = hex(did);
  out.num_frames = numFrames;
  out.framerate = rate;
  out.low_frame = low;
  out.high_frame = high;
  out.is_cyclic = !!(firstCyclic && !firstCyclic.isNull() && firstCyclic.equals(node));
  out.sane = did !== null && (did >>> 24) === 0x03
    && numFrames !== null && numFrames > 0 && numFrames < 100000
    && frame !== null && Number.isFinite(frame)
    && rate !== null && Number.isFinite(rate) && Math.abs(rate) < 10000
    && low !== null && high !== null;
  return out;
}

if (typeof MOTION_TRACE_CONFIG === 'undefined') {
let lastNode = '';
let lastCursorAt = 0;
let samples = 0;
const timer = setInterval(() => {
  const s = snapshot();
  const nodeSig = JSON.stringify({
    valid: s.valid,
    reason: s.reason,
    node: s.node,
    animation_did: s.animation_did,
    framerate: s.framerate,
    low_frame: s.low_frame,
    high_frame: s.high_frame,
    is_cyclic: s.is_cyclic,
    style: s.style,
    forward: s.forward,
  });
  const now = Date.now();
  if (nodeSig !== lastNode || now - lastCursorAt >= 250) {
    s.sample = samples++;
    s.reason = nodeSig !== lastNode ? 'node-change' : 'cursor';
    send({ type: 'sequence', data: s });
    lastNode = nodeSig;
    lastCursorAt = now;
  }
}, 16);

send({ type: 'ready', offsets: {
  part_array: P_PART_ARRAY,
  sequence: PA_SEQUENCE,
  curr_anim: SEQ_CURR_ANIM,
  frame_number: SEQ_FRAME_NUMBER,
  node_anim: NODE_ANIM,
  animation_did: ANIM_DID,
} });

rpc.exports = {
  snapshot: snapshot,
  stop: () => { clearInterval(timer); return snapshot(); },
};
}
