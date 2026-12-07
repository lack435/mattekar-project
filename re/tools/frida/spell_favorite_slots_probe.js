// Read-only companion to spell_favorite_probe.js (issue #2191): for each spell tab, the item
// list's slot count, the submenu's num_spells, and the list's 0x10000015 attribute that
// UIElement_ItemList::InsertSpellShortcut tests before it inserts without a trailing empty slot
// (attribute != -1 there returns a null item, which SpellCastSubMenu::AddFavorite then uses).
// UIElement::GetAttribute_Int (RVA 0x060B30, thiscall(this, attr, int* out) -> bool) is a getter;
// it runs on the render thread from an EndScene entry listener, once.
'use strict';
const B = Process.getModuleByName('acclient.exe').base;
const GET_ATTRIBUTE_INT = 0x060B30;
const PROLOGUE = '83ec0c8b0153568b742418';
function hex(p, n) {
  return Array.from(new Uint8Array(p.readByteArray(n))).map((x) => x.toString(16).padStart(2, '0')).join('');
}
function spellUi() {
  const manager = B.add(0x43E03C).readPointer();
  const data = manager.add(0x14).readPointer();
  const count = manager.add(0x1C).readU32();
  for (let i = 0; i < count && i < 65536; i++) {
    const element = data.add(i * 4).readPointer();
    if (element.isNull()) continue;
    const vt = element.readPointer().sub(B).toUInt32();
    if (vt !== 0x3C5FB8 && vt !== 0x3BDC98) continue;
    const children = element.add(0x5FC).readPointer();
    for (let c = 0; c < 2; c++) {
      if (children.add(c * 12 + 4).readU32() === 22) return children.add(c * 12).readPointer();
    }
  }
  return ptr(0);
}
// #include _endscene.js
let done = false;
try {
  if (hex(B.add(GET_ATTRIBUTE_INT), PROLOGUE.length / 2) !== PROLOGUE) throw new Error('prologue mismatch');
  const getAttribute = new NativeFunction(B.add(GET_ATTRIBUTE_INT), 'uint8', ['pointer', 'uint32', 'pointer'], 'thiscall');
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      if (done) return;
      done = true;
      try {
        const ui = spellUi();
        const combat = B.add(0x47166C).readPointer().add(0x1C).readU32();
        const out = Memory.alloc(4);
        const tabs = [];
        for (let tab = 0; tab < 8; tab++) {
          const sub = ui.add(0x628 + tab * 28);
          const list = sub.add(4).readPointer();
          out.writeS32(12345);
          const found = getAttribute(list, 0x10000015, out);
          tabs.push({ tab, num_spells: sub.add(0x10).readU32(), slots: list.add(0x610).readU32(),
            attr_found: found, attr: out.readS32() });
        }
        send({ type: 'slots', combat_mode: combat, tabs });
      } catch (e) {
        send({ type: 'error', error: String(e) });
      }
    },
  });
} catch (e) {
  send({ type: 'probe_error', error: String(e) });
}
