// vendor_probe.js -- live-discover the retail vendor session and read model.
//
// This probe is passive. Load it before using a selected vendor, then open the
// vendor through the normal client UseObject path. It records the authoritative
// gmVendorUI open/close callbacks, scans the live UI object for the committed
// vendor IID, and copies the retained VendorProfile/ItemProfile lists without
// staging or committing a transaction.
'use strict';

const client = Process.getModuleByName('acclient.exe');
const base = client.base;
const moduleEnd = base.add(client.size);

const HOOKS = {
  RecvNoticeOpenVendor: 0x0c62e0,
  OpenVendor: 0x0c5790,
  CloseVendor: 0x0c3c10,
  RecvNoticeCloseVendor: 0x0c0f40,
  OnObjectRangeExit: 0x0c0f70,
  AddItem: 0x0c20a0,
  SendShopEvent: 0x0c0ea0
};

const GET_WEENIE_RVA = 0x1583f0;
const GET_OBJECT_NAME_RVA = 0x18f510;
const VENDOR_SELL_PRICE_RVA = 0x1d2b00;
const VENDOR_TRADE_CURRENCY_RVA = 0x1d2bd0;

const ITEM_PROFILE_AMOUNT = 0x04;
const ITEM_PROFILE_IID = 0x08;
const ITEM_PROFILE_PWD = 0x0c;
const ITEM_NODE_NEXT = 0x10;
const ITEM_NODE_PREV = 0x14;

const LIST_HEAD = 0x04;
const LIST_TAIL = 0x08;
const LIST_COUNT = 0x0c;

const WEENIE_WCID = 0xa4;
const WEENIE_ICON = 0xa8;
const WEENIE_ICON_OVERLAY = 0xac;
const WEENIE_ICON_UNDERLAY = 0xb0;
const WEENIE_CONTAINER = 0xb4;
const WEENIE_ITEMS_CAPACITY = 0xc8;
const WEENIE_CONTAINERS_CAPACITY = 0xcc;
const WEENIE_ITEM_TYPE = 0xd0;
const WEENIE_VALUE = 0xd4;
const WEENIE_USEABILITY = 0xd8;
const WEENIE_UI_EFFECTS = 0xe4;
const WEENIE_STACK_SIZE = 0xf8;
const WEENIE_MAX_STACK_SIZE = 0xfc;
const WEENIE_BURDEN = 0x10c;

const fGetWeenie = new NativeFunction(
  base.add(GET_WEENIE_RVA), 'pointer', ['uint32'], 'mscdecl');
const fGetObjectName = new NativeFunction(
  base.add(GET_OBJECT_NAME_RVA), 'pointer', ['pointer', 'int', 'int'], 'thiscall');
const fVendorSellPrice = new NativeFunction(
  base.add(VENDOR_SELL_PRICE_RVA), 'int', ['pointer', 'pointer', 'uint32'], 'thiscall');
const fVendorTradeCurrency = new NativeFunction(
  base.add(VENDOR_TRADE_CURRENCY_RVA), 'pointer', ['pointer', 'pointer'], 'thiscall');

let vendorUi = ptr(0);
let vendorIid = 0;
let vendorIidOffset = -1;
let vendorProfile = ptr(0);
let stockList = ptr(0);
let shopMode = 0;
let openSerial = 0;
let addItemCalls = [];
let capturedUnitPrices = {};

function hex(value) {
  return '0x' + (value >>> 0).toString(16).padStart(8, '0');
}

function rvaOf(address) {
  if (address.compare(base) >= 0 && address.compare(moduleEnd) < 0) {
    return '0x' + address.sub(base).toString(16);
  }
  return address.toString();
}

function disassemble(rva, instructionCount) {
  const lines = [];
  let cursor = base.add(rva >>> 0);
  const count = Math.max(1, Math.min(instructionCount >>> 0, 256));
  for (let index = 0; index < count; ++index) {
    const instruction = Instruction.parse(cursor);
    lines.push({
      address: instruction.address.toString(),
      rva: rvaOf(instruction.address),
      mnemonic: instruction.mnemonic,
      opStr: instruction.opStr,
      size: instruction.size
    });
    cursor = instruction.next;
  }
  return lines;
}

function readU32(address) {
  try {
    return address.readU32() >>> 0;
  } catch (_) {
    return 0;
  }
}

function readI32(address) {
  try {
    return address.readS32() | 0;
  } catch (_) {
    return 0;
  }
}

function readFloat(address) {
  try {
    const value = address.readFloat();
    return Number.isFinite(value) ? value : null;
  } catch (_) {
    return null;
  }
}

function readPointer(address) {
  try {
    return address.readPointer();
  } catch (_) {
    return ptr(0);
  }
}

function readName(weenie) {
  if (weenie.isNull()) return '';
  try {
    const name = fGetObjectName(weenie, 0, 0);
    return name.isNull() ? '' : name.readUtf8String();
  } catch (_) {
    return '';
  }
}

function readPString(field) {
  const inner = readPointer(field);
  if (inner.isNull()) return '';
  try {
    return inner.add(0x14).readUtf8String();
  } catch (_) {
    return '';
  }
}

function dumpWeenie(iid) {
  let weenie = ptr(0);
  try {
    weenie = fGetWeenie(iid >>> 0);
  } catch (_) {
    return { iid: hex(iid), error: 'GetWeenie faulted' };
  }
  if (weenie.isNull()) return { iid: hex(iid), weenie: null };
  return {
    iid: hex(iid),
    weenie: weenie.toString(),
    name: readName(weenie),
    wcid: hex(readU32(weenie.add(WEENIE_WCID))),
    containerIid: hex(readU32(weenie.add(WEENIE_CONTAINER))),
    itemType: hex(readU32(weenie.add(WEENIE_ITEM_TYPE))),
    value: readU32(weenie.add(WEENIE_VALUE)),
    stackSize: readU32(weenie.add(WEENIE_STACK_SIZE)),
    maxStackSize: readU32(weenie.add(WEENIE_MAX_STACK_SIZE)),
    burden: readU32(weenie.add(WEENIE_BURDEN)),
    itemCapacity: readU32(weenie.add(WEENIE_ITEMS_CAPACITY)),
    containerCapacity: readU32(weenie.add(WEENIE_CONTAINERS_CAPACITY)),
    useability: readU32(weenie.add(WEENIE_USEABILITY)),
    uiEffects: readU32(weenie.add(WEENIE_UI_EFFECTS)),
    baseIconDid: hex(readU32(weenie.add(WEENIE_ICON))),
    overlayIconDid: hex(readU32(weenie.add(WEENIE_ICON_OVERLAY))),
    underlayIconDid: hex(readU32(weenie.add(WEENIE_ICON_UNDERLAY)))
  };
}

function dumpProfile(profile) {
  if (profile.isNull()) return null;
  const currencyResult = Memory.alloc(4);
  currencyResult.writeU32(0);
  let currency = 0;
  try {
    fVendorTradeCurrency(profile, currencyResult);
    currency = currencyResult.readU32() >>> 0;
  } catch (_) {
    currency = 0;
  }
  return {
    address: profile.toString(),
    vtable: rvaOf(readPointer(profile)),
    itemTypes: hex(readU32(profile.add(0x04))),
    minValue: readI32(profile.add(0x08)),
    maxValue: readI32(profile.add(0x0c)),
    magic: readI32(profile.add(0x10)),
    buyPriceMultiplier: readFloat(profile.add(0x14)),
    sellPriceMultiplier: readFloat(profile.add(0x18)),
    tradeId: hex(readU32(profile.add(0x1c))),
    tradeNum: readI32(profile.add(0x20)),
    tradeName: readPString(profile.add(0x24)),
    currencyWcid: hex(currency)
  };
}

function priceStockItem(profile, pwd, amount) {
  if (profile.isNull() || pwd.isNull()) return null;
  try {
    return fVendorSellPrice(profile, pwd, Math.max(1, amount)) | 0;
  } catch (_) {
    return null;
  }
}

function dumpList(list, profile, maxItems) {
  if (list.isNull()) return null;
  const declared = readU32(list.add(LIST_COUNT));
  let node = readPointer(list.add(LIST_HEAD));
  const tail = readPointer(list.add(LIST_TAIL));
  const items = [];
  const seen = {};
  let malformed = false;
  const limit = Math.min(maxItems || 256, 2048);
  while (!node.isNull() && items.length < limit) {
    const key = node.toString();
    if (seen[key]) {
      malformed = true;
      break;
    }
    seen[key] = true;
    const amount = readI32(node.add(ITEM_PROFILE_AMOUNT));
    const iid = readU32(node.add(ITEM_PROFILE_IID));
    const pwd = readPointer(node.add(ITEM_PROFILE_PWD));
    const weenie = dumpWeenie(iid);
    const item = {
      ordinal: items.length,
      node: key,
      prev: readPointer(node.add(ITEM_NODE_PREV)).toString(),
      amount: amount,
      iid: hex(iid),
      pwd: pwd.toString(),
      weenie: weenie.weenie || null,
      name: weenie.name || '',
      wcid: weenie.wcid || '0x00000000',
      containerIid: weenie.containerIid || '0x00000000',
      itemType: weenie.itemType || '0x00000000',
      value: weenie.value || 0,
      stackSize: weenie.stackSize || 0,
      maxStackSize: weenie.maxStackSize || 0,
      burden: weenie.burden || 0,
      itemCapacity: weenie.itemCapacity || 0,
      containerCapacity: weenie.containerCapacity || 0,
      useability: weenie.useability || 0,
      uiEffects: weenie.uiEffects || 0,
      baseIconDid: weenie.baseIconDid || '0x00000000',
      overlayIconDid: weenie.overlayIconDid || '0x00000000',
      underlayIconDid: weenie.underlayIconDid || '0x00000000'
    };
    const unitPrice = priceStockItem(profile, pwd, 1);
    if (unitPrice !== null) capturedUnitPrices[item.iid] = unitPrice;
    item.unitPrice = unitPrice !== null
      ? unitPrice
      : (capturedUnitPrices[item.iid] === undefined
        ? null
        : capturedUnitPrices[item.iid]);
    item.fullAmountPrice = priceStockItem(
      profile, pwd, amount > 0 ? amount : 1);
    items.push(item);
    node = readPointer(node.add(ITEM_NODE_NEXT));
  }
  return {
    address: list.toString(),
    vtable: rvaOf(readPointer(list)),
    head: readPointer(list.add(LIST_HEAD)).toString(),
    tail: tail.toString(),
    declaredCount: declared,
    walkedCount: items.length,
    truncated: !node.isNull(),
    malformed: malformed || items.length !== declared,
    items: items
  };
}

function scanVendorIidOffset(self, iid) {
  if (self.isNull() || iid === 0) return -1;
  const pattern = [];
  for (let shift = 0; shift < 32; shift += 8) {
    pattern.push(((iid >>> shift) & 0xff).toString(16).padStart(2, '0'));
  }
  try {
    const hits = Memory.scanSync(self, 0x648, pattern.join(' '));
    return hits.length === 1 ? hits[0].address.sub(self).toInt32() : -1;
  } catch (_) {
    return -1;
  }
}

function updateCommittedLayout(self, iid, profile, list, mode) {
  vendorUi = self;
  vendorIid = iid >>> 0;
  vendorProfile = profile;
  stockList = list;
  shopMode = mode >>> 0;
  vendorIidOffset = scanVendorIidOffset(self, vendorIid);
  ++openSerial;
}

function dumpCommitted(maxItems) {
  if (vendorUi.isNull() || vendorIid === 0 || vendorIidOffset < 0) {
    return {
      active: false,
      openSerial: openSerial,
      vendorUi: vendorUi.toString(),
      vendorIid: hex(vendorIid),
      vendorIidOffset: vendorIidOffset
    };
  }
  const offset = vendorIidOffset;
  const liveVendor = readU32(vendorUi.add(offset));
  const liveProfile = readPointer(vendorUi.add(offset + 4));
  const liveStock = readPointer(vendorUi.add(offset + 8));
  const buyList = vendorUi.add(offset + 12);
  const sellList = vendorUi.add(offset + 28);
  return {
    active: liveVendor === vendorIid && !liveProfile.isNull() && !liveStock.isNull(),
    openSerial: openSerial,
    vendorUi: vendorUi.toString(),
    vendorIidOffset: offset,
    vendorIid: hex(liveVendor),
    shopMode: shopMode,
    profile: dumpProfile(liveProfile),
    stock: dumpList(liveStock, liveProfile, maxItems),
    stagedBuy: dumpList(buyList, liveProfile, maxItems),
    stagedSell: dumpList(sellList, liveProfile, maxItems),
    itemsUi: readPointer(vendorUi.add(offset + 44)).toString(),
    buyUi: readPointer(vendorUi.add(offset + 48)).toString(),
    sellUi: readPointer(vendorUi.add(offset + 52)).toString(),
    totalValue: readI32(vendorUi.add(offset + 56)),
    lastSale: readI32(vendorUi.add(offset + 60)),
    addItemCalls: addItemCalls.slice(-64)
  };
}

function checkedAttach(name, rva, callbacks) {
  const target = base.add(rva);
  const first = readU32(target) & 0xff;
  if (first === 0 || first === 0xcc) {
    send({ type: 'install_skip', name: name, rva: hex(rva), firstByte: first });
    return;
  }
  Interceptor.attach(target, callbacks);
}

checkedAttach('RecvNoticeOpenVendor', HOOKS.RecvNoticeOpenVendor, {
  onEnter(args) {
    this.self = this.context.ecx;
    this.iid = args[0].toUInt32() >>> 0;
    this.profile = args[1];
    this.list = args[2];
    this.mode = args[3].toUInt32() >>> 0;
    capturedUnitPrices = {};
    send({
      type: 'recv_open_vendor',
      self: this.self.toString(),
      vendorIid: hex(this.iid),
      profile: dumpProfile(this.profile),
      stock: dumpList(this.list, this.profile, 64),
      shopMode: this.mode
    });
  },
  onLeave() {
    updateCommittedLayout(this.self, this.iid, this.profile, this.list, this.mode);
    send({ type: 'vendor_committed', snapshot: dumpCommitted(64) });
  }
});

checkedAttach('OpenVendor', HOOKS.OpenVendor, {
  onEnter(args) {
    this.self = this.context.ecx;
    this.iid = args[0].toUInt32() >>> 0;
    this.profile = args[1];
    this.list = args[2];
    this.mode = args[3].toUInt32() >>> 0;
    addItemCalls = [];
  },
  onLeave() {
    updateCommittedLayout(this.self, this.iid, this.profile, this.list, this.mode);
    send({ type: 'open_vendor_return', snapshot: dumpCommitted(64) });
  }
});

checkedAttach('CloseVendor', HOOKS.CloseVendor, {
  onEnter(args) {
    send({
      type: 'close_vendor',
      self: this.context.ecx.toString(),
      updating: args[0].toUInt32() !== 0,
      snapshot: dumpCommitted(16)
    });
  },
  onLeave() {
    vendorIid = 0;
    vendorProfile = ptr(0);
    stockList = ptr(0);
    vendorIidOffset = -1;
  }
});

checkedAttach('RecvNoticeCloseVendor', HOOKS.RecvNoticeCloseVendor, {
  onEnter(args) {
    send({
      type: 'recv_close_vendor',
      self: this.context.ecx.toString(),
      updating: args[0].toUInt32() !== 0
    });
  }
});

checkedAttach('OnObjectRangeExit', HOOKS.OnObjectRangeExit, {
  onEnter(args) {
    send({
      type: 'vendor_range_exit',
      self: this.context.ecx.toString(),
      iid: hex(args[0].toUInt32())
    });
  }
});

checkedAttach('AddItem', HOOKS.AddItem, {
  onEnter(args) {
    addItemCalls.push({
      iid: hex(args[1].toUInt32()),
      ordinal: args[2].toInt32(),
      replace: args[3].toInt32(),
      includeContents: args[4].toInt32(),
      requireAcceptable: args[5].toInt32(),
      arg7: args[6].toInt32(),
      arg8: args[7].toInt32()
    });
    if (addItemCalls.length > 256) addItemCalls.shift();
  }
});

// Observation-only: P5a must never call this network dispatch leaf.
checkedAttach('SendShopEvent', HOOKS.SendShopEvent, {
  onEnter(args) {
    send({
      type: 'shop_event_observed',
      self: this.context.ecx.toString(),
      vendorIid: hex(args[0].toUInt32()),
      list: args[1].toString(),
      altCurrencyId: hex(args[2].toUInt32()),
      shopEvent: args[3].toUInt32()
    });
  }
});

rpc.exports = {
  snapshot(maxItems) {
    return dumpCommitted(maxItems || 256);
  },
  meta() {
    return {
      base: base.toString(),
      size: client.size,
      hooks: HOOKS,
      vendorIid: hex(vendorIid),
      vendorIidOffset: vendorIidOffset
    };
  },
  disassemble(rva, instructionCount) {
    return disassemble(rva, instructionCount || 64);
  }
};

send({ type: 'ready', base: base.toString(), hooks: HOOKS });
