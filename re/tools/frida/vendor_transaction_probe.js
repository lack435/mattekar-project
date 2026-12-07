// vendor_transaction_probe.js -- live-verify the ADR 0017 P5b shop sender seam.
//
// This probe queues one explicit transaction and dispatches it from the retail
// vendor UI's main-thread UpdateDragOver callback. It constructs the same
// PackableList<ItemProfile> shape consumed by gmVendorUI::SendShopEvent; the
// client-owned sender remains responsible for packing, request tracking, and
// busy-state publication.
'use strict';

const client = Process.getModuleByName('acclient.exe');
const base = client.base;

const UPDATE_DRAG_OVER_RVA = 0x0c1030;
const SEND_SHOP_EVENT_RVA = 0x0c0ea0;
const LIST_VTABLE_RVA = 0x3b6110;
const ITEM_PROFILE_VTABLE_RVA = 0x3e9a34;

const VENDOR_IID = 0x608;
const VENDOR_PROFILE = 0x60c;
const LIST_HEAD = 0x04;
const LIST_TAIL = 0x08;
const LIST_COUNT = 0x0c;
const NODE_SIZE = 0x18;
const NODE_AMOUNT = 0x04;
const NODE_IID = 0x08;
const NODE_PWD = 0x0c;
const NODE_NEXT = 0x10;
const NODE_PREV = 0x14;

const fSendShopEvent = new NativeFunction(
  base.add(SEND_SHOP_EVENT_RVA),
  'void',
  ['pointer', 'uint32', 'pointer', 'uint32', 'uint32'],
  'thiscall');

let vendorUi = ptr(0);
let pending = null;
let dispatching = false;

function hex(value) {
  return '0x' + (value >>> 0).toString(16).padStart(8, '0');
}

function readList(list, maxItems) {
  const result = [];
  let node = list.add(LIST_HEAD).readPointer();
  const count = list.add(LIST_COUNT).readU32();
  for (let index = 0; index < Math.min(count, maxItems); ++index) {
    if (node.isNull()) break;
    result.push({
      iid: hex(node.add(NODE_IID).readU32()),
      amount: node.add(NODE_AMOUNT).readS32()
    });
    node = node.add(NODE_NEXT).readPointer();
  }
  return { count: count, items: result };
}

function buildList(lines) {
  const list = Memory.alloc(16 + NODE_SIZE * lines.length);
  const first = list.add(16);
  list.writePointer(base.add(LIST_VTABLE_RVA));
  list.add(LIST_HEAD).writePointer(first);
  list.add(LIST_TAIL).writePointer(
    first.add(NODE_SIZE * (lines.length - 1)));
  list.add(LIST_COUNT).writeU32(lines.length);

  for (let index = 0; index < lines.length; ++index) {
    const line = lines[index];
    const node = first.add(NODE_SIZE * index);
    node.writePointer(base.add(ITEM_PROFILE_VTABLE_RVA));
    node.add(NODE_AMOUNT).writeS32(line.quantity);
    node.add(NODE_IID).writeU32(line.iid);
    node.add(NODE_PWD).writePointer(ptr(0));
    node.add(NODE_NEXT).writePointer(
      index + 1 < lines.length ? node.add(NODE_SIZE) : ptr(0));
    node.add(NODE_PREV).writePointer(
      index > 0 ? node.sub(NODE_SIZE) : ptr(0));
  }
  return list;
}

Interceptor.attach(base.add(SEND_SHOP_EVENT_RVA), {
  onEnter(args) {
    send({
      type: 'shop_event_observed',
      self: this.context.ecx.toString(),
      vendorIid: hex(args[0].toUInt32()),
      list: readList(args[1], 64),
      altCurrencyId: hex(args[2].toUInt32()),
      shopEvent: args[3].toUInt32()
    });
  }
});

Interceptor.attach(base.add(UPDATE_DRAG_OVER_RVA), {
  onEnter() {
    const self = this.context.ecx;
    if (!self.isNull() && self.add(VENDOR_IID).readU32() !== 0 &&
        !self.add(VENDOR_PROFILE).readPointer().isNull()) {
      vendorUi = self;
    }
    if (pending === null || dispatching || vendorUi.isNull()) return;

    const request = pending;
    pending = null;
    dispatching = true;
    try {
      const liveVendorIid = vendorUi.add(VENDOR_IID).readU32();
      if (liveVendorIid !== request.vendorIid) {
        throw new Error(
          'vendor changed: expected ' + hex(request.vendorIid) +
          ', live ' + hex(liveVendorIid));
      }
      const list = buildList(request.lines);
      fSendShopEvent(
        vendorUi, request.vendorIid, list,
        request.currencyWcid, request.kind === 'buy' ? 0 : 1);
      send({
        type: 'transaction_dispatched',
        kind: request.kind,
        vendorIid: hex(request.vendorIid),
        currencyWcid: hex(request.currencyWcid),
        lines: request.lines
      });
    } catch (error) {
      send({ type: 'transaction_error', message: String(error) });
    } finally {
      dispatching = false;
    }
  }
});

rpc.exports = {
  status() {
    return {
      vendorUi: vendorUi.toString(),
      vendorIid: vendorUi.isNull() ? '0x00000000' :
        hex(vendorUi.add(VENDOR_IID).readU32()),
      queued: pending !== null
    };
  },
  queue(kind, vendorIid, currencyWcid, lines) {
    if (pending !== null || dispatching) {
      throw new Error('a transaction is already queued');
    }
    if (kind !== 'buy' && kind !== 'sell') {
      throw new Error('kind must be buy or sell');
    }
    if (!Array.isArray(lines) || lines.length < 1 || lines.length > 64) {
      throw new Error('probe line count must be 1..64');
    }
    const checked = lines.map(function (line) {
      const iid = line.iid >>> 0;
      const quantity = line.quantity >>> 0;
      if (iid === 0 || quantity === 0 || quantity > 5000) {
        throw new Error('invalid transaction line');
      }
      return { iid: iid, quantity: quantity };
    });
    pending = {
      kind: kind,
      vendorIid: vendorIid >>> 0,
      currencyWcid: currencyWcid >>> 0,
      lines: checked
    };
    return { queued: true };
  }
};

send({ type: 'ready', base: base.toString() });
