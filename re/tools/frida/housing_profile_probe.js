// housing_profile_probe.js -- observe the retail slumlord HouseProfile handoff.
//
// This is an RE probe, not product code.  It hooks the UI's authoritative
// profile notice and uses nearby candidate objects from the render thread so a
// marker interaction can be captured without racing a second Frida script.
'use strict';

const m = Process.getModuleByName('acclient.exe');
const RVA = {
    RecvNoticeUpdateHouseProfile: 0x0c9c30,
    RecvNoticeFailedHouseTransaction: 0x0c8bb0,
  RefreshHouse: 0x0c9710,
  OnVisibilityChanged: 0x0c8860,
  SetSelectedObject: 0x18d110,
    ItemHolderUseObject: 0x1898b0,
    PackableListUnsignedLongVtable: 0x3a4ed0,
};
const candidates = [
  0x7b2d4091,
];

function hex(v) { return '0x' + (v >>> 0).toString(16).padStart(8, '0'); }
function readU32(p, off) {
  try { return p.add(off).readU32(); } catch (_) { return null; }
}
function readBytes(p, count) {
  try {
    const b = new Uint8Array(p.readByteArray(count));
    return Array.from(b).map(x => x.toString(16).padStart(2, '0')).join(' ');
  } catch (e) { return '<unreadable: ' + e + '>'; }
}
function dumpList(profile, off) {
  const headValue = readU32(profile, off + 4);
  const tailValue = readU32(profile, off + 8);
  const count = readU32(profile, off + 12);
  const head = headValue === null ? ptr(0) : ptr(headValue);
  const tail = tailValue === null ? ptr(0) : ptr(tailValue);
  return {
    count,
    head: head.toString(), head_raw: head.isNull() ? '' : readBytes(head, 96),
    tail: tail.toString(), tail_raw: tail.isNull() ? '' : readBytes(tail, 96),
  };
}
function readPString(bufferValue) {
  if (bufferValue === null || bufferValue === 0) return '';
  const p = ptr(bufferValue);
  try {
    const length = p.add(8).readU32();
    if (length > 255) return '<invalid length ' + length + '>';
    const text = p.add(0x14).readUtf8String();
    return text === null ? '' : text.slice(0, length);
  } catch (e) { return '<unreadable: ' + e + '>'; }
}
function decodePaymentList(profile, off) {
  const count = readU32(profile, off + 12);
  let node = ptr(readU32(profile, off + 4) || 0);
  const payments = [];
  for (let i = 0; i < count && i < 16 && !node.isNull(); i++) {
    payments.push({
      node: node.toString(),
      wcid: readU32(node, 0x04), required: readU32(node, 0x08), paid: readU32(node, 0x0c),
      name: readPString(readU32(node, 0x10)), plural_name: readPString(readU32(node, 0x14)),
    });
    node = ptr(readU32(node, 0x18) || 0);
  }
  return payments;
}

const profileNotice = m.base.add(RVA.RecvNoticeUpdateHouseProfile);
Interceptor.attach(profileNotice, {
  onEnter(args) {
    const iid = args[0].toUInt32();
    const profile = args[1];
    const nameBufferValue = readU32(profile, 0x0c);
    const nameBuffer = nameBufferValue === null ? ptr(0) : ptr(nameBufferValue);
    send({
      type: 'house_profile',
      marker_iid: hex(iid),
      profile: profile.toString(),
      id: readU32(profile, 0x04),
      owner: readU32(profile, 0x08),
      bitmask: readU32(profile, 0x10),
      buy_list: {
        vtable: readU32(profile, 0x14), head: readU32(profile, 0x18),
        tail: readU32(profile, 0x1c), count: readU32(profile, 0x20),
      },
      rent_list: {
        vtable: readU32(profile, 0x24), head: readU32(profile, 0x28),
        tail: readU32(profile, 0x2c), count: readU32(profile, 0x30),
      },
      min_level: readU32(profile, 0x34), max_level: readU32(profile, 0x38),
      min_alleg_rank: readU32(profile, 0x3c), max_alleg_rank: readU32(profile, 0x40),
      maintenance_free: readU32(profile, 0x44),
      house_type: readU32(profile, 0x48),
      buy_nodes: dumpList(profile, 0x14),
      rent_nodes: dumpList(profile, 0x24),
      buy_payments: decodePaymentList(profile, 0x14),
      rent_payments: decodePaymentList(profile, 0x24),
      raw: readBytes(profile, 0x4c),
      name_buffer: nameBuffer.toString(),
      name_buffer_raw: nameBuffer.isNull() ? '' : readBytes(nameBuffer, 64),
    });
  },
});

Interceptor.attach(m.base.add(RVA.RefreshHouse), {
  onEnter() {
    const self = this.context.ecx;
    const iidHits = [];
    const profileCandidates = [];
    for (let off = 0; off < 0x1000; off += 4) {
      let value;
      try { value = self.add(off).readU32(); } catch (_) { break; }
      if (value === candidates[0]) iidHits.push('0x' + off.toString(16));
      const p = ptr(value);
      const range = value === 0 ? null : Process.findRangeByAddress(p);
      if (range !== null && range.protection.indexOf('r') !== -1) {
        const type = readU32(p, 0x48);
        const owner = readU32(p, 0x08);
        const buyCount = readU32(p, 0x20);
        const rentCount = readU32(p, 0x30);
        if (type !== null && type <= 4 && owner !== null && buyCount !== null && buyCount <= 16 && rentCount !== null && rentCount <= 16) {
          profileCandidates.push({ offset: '0x' + off.toString(16), pointer: p.toString(),
            type, owner, buy_count: buyCount, rent_count: rentCount, raw: readBytes(p, 0x4c) });
        }
      }
    }
    send({ type: 'refresh_house', self: self.toString(), iid_hits: iidHits,
      profile_candidates: profileCandidates.slice(0, 16) });
  },
});

Interceptor.attach(m.base.add(RVA.OnVisibilityChanged), {
  onEnter(args) {
    const self = this.context.ecx;
    const candidatesFound = [];
    for (let off = 0; off < 0x1000; off += 4) {
      const value = readU32(self, off);
      if (value === null || value === 0) continue;
      const p = ptr(value);
      const range = Process.findRangeByAddress(p);
      if (range === null || range.protection.indexOf('r') === -1) continue;
      if (readU32(p, 0x48) === 2 && readU32(p, 0x04) === 1428) {
        candidatesFound.push({ offset: '0x' + off.toString(16), pointer: p.toString(),
          raw: readBytes(p, 0x4c), buy_nodes: dumpList(p, 0x14), rent_nodes: dumpList(p, 0x24) });
      }
    }
    send({ type: 'visibility_changed', self: self.toString(), visible: args[0].toInt32() !== 0,
      near_iid: readBytes(self.add(0x6d0), 64), profile_candidates: candidatesFound });
  },
});

const fSetSelected = new NativeFunction(m.base.add(RVA.SetSelectedObject),
  'void', ['uint32', 'int'], 'mscdecl');
const fUseObject = new NativeFunction(m.base.add(RVA.ItemHolderUseObject),
  'void', ['uint32', 'uint32', 'uint32'], 'mscdecl');

const user32 = Process.getModuleByName('user32.dll');
const FindWindowW = new NativeFunction(user32.getExportByName('FindWindowW'),
  'pointer', ['pointer', 'pointer'], 'stdcall');
const PostMessageW = new NativeFunction(user32.getExportByName('PostMessageW'),
  'bool', ['pointer', 'uint', 'uint', 'int32'], 'stdcall');
const hwnd = FindWindowW(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
function escapeLParam(down) {
  let value = 1 | (0x01 << 16);
  if (!down) value = (value | 0xc0000000) >>> 0;
  return value | 0;
}

// #include _endscene.js

let endSceneHook = null;
try {
  const es = resolveEndScene();
  let frame = 0;
  let next = 0;
  endSceneHook = Interceptor.attach(es, {
    onEnter() {
      frame++;
      if (frame === 30 && !hwnd.isNull()) {
        PostMessageW(hwnd, 0x0100, 0x1b, escapeLParam(true));
        PostMessageW(hwnd, 0x0101, 0x1b, escapeLParam(false));
        send({ type: 'sent_escape' });
      }
      if (next < candidates.length && frame >= 120 + next * 90) {
        const iid = candidates[next++];
        try {
          fSetSelected(iid, 0);
          fUseObject(iid, 0, 0);
          send({ type: 'used_candidate', iid: hex(iid) });
        } catch (e) {
          send({ type: 'use_error', iid: hex(iid), error: String(e) });
        }
      }
    },
  });

Interceptor.attach(m.base.add(RVA.RecvNoticeFailedHouseTransaction), {
  onEnter(args) {
    send({ type: 'house_transaction_failed', self: this.context.ecx.toString(),
      error: args[0].toUInt32() });
  },
});
    send({ type: 'ready', profile_notice: profileNotice.toString(), end_scene: es.toString(),
      failed_notice: m.base.add(RVA.RecvNoticeFailedHouseTransaction).toString(),
      failed_notice_prologue: readBytes(m.base.add(RVA.RecvNoticeFailedHouseTransaction), 16),
      packable_list_unsigned_long_vtable:
        m.base.add(RVA.PackableListUnsignedLongVtable).toString(),
      packable_list_unsigned_long_vtable_raw:
        readBytes(m.base.add(RVA.PackableListUnsignedLongVtable), 20) });
} catch (e) {
  send({ type: 'setup_error', error: String(e) });
}

rpc.exports = {
  cleanup() {
    if (endSceneHook !== null) endSceneHook.detach();
    return true;
  },
};
