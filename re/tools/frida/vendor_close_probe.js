// vendor_close_probe.js -- prove the P3-18a vendor close path (ADR 0017 s19).
//
// Phase 1 (read-only): trace the retail vendor close chain -- UIElement::SetVisible
// on the gmVendorUI, UpdateForParentVisibilityChange, gmVendorUI::OnVisibilityChanged,
// ResetShopState, ClientUISystem::CloseVendor and the CloseVendor notice fan-out --
// and, once per main-thread tick (ClientUISystem::UseTime; EndScene does not fire
// in the sim_only render mode), report the state the teardown depends on:
// UIElement::IsVisible(vendorUi), the OnVisibilityChanged gate bit 17 of
// vendorUi+0x554, shopVendorID (+0x608), the profile/list pointers, the buy/sell
// staging heads and ClientUISystem::vendorID (+0x20).
//
// Phase 2 (act once): rpc armClose(expectedIid, force) makes the next UseTime call
// ClientUISystem::CloseVendor(GetUISystem(), false) -- retail's own system-level
// close -- and report the post conditions. Without force the call is skipped unless
// ClientUISystem::vendorID equals expectedIid.
//
// The bridge MinHooks OpenVendor, gmVendorUI::CloseVendor, RecvNotice_CloseVendor and
// OnObjectRangeExit; this probe does not attach to those (their callers show up as
// return addresses on the functions it does trace).
'use strict';

const client = Process.getModuleByName('acclient.exe');
const base = client.base;
const moduleEnd = base.add(client.size);

const FN = {
  UseTime: { rva: 0x165f90, prologue: '83ec185355' },
  CSCloseVendor: { rva: 0x164e10, prologue: '8b412085c07416' },
  SendNoticeCloseVendor: { rva: 0x2ab1d0, prologue: 'e83bf6dcff' },
  OnVisibilityChanged: { rva: 0x0c4410, prologue: '538b5c240856538bf1' },
  SetVisible: { rva: 0x062390, prologue: '515356578b3d3ce08300' },
  IsVisible: { rva: 0x0603a0, prologue: 'a13ce0830085c0' },
  UpdateForParentVisibilityChange: { rva: 0x064090, prologue: '83ec08538b5c2410' },
  ResetShopState: { rva: 0x0c32c0, prologue: '83ec10535556578bf9' },
  HandleButtonClicks: { rva: 0x0c5cc0, prologue: '81ec300100005556' }
};
// Bridge-hooked (MinHook jmp at entry) -- read only, never attached here.
const BRIDGE_HOOKED = {
  OpenVendor: 0x0c5790,
  GmCloseVendor: 0x0c3c10,
  RecvNoticeCloseVendor: 0x0c0f40,
  OnObjectRangeExit: 0x0c0f70
};

const UI_SYSTEM_GLOBAL_RVA = 0x471354;     // ClientUISystem::s_pUISystem
const UI_MANAGER_GLOBAL_RVA = 0x43e03c;    // UIElementManager singleton
const VENDOR_DIALOG_GLOBAL_RVA = 0x440534; // gmVendorUI close-confirmation dialog id
const VENDOR_VTABLE_RVA = 0x3b6780;        // gmVendorUI primary vtable

const CS_VENDOR_ID = 0x20;
const UI_OWN_VISIBLE = 0xa4;               // bit 1
const VENDOR_FLAGS = 0x554;                // bit 17 gates the OnVisibilityChanged teardown
const VENDOR_IID = 0x608;
const VENDOR_PROFILE = 0x60c;
const VENDOR_ITEM_LIST = 0x610;
const VENDOR_BUY_HEAD = 0x618;
const VENDOR_SELL_HEAD = 0x628;

function hex(value) {
  return '0x' + (value >>> 0).toString(16).padStart(8, '0');
}

function rvaOf(address) {
  if (address.compare(base) >= 0 && address.compare(moduleEnd) < 0) {
    return '0x' + address.sub(base).toString(16);
  }
  return address.toString();
}

function bytesHex(address, count) {
  const bytes = new Uint8Array(address.readByteArray(count));
  let out = '';
  for (let index = 0; index < bytes.length; ++index) {
    out += bytes[index].toString(16).padStart(2, '0');
  }
  return out;
}

const prologueFailures = [];
for (const name of Object.keys(FN)) {
  const expected = FN[name].prologue;
  const actual = bytesHex(base.add(FN[name].rva), expected.length / 2);
  if (actual !== expected) {
    prologueFailures.push({ name: name, expected: expected, actual: actual });
  }
}
const bridgeHooks = {};
for (const name of Object.keys(BRIDGE_HOOKED)) {
  bridgeHooks[name] = bytesHex(base.add(BRIDGE_HOOKED[name]), 1) === 'e9';
}

const fIsVisible = new NativeFunction(
  base.add(FN.IsVisible.rva), 'uint8', ['pointer'], 'thiscall');
const fCloseVendor = new NativeFunction(
  base.add(FN.CSCloseVendor.rva), 'void', ['pointer', 'uint32'], 'thiscall');

const vendorVtable = base.add(VENDOR_VTABLE_RVA);
let vendorUi = ptr(0);
let ticks = 0;
let lastKey = '';
let lastHeartbeat = 0;
let lastState = null;
let armed = null;
let actSerial = 0;

function isVendorUi(self) {
  try {
    return !self.isNull() && self.readPointer().equals(vendorVtable);
  } catch (error) {
    return false;
  }
}

function noteVendorUi(self, source) {
  if (!isVendorUi(self) || self.equals(vendorUi)) return;
  vendorUi = self;
  send({ type: 'vendor_ui', vendorUi: self.toString(), source: source });
}

function uiSystem() {
  return base.add(UI_SYSTEM_GLOBAL_RVA).readPointer();
}

// Main thread only: IsVisible walks the parent chain through virtual calls.
function readState() {
  const ui = uiSystem();
  const manager = base.add(UI_MANAGER_GLOBAL_RVA).readPointer();
  const state = {
    uiSystem: ui.toString(),
    csVendorId: ui.isNull() ? null : hex(ui.add(CS_VENDOR_ID).readU32()),
    uiManager: manager.toString(),
    uiRoot: manager.isNull() ? null : manager.add(0x9c).readPointer().toString(),
    dialog: hex(base.add(VENDOR_DIALOG_GLOBAL_RVA).readU32())
  };
  if (!vendorUi.isNull()) {
    const flags = vendorUi.add(VENDOR_FLAGS).readU32();
    state.vendorUi = vendorUi.toString();
    state.isVisible = fIsVisible(vendorUi);
    state.ownVisible = (vendorUi.add(UI_OWN_VISIBLE).readU32() >>> 1) & 1;
    state.flags554 = hex(flags);
    state.gate17 = (flags >>> 17) & 1;
    state.shopVendorId = hex(vendorUi.add(VENDOR_IID).readU32());
    state.profile = vendorUi.add(VENDOR_PROFILE).readPointer().toString();
    state.itemList = vendorUi.add(VENDOR_ITEM_LIST).readPointer().toString();
    state.buyHead = vendorUi.add(VENDOR_BUY_HEAD).readPointer().toString();
    state.sellHead = vendorUi.add(VENDOR_SELL_HEAD).readPointer().toString();
  }
  return state;
}

function runArmedClose() {
  const request = armed;
  armed = null;
  const serial = ++actSerial;
  let result;
  try {
    const before = readState();
    const ui = uiSystem();
    const liveId = ui.isNull() ? 0 : ui.add(CS_VENDOR_ID).readU32();
    if (ui.isNull()) {
      result = { type: 'close_skipped', serial: serial, reason: 'no ClientUISystem', before: before };
    } else if (!request.force && liveId !== request.expectedIid) {
      result = { type: 'close_skipped', serial: serial,
                 reason: 'vendorID ' + hex(liveId) + ' != expected ' + hex(request.expectedIid),
                 before: before };
    } else {
      send({ type: 'close_calling', serial: serial, before: before });
      fCloseVendor(ui, 0);
      result = { type: 'close_called', serial: serial, before: before, after: readState() };
    }
  } catch (error) {
    result = { type: 'close_error', serial: serial, message: String(error) };
  }
  send(result);
}

function installHooks() {
  Interceptor.attach(base.add(FN.UseTime.rva), {
    onEnter() {
      ++ticks;
      try {
        if (armed !== null) runArmedClose();
        const state = readState();
        lastState = state;
        const key = JSON.stringify(state);
        const now = Date.now();
        if (key !== lastKey) {
          lastKey = key;
          send({ type: 'state', tick: ticks, state: state });
        } else if (now - lastHeartbeat > 5000) {
          lastHeartbeat = now;
          send({ type: 'heartbeat', tick: ticks });
        }
      } catch (error) {
        send({ type: 'tick_error', message: String(error) });
      }
    }
  });

  Interceptor.attach(base.add(FN.SetVisible.rva), {
    onEnter(args) {
      this.self = this.context.ecx;
      this.watch = isVendorUi(this.self);
      if (!this.watch) return;
      noteVendorUi(this.self, 'SetVisible');
      this.arg = args[0].toUInt32() & 0xff;
      this.before = fIsVisible(this.self);
      this.caller = rvaOf(this.returnAddress);
    },
    onLeave() {
      if (!this.watch) return;
      send({
        type: 'set_visible', arg: this.arg, caller: this.caller,
        isVisibleBefore: this.before, isVisibleAfter: fIsVisible(this.self),
        ownVisible: (this.self.add(UI_OWN_VISIBLE).readU32() >>> 1) & 1
      });
    }
  });

  Interceptor.attach(base.add(FN.UpdateForParentVisibilityChange.rva), {
    onEnter(args) {
      if (!isVendorUi(this.context.ecx)) return;
      send({ type: 'update_for_parent_visibility', arg: args[0].toUInt32() & 0xff,
             caller: rvaOf(this.returnAddress) });
    }
  });

  Interceptor.attach(base.add(FN.OnVisibilityChanged.rva), {
    onEnter(args) {
      const self = this.context.ecx;
      noteVendorUi(self, 'OnVisibilityChanged');
      const flags = self.add(VENDOR_FLAGS).readU32();
      send({ type: 'on_visibility_changed', arg: args[0].toUInt32() & 0xff,
             gate17: (flags >>> 17) & 1, shopVendorId: hex(self.add(VENDOR_IID).readU32()),
             caller: rvaOf(this.returnAddress) });
    }
  });

  Interceptor.attach(base.add(FN.ResetShopState.rva), {
    onEnter(args) {
      noteVendorUi(this.context.ecx, 'ResetShopState');
      send({ type: 'reset_shop_state', arg: args[0].toUInt32() & 0xff,
             shopVendorId: hex(this.context.ecx.add(VENDOR_IID).readU32()),
             caller: rvaOf(this.returnAddress) });
    }
  });

  Interceptor.attach(base.add(FN.CSCloseVendor.rva), {
    onEnter(args) {
      send({ type: 'cs_close_vendor', arg: args[0].toUInt32() & 0xff,
             vendorId: hex(this.context.ecx.add(CS_VENDOR_ID).readU32()),
             caller: rvaOf(this.returnAddress) });
    }
  });

  Interceptor.attach(base.add(FN.SendNoticeCloseVendor.rva), {
    onEnter(args) {
      send({ type: 'send_notice_close_vendor', arg: args[0].toUInt32() & 0xff,
             caller: rvaOf(this.returnAddress) });
    }
  });

  Interceptor.attach(base.add(FN.HandleButtonClicks.rva), {
    onEnter(args) {
      send({ type: 'handle_button_clicks', arg0: hex(args[0].toUInt32()),
             caller: rvaOf(this.returnAddress) });
    }
  });
}

if (prologueFailures.length === 0) {
  installHooks();
  send({ type: 'ready', base: base.toString(), bridgeHooks: bridgeHooks });
} else {
  send({ type: 'install_skip', prologueFailures: prologueFailures, bridgeHooks: bridgeHooks });
}

rpc.exports = {
  status() {
    return { ticks: ticks, vendorUi: vendorUi.toString(), armed: armed !== null,
             lastState: lastState, installed: prologueFailures.length === 0 };
  },
  armClose(expectedIid, force) {
    if (prologueFailures.length !== 0) throw new Error('hooks not installed');
    if (armed !== null) throw new Error('a close is already armed');
    armed = { expectedIid: expectedIid >>> 0, force: !!force };
    return { armed: true };
  }
};
