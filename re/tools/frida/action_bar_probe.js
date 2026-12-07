// Read-only discovery probe for the client-authored mutually exclusive action bar.
//
// Run through the ac-bridge `run_frida_probe` MCP tool. The script performs only
// bounded memory reads: it does not call UI or spell-table functions, switch combat
// mode, cast, or mutate favorite lists. See re/offsets/action-bar.md for the facts
// promoted from live runs of this probe.
'use strict';

const m = Process.getModuleByName('acclient.exe');

const GLOBALS = {
  UiElementManager: 0x43E03C,
  PlayerSystem: 0x47119C,
  MagicSystem: 0x47144C,
  CombatSystem: 0x47166C,
  ObjectMaint: 0x442ADC,
  ClientTime: 0x4379A8,
};

// UIElementManager::m_elementList is a SmartArray<UIElement*, 1> at +0x14.
const UI_MGR_ELEMENTS = 0x14;
const SMART_DATA = 0x00;
const SMART_NUM = 0x08;

// Retail vtables. Instances of the floaty subclass retain the derived vtable.
const VT_GM_COMBAT_PANEL = 0x3C5FB8;
const VT_GM_FLOATY_COMBAT_PANEL = 0x3BDC98;

// gmCombatPanelUI fields (PDB + reconstructed type).
const PANEL_CHILDREN = 0x5FC;
const PANEL_CURRENT = 0x608;
const PANEL_DEFAULT = 0x60C;
const PANEL_CHILD_SIZE = 12;

// gmSpellcastingUI and SpellCastSubMenu fields. The open-tab getter at RVA
// 0x0C6500 reads spellUI+0x5FC, then the selected element id at tabView+0x6D8.
// Reading the same two fields directly keeps this probe passive.
const SPELL_UI_TAB_VIEW = 0x5FC;
const SPELL_UI_SUBMENUS = 0x628;
const TABBED_SELECTED_ID = 0x6D8;
const SUBMENU_SIZE = 28;
const SUBMENU_ITEM_LIST = 0x04;
const SUBMENU_SELECTED_SPELL = 0x0C;
const SUBMENU_NUM_SPELLS = 0x10;
const SUBMENU_TAB_INDEX = 0x14;
const SUBMENU_ENDOWMENT_SELECTED = 0x18;
const ITEM_LIST_NUM_ITEMS = 0x610;

// Seven tabs use consecutive element ids. The eighth uses the layout-specific id
// that the retail GetOpenSubMenuIndex switch maps to index 7.
const SPELL_TAB_FIRST_ID = 0x100000AA;
const SPELL_TAB_LAST_ID = 0x100000B0;
const SPELL_TAB_EIGHT_ID = 0x100005C3;

// CPlayerSystem::playerModule begins at +0x30. CPlayerModule contains Interface(4)
// then PlayerModule; PlayerModule::favorite_spells_[8] begins at +0x08.
const PS_FAVORITES = 0x3C;
const FAVORITE_TAB_COUNT = 8;
const PACKABLE_LIST_SIZE = 16;
const LIST_HEAD = 0x04;
const LIST_COUNT = 0x0C;
const LIST_NODE_NEXT = 0x04;

// Local player and cooldown chain.
const PS_PLAYER_IID = 0x1E8;
const OBJMAINT_WEENIE_TABLE = 180;
const HASH_MASK = 0x04;
const HASH_SHIFT = 0x08;
const HASH_BUCKETS = 0x0C;
const HASH_NODE_NEXT = 0x04;
const HASH_NODE_IID = 0x08;
const WEENIE_QUALITIES = 0x14C;
const QUALITIES_ENCHANTMENT_REGISTRY = 0x70;
const ENCHANTMENT_COOLDOWN_LIST = 0x0C;
const ENCHANTMENT_LIST_HEAD = 0x04;
const ENCHANTMENT_LIST_COUNT = 0x0C;
const ENCHANTMENT_ID = 0x04;
const ENCHANTMENT_START_TIME = 0x18;
const ENCHANTMENT_DURATION = 0x20;
const ENCHANTMENT_NODE_NEXT = 0x50;

// ClientMagicSystem and CSpellTable layout, already live-verified by cast.js.
const MAGIC_SPELL_TABLE = 0x10;
const MAGIC_SELECTED_SPELL = 0x18;
const SPELL_TABLE_BUCKETS = 0x40;
const SPELL_TABLE_SIZE = 0x44;
const SPELL_NODE_DATA = 0x08;
const SPELL_NODE_NEXT = 0x98;

// CSpellBase (144 bytes).
const SPELL_NAME = 0x04;
const SPELL_DESC = 0x08;
const SPELL_SCHOOL = 0x0C;
const SPELL_ICON = 0x10;
const SPELL_CATEGORY = 0x14;
const SPELL_BITFIELD = 0x18;
const SPELL_BASE_MANA = 0x1C;
const SPELL_POWER = 0x2C;
const SPELL_RECOVERY_INTERVAL = 0x70;
const SPELL_DISPLAY_ORDER = 0x7C;
const SPELL_TARGET_TYPE = 0x80;

// AC PString buffers store nibble-swapped bytes.
const REFBUF_LEN = 0x08;
const REFBUF_DATA = 0x14;

function ptrText(p) {
  return p && !p.isNull() ? p.toString() : '0x0';
}

function readGlobalPtr(name) {
  return m.base.add(GLOBALS[name]).readPointer();
}

function readNibbleString(field, maxLen) {
  const buffer = field.readPointer();
  if (buffer.isNull()) return null;
  const len = buffer.add(REFBUF_LEN).readU32();
  if (len === 0 || len > maxLen) return null;
  const raw = new Uint8Array(buffer.add(REFBUF_DATA).readByteArray(len));
  let out = '';
  for (const value of raw) {
    const decoded = ((value >> 4) | (value << 4)) & 0xFF;
    if (decoded === 0) break;
    out += String.fromCharCode(decoded);
  }
  return out.length ? out : null;
}

function spellMetadataFor(wantedIds) {
  const wanted = new Set(wantedIds);
  const out = {};
  if (wanted.size === 0) return out;

  const magic = readGlobalPtr('MagicSystem');
  if (magic.isNull()) return out;
  const table = magic.add(MAGIC_SPELL_TABLE).readPointer();
  if (table.isNull()) return out;
  const buckets = table.add(SPELL_TABLE_BUCKETS).readPointer();
  const size = table.add(SPELL_TABLE_SIZE).readU32();
  if (buckets.isNull() || size === 0 || size > 0x10000) return out;

  for (let bucket = 0; bucket < size && wanted.size; bucket++) {
    let node = buckets.add(bucket * 4).readPointer();
    let guard = 0;
    while (!node.isNull() && guard++ < 4096) {
      const id = node.readU32() >>> 0;
      if (wanted.has(id)) {
        const base = node.add(SPELL_NODE_DATA);
        out[id] = {
          id,
          name: readNibbleString(base.add(SPELL_NAME), 256),
          description: readNibbleString(base.add(SPELL_DESC), 2048),
          school: base.add(SPELL_SCHOOL).readU32() >>> 0,
          iconId: base.add(SPELL_ICON).readU32() >>> 0,
          category: base.add(SPELL_CATEGORY).readU32() >>> 0,
          bitfield: base.add(SPELL_BITFIELD).readU32() >>> 0,
          baseMana: base.add(SPELL_BASE_MANA).readS32(),
          power: base.add(SPELL_POWER).readS32(),
          recoveryInterval: base.add(SPELL_RECOVERY_INTERVAL).readDouble(),
          displayOrder: base.add(SPELL_DISPLAY_ORDER).readS32(),
          targetType: base.add(SPELL_TARGET_TYPE).readU32() >>> 0,
        };
        wanted.delete(id);
      }
      node = node.add(SPELL_NODE_NEXT).readPointer();
    }
  }
  return out;
}

function favoriteTabs(playerSystem) {
  const tabs = [];
  const allIds = [];
  for (let tab = 0; tab < FAVORITE_TAB_COUNT; tab++) {
    const list = playerSystem.add(PS_FAVORITES + tab * PACKABLE_LIST_SIZE);
    const declaredCount = list.add(LIST_COUNT).readU32();
    const spells = [];
    let node = list.add(LIST_HEAD).readPointer();
    let guard = 0;
    while (!node.isNull() && guard++ < 512) {
      const id = node.readU32() >>> 0;
      spells.push(id);
      allIds.push(id);
      node = node.add(LIST_NODE_NEXT).readPointer();
    }
    tabs.push({
      tab,
      declaredCount,
      spells,
      countMismatch: declaredCount !== spells.length,
      walkTruncated: !node.isNull(),
    });
  }
  return { tabs, allIds };
}

function activeSpellTab(spellUi) {
  if (spellUi.isNull()) return { elementId: 0, index: null };
  const tabView = spellUi.add(SPELL_UI_TAB_VIEW).readPointer();
  if (tabView.isNull()) return { elementId: 0, index: null };
  const elementId = tabView.add(TABBED_SELECTED_ID).readU32() >>> 0;
  let index = null;
  if (elementId >= SPELL_TAB_FIRST_ID && elementId <= SPELL_TAB_LAST_ID) {
    index = elementId - SPELL_TAB_FIRST_ID;
  } else if (elementId === SPELL_TAB_EIGHT_ID) {
    index = 7;
  }
  return { elementId, index };
}

function spellUiState(spellUi) {
  if (spellUi.isNull()) return null;
  const submenus = [];
  for (let index = 0; index < FAVORITE_TAB_COUNT; index++) {
    const submenu = spellUi.add(SPELL_UI_SUBMENUS + index * SUBMENU_SIZE);
    const itemList = submenu.add(SUBMENU_ITEM_LIST).readPointer();
    submenus.push({
      index,
      tabIndex: submenu.add(SUBMENU_TAB_INDEX).readS32(),
      selectedSpell: submenu.add(SUBMENU_SELECTED_SPELL).readU32() >>> 0,
      declaredSpellCount: submenu.add(SUBMENU_NUM_SPELLS).readU32(),
      itemListCount: itemList.isNull() ? null : itemList.add(ITEM_LIST_NUM_ITEMS).readU32(),
      endowmentSelected: submenu.add(SUBMENU_ENDOWMENT_SELECTED).readU8() !== 0,
    });
  }
  return { activeTab: activeSpellTab(spellUi), submenus };
}

function weenieFor(objMaint, iid) {
  if (objMaint.isNull() || iid === 0) return ptr(0);
  const table = objMaint.add(OBJMAINT_WEENIE_TABLE);
  const mask = table.add(HASH_MASK).readU32();
  const shift = table.add(HASH_SHIFT).readU32() & 31;
  const buckets = table.add(HASH_BUCKETS).readPointer();
  if (buckets.isNull() || mask === 0 || mask >= 0x10000 || ((mask + 1) & mask) !== 0) {
    return ptr(0);
  }
  const bucket = (((iid >>> shift) ^ iid) & mask) >>> 0;
  let node = buckets.add(bucket * 4).readPointer();
  let guard = 0;
  while (!node.isNull() && guard++ < 4096) {
    if ((node.add(HASH_NODE_IID).readU32() >>> 0) === iid) return node;
    node = node.add(HASH_NODE_NEXT).readPointer();
  }
  return ptr(0);
}

function cooldownState(playerSystem, favoriteIds) {
  const clientTime = m.base.add(GLOBALS.ClientTime).readDouble();
  const playerIid = playerSystem.add(PS_PLAYER_IID).readU32() >>> 0;
  const objMaint = readGlobalPtr('ObjectMaint');
  const weenie = weenieFor(objMaint, playerIid);
  const entries = [];
  if (weenie.isNull()) return { clientTime, playerIid, entries, bySpell: {} };
  const qualities = weenie.add(WEENIE_QUALITIES).readPointer();
  if (qualities.isNull()) return { clientTime, playerIid, entries, bySpell: {} };
  const registry = qualities.add(QUALITIES_ENCHANTMENT_REGISTRY).readPointer();
  if (registry.isNull()) return { clientTime, playerIid, entries, bySpell: {} };
  const list = registry.add(ENCHANTMENT_COOLDOWN_LIST).readPointer();
  if (list.isNull()) return { clientTime, playerIid, entries, bySpell: {} };

  const declaredCount = list.add(ENCHANTMENT_LIST_COUNT).readU32();
  let node = list.add(ENCHANTMENT_LIST_HEAD).readPointer();
  let guard = 0;
  while (!node.isNull() && guard++ < 512) {
    const enchantmentId = node.add(ENCHANTMENT_ID).readU32() >>> 0;
    const startTime = node.add(ENCHANTMENT_START_TIME).readDouble();
    const duration = node.add(ENCHANTMENT_DURATION).readDouble();
    entries.push({
      enchantmentId,
      spellId: enchantmentId & 0xFFFF,
      startTime,
      duration,
      remaining: Math.max(0, startTime + duration - clientTime),
    });
    node = node.add(ENCHANTMENT_NODE_NEXT).readPointer();
  }
  const bySpell = {};
  for (const id of favoriteIds) {
    const entry = entries.find((candidate) => candidate.spellId === id && candidate.remaining > 0);
    if (entry) bySpell[id] = entry.remaining;
  }
  return { clientTime, playerIid, declaredCount, entries, walkTruncated: !node.isNull(), bySpell };
}

function combatPanels() {
  const manager = readGlobalPtr('UiElementManager');
  if (manager.isNull()) return { manager: '0x0', elementCount: 0, panels: [] };
  const array = manager.add(UI_MGR_ELEMENTS);
  const data = array.add(SMART_DATA).readPointer();
  const count = array.add(SMART_NUM).readU32();
  const panels = [];
  if (data.isNull() || count > 0x10000) {
    return { manager: ptrText(manager), elementCount: count, panels };
  }

  for (let index = 0; index < count; index++) {
    const element = data.add(index * 4).readPointer();
    if (element.isNull()) continue;
    const vtable = element.readPointer();
    const vtableRva = vtable.sub(m.base).toUInt32();
    if (vtableRva !== VT_GM_COMBAT_PANEL &&
        vtableRva !== VT_GM_FLOATY_COMBAT_PANEL) continue;

    const childrenArray = element.add(PANEL_CHILDREN);
    const childData = childrenArray.add(SMART_DATA).readPointer();
    const childCount = childrenArray.add(SMART_NUM).readU32();
    const current = element.add(PANEL_CURRENT).readPointer();
    const defaultPanel = element.add(PANEL_DEFAULT).readPointer();
    const children = [];
    let spellUi = ptr(0);
    if (!childData.isNull() && childCount <= 32) {
      for (let childIndex = 0; childIndex < childCount; childIndex++) {
        const record = childData.add(childIndex * PANEL_CHILD_SIZE);
        const child = record.readPointer();
        const panelId = record.add(4).readU32() >>> 0;
        if (panelId === 22) spellUi = child;
        children.push({
          index: childIndex,
          child: ptrText(child),
          panelId,
          shouldBeDefault: record.add(8).readU8() !== 0,
          isCurrent: child.equals(current),
          isDefault: child.equals(defaultPanel),
          vtableRva: child.isNull() ? null : child.readPointer().sub(m.base).toUInt32(),
        });
      }
    }
    panels.push({
      element: ptrText(element),
      vtableRva,
      childCount,
      current: ptrText(current),
      defaultPanel: ptrText(defaultPanel),
      children,
      spellUi: spellUiState(spellUi),
    });
  }
  return { manager: ptrText(manager), elementCount: count, panels };
}

function snapshot() {
  const playerSystem = readGlobalPtr('PlayerSystem');
  const magic = readGlobalPtr('MagicSystem');
  const combat = readGlobalPtr('CombatSystem');
  if (playerSystem.isNull()) throw new Error('CPlayerSystem is null');

  const favorites = favoriteTabs(playerSystem);
  const uniqueIds = Array.from(new Set(favorites.allIds));
  const metadata = spellMetadataFor(uniqueIds);
  return {
    type: 'action_bar_snapshot',
    moduleBase: ptrText(m.base),
    playerSystem: ptrText(playerSystem),
    magicSystem: ptrText(magic),
    combatSystem: ptrText(combat),
    combatMode: combat.isNull() ? null : combat.add(0x1C).readU32() >>> 0,
    selectedSpell: magic.isNull() ? 0 : magic.add(MAGIC_SELECTED_SPELL).readU32() >>> 0,
    combatPanels: combatPanels(),
    favoriteTabs: favorites.tabs,
    cooldowns: cooldownState(playerSystem, uniqueIds),
    uniqueFavoriteCount: uniqueIds.length,
    metadata,
    missingMetadataIds: uniqueIds.filter((id) => metadata[id] === undefined),
  };
}

try {
  send(snapshot());
} catch (error) {
  send({ type: 'action_bar_probe_error', error: String(error), stack: error.stack || null });
}
