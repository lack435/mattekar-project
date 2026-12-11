"""UI gallery state data (ADR 0046 P1): the synthetic records the gallery's rows publish.

ui_gallery_states.py's STATES and BASELINE, and ui_gallery_row_calls.py's ROW_CALLS, build their
rows from these: spells and effects, contracts, inventory graphs, the character, social, vendor,
container, salvage, housing, settings, trade, chess and book records. A new window's records go
here, beside the window family they belong with.
"""
from __future__ import annotations

from dataclasses import replace

try:
    from . import ac1_shmem as ac
    from . import synthetic_shmem_ui as ui
except ImportError:  # direct script execution, or a file-path load (no package parent)
    import sys
    from pathlib import Path
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    if str(Path(__file__).resolve().parent) not in sys.path:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
    import ac1_shmem as ac
    import synthetic_shmem_ui as ui
from tools.interface_art import remastered_item_icons

_NOT_RECORDS = set(globals())


# Two icon DIDs the synthetic fixture's action bar already resolves as spell icons.
_SPELL_ICONS = (0x060029C7, 0x060029C2)
# Each spell's scarab level keys its level bubble and its bitfield its corner mark and fill
# (#2334): 0x08 self, 0x10 reversed, 0x2000 fellowship.
_MAGIC_SPELLS = tuple(
    ui.MagicSpell(spell_id, name, description, school, level,
                  icon_id=_SPELL_ICONS[index % len(_SPELL_ICONS)], bitfield=bitfield,
                  scarab_level=scarab_level)
    for index, (spell_id, name, description, school, level, bitfield, scarab_level)
    in enumerate((
        (0x0101, "Synthetic Flame Bolt I", "Shoots a bolt of synthetic flame.", 1, 1, 0, 1),
        (0x0102, "Synthetic Flame Bolt II", "A stronger synthetic flame bolt.", 1, 2, 0x10, 2),
        (0x0201, "Synthetic Heal Self I", "Restores some of your own health.", 2, 1, 0x08, 1),
        (0x0202, "Synthetic Armor Self III", "Raises your natural armor.", 2, 3, 0x08, 3),
        (0x0301, "Synthetic Blade Bane IV", "Hardens armor against blades.", 3, 4, 0x2000, 4),
        (0x0401, "Synthetic Strength Other V", "Raises a target's strength.", 4, 5, 0, 5),
        (0x0402, "Synthetic Focus Self VI", "Sharpens your own focus.", 4, 6, 0x08, 6),
        (0x0501, "Synthetic Nether Arc VII", "Hurls an arc of nether energy.", 5, 7, 0x10, 8),
    )))
# Timed effects (minutes, hours, seconds left) and a source-sustained one, both kinds.
_MAGIC_EFFECTS = (
    ui.MagicEffect(0x10202, 0x0202, helpful=True, duration_seconds=1800.0,
                   remaining_seconds=1234.0),
    ui.MagicEffect(0x10501, 0x0501, helpful=False),
    ui.MagicEffect(0x10402, 0x0402, helpful=True, duration_seconds=7200.0,
                   remaining_seconds=5025.0),
    ui.MagicEffect(0x10102, 0x0102, helpful=False, duration_seconds=60.0,
                   remaining_seconds=42.0),
)
# #2486: the same effects further drained, for the pins' greyed band: 40%, 75% and 90% of each cast spent.
_MAGIC_EFFECTS_DRAINING = (
    ui.MagicEffect(0x10202, 0x0202, helpful=True, duration_seconds=1800.0,
                   remaining_seconds=1080.0),
    ui.MagicEffect(0x10501, 0x0501, helpful=False),
    ui.MagicEffect(0x10402, 0x0402, helpful=True, duration_seconds=7200.0,
                   remaining_seconds=1800.0),
    ui.MagicEffect(0x10102, 0x0102, helpful=False, duration_seconds=60.0,
                   remaining_seconds=6.0),
)
_MAGIC_OVERFLOW = tuple(
    ui.MagicSpell(0x1000 + index,
                  ui.abi_max_text(ac.MAGIC_SPELL_NAME_MAX, f"{index:04d} "),
                  ui.abi_max_text(ac.MAGIC_SPELL_DESC_MAX),
                  1 + index % 5, 1 + index % 8, icon_id=_SPELL_ICONS[index % 2])
    for index in range(ac.MAGIC_MAX_LEARNED_SPELLS))
# Every effect slot, each on an overflow spell (so its name is at full width), both kinds,
# two in three timed at the widest duration the column draws (999:59:59).
_MAGIC_EFFECTS_OVERFLOW = tuple(
    ui.MagicEffect(0x20000 + index, _MAGIC_OVERFLOW[index].spell_id, helpful=index % 2 == 0,
                   duration_seconds=3_600_000.0 if index % 3 else 0.0,
                   remaining_seconds=3_599_999.0 if index % 3 else 0.0)
    for index in range(ac.MAGIC_MAX_EFFECTS))
_MAGIC_TABS = (0, 1)  # Spellbook, Effects

_CONTRACTS = (
    ui.Contract(101, "Synthetic Rat Culling", 1, "Thin the synthetic rat population.",
                contact_start="Synthetic Warden"),
    ui.Contract(102, "Synthetic Lost Ledger", 2, "Recover the merchant's ledger.",
                "The ledger is somewhere below the synthetic keep.",
                contact_start="Synthetic Merchant", contact_end="Synthetic Clerk"),
    ui.Contract(103, "Synthetic Night Watch", 3, "Stand watch through the night.",
                contact_end="Synthetic Captain"),
    ui.Contract(104, "Synthetic Tusker Hunt", 6, "Hunt tuskers in the synthetic hills.",
                "Tuskers slain so far are counted here.",
                contact_start="Synthetic Hunter"),
)
_CONTRACTS_OVERFLOW = tuple(
    ui.Contract(1000 + index,
                ui.abi_max_text(ac.JOURNAL_CONTRACT_NAME_MAX, f"{index:03d} "), 2,
                ui.abi_max_text(ac.JOURNAL_CONTRACT_DESC_MAX),
                ui.abi_max_text(ac.JOURNAL_CONTRACT_DESC_MAX),
                ui.abi_max_text(ac.JOURNAL_CONTACT_NAME_MAX),
                ui.abi_max_text(ac.JOURNAL_CONTACT_NAME_MAX))
    for index in range(ac.JOURNAL_MAX_CONTRACTS))

# Inventory: the fixture graph's items keep their iids (the item shortcuts and the vendor
# name them), plus a second pack, a few stacks, and the salvaging tool the Crafting session
# names. The pyreals carry the real pyreal WCID, which Housing payment matching needs. A not-valid publish collapses the
# window, so Inventory has no unavailable state; a malformed publish keeps the previous
# model, so it has no error state either.
_PYREAL_WCID = 273
_UST_IID = 0x8000000C
_INVENTORY_POPULATED = (
    # #2679: the sword is item shortcut slot 1, whose group (221) the fixture seeds running, so its paper doll
    # place shows the same cooldown as the shortcut bar.
    ui.InventoryItem(0x80000001, "Synthetic Sword", wield_location=0x100000,
                     icon_id=_SPELL_ICONS[0], cooldown_id=221),
    ui.InventoryItem(0x80000005, "Synthetic Shield", wield_location=0x200000),
    ui.InventoryItem(0x80000006, "Synthetic Ring", wield_location=0x40000),
    ui.InventoryItem(0x80000002, "Synthetic Pyreal", ordinal=0, stack_size=100,
                     max_stack_size=25000, wcid=_PYREAL_WCID),
    ui.InventoryItem(0x80000007, "Synthetic Two-Hander", ordinal=1),
    # F3b: 12 of 20 uses left, so the Inventory rows show retail's units meter on its slot.
    ui.InventoryItem(0x80000008, "Synthetic Healing Kit", ordinal=2, stack_size=7,
                     max_stack_size=10, icon_id=_SPELL_ICONS[0], structure=12, max_structure=20),
    ui.InventoryItem(0x80000009, "Synthetic Mana Stone", ordinal=3),
    ui.InventoryItem(_UST_IID, "Synthetic Salvaging Tool", ordinal=4),
    ui.InventoryItem(0x80000003, "Synthetic Pack", ordinal=0, container=True,
                     item_capacity=24),
    ui.InventoryItem(0x8000000A, "Synthetic Sack", ordinal=1, container=True,
                     item_capacity=24),
    ui.InventoryItem(0x80000004, "Nested Pyreal", parent_iid=0x80000003, stack_size=100,
                     max_stack_size=25000, wcid=_PYREAL_WCID),
    ui.InventoryItem(0x8000000B, "Synthetic Scroll", parent_iid=0x8000000A),
)
# ADR 0046 P3-20b rows. A second pyreal stack in the main pack (the merge preview's), the Synthetic
# Pack filled to its 24 (no empty slots when it is open; a pack a worn item is refused), and a pack
# column with a focus (no item room: no fullness bar) and an empty pack (holding nothing: no bar).
_INVENTORY_DRAG = _INVENTORY_POPULATED + (
    ui.InventoryItem(0x8000000D, "Synthetic Pyreal", ordinal=5, stack_size=40, max_stack_size=25000,
                     wcid=_PYREAL_WCID),
)
_INVENTORY_FULL_PACK = _INVENTORY_POPULATED + tuple(
    ui.InventoryItem(0x80000500 + index, f"Packed Scroll {index:02d}", parent_iid=0x80000003,
                     ordinal=index + 1, icon_id=_SPELL_ICONS[index % 2])
    for index in range(23))
_INVENTORY_PACK_COLUMN = _INVENTORY_POPULATED + (
    ui.InventoryItem(0x8000000E, "Synthetic Focus", ordinal=2, container=True),
    ui.InventoryItem(0x8000000F, "Empty Pouch", ordinal=3, container=True, item_capacity=12),
)
# ADR 0046 P3-20c rows: the paper doll. Worn besides the populated items: a coat over the chest and
# both arms (one item in three places), a helm, 940 arrows, a second ring and a yellow aetheria sigil;
# in the main pack, leggings (legal on both leg places) and a breastplate (the coat is in its way).
# Published as an Aluvian with the blue and yellow sigil places unlocked and the red one hidden (retail
# shows a sigil place only once its aetheria bit is set). Empty places show retail's slot-type
# underlays, read from the player's DATs. The armour carries retail's coverage layers (#2914): the coat's
# and the breastplate's meet at the outer chest, the leggings' meet neither.
_DOLL_TRAITS = {"heritage_group": 1, "aetheria_bitfield": 3}
_INVENTORY_DOLL = _INVENTORY_POPULATED + (
    ui.InventoryItem(0x80000701, "Synthetic Coat", wield_location=0x1A00, icon_id=_SPELL_ICONS[1],
                     clothing_priority=0x3400),
    ui.InventoryItem(0x80000702, "Synthetic Helm", wield_location=0x1),
    ui.InventoryItem(0x80000703, "Synthetic Arrow", wield_location=0x800000, stack_size=940,
                     max_stack_size=1000),
    ui.InventoryItem(0x80000704, "Synthetic Band", wield_location=0x80000),
    ui.InventoryItem(0x80000705, "Synthetic Yellow Sigil", wield_location=0x20000000),
    ui.InventoryItem(0x80000706, "Synthetic Leggings", ordinal=5, valid_locations=0x6000,
                     clothing_priority=0x0300),
    ui.InventoryItem(0x80000707, "Synthetic Breastplate", ordinal=6, valid_locations=0x600,
                     clothing_priority=0x0C00),
)
# Remastered item icons (ADR 0045, "Item icons"): every promoted icon in the main pack, so a batch is
# reviewed in the inventory at slot size. It follows each promotion (the payload's provenance.json).
_INVENTORY_REMASTERED_ICONS = tuple(
    ui.InventoryItem(0x80400000 + index, f"Remastered {icon['did']}", ordinal=index, icon_id=int(icon['did'], 16))
    for index, icon in enumerate(remastered_item_icons.validate_source()['textures']))
# The same pack under retail's effects, magical and fire in turn: the rim along every edge, an opening's too,
# with the backdrop showing through the opening as retail draws it.
_INVENTORY_REMASTERED_EFFECTS = tuple(
    replace(item, ui_effects=0x1 if index % 2 == 0 else 0x20)
    for index, item in enumerate(_INVENTORY_REMASTERED_ICONS))


def _remastered_pages(name: str, items: tuple) -> list:
    """The promoted set outgrew one inventory graph (the protocol bounds it at INVENTORY_MAX_NODES), so each
    state is paged: the first page keeps the plain name, later ones are <name>_2, <name>_3, ..."""
    size = ac.INVENTORY_MAX_NODES
    return [(name if start == 0 else f"{name}_{start // size + 1}", {"inventory": {"items": items[start:start + size]}},
             None) for start in range(0, len(items), size)]


REMASTERED_STATES = (_remastered_pages("remastered_icons", _INVENTORY_REMASTERED_ICONS)
                     + _remastered_pages("remastered_effects", _INVENTORY_REMASTERED_EFFECTS))
_INVENTORY_PACKS = 7
_INVENTORY_PACK_ITEMS = 24
_INVENTORY_OVERFLOW = _INVENTORY_POPULATED[:3] + tuple(
    ui.InventoryItem(0x80100000 + index,
                     ui.abi_max_text(ac.INVENTORY_NAME_MAX, f"{index:03d} "), ordinal=index,
                     stack_size=24999, max_stack_size=25000,
                     icon_id=_SPELL_ICONS[index % 2])
    for index in range(102)) + tuple(
    ui.InventoryItem(0x80200000 + pack, ui.abi_max_text(ac.INVENTORY_NAME_MAX, f"Pack {pack} "),
                     ordinal=pack, container=True, item_capacity=_INVENTORY_PACK_ITEMS)
    for pack in range(_INVENTORY_PACKS)) + tuple(
    ui.InventoryItem(0x80300000 + pack * 100 + index,
                     ui.abi_max_text(ac.INVENTORY_NAME_MAX, f"{pack}.{index:02d} "),
                     parent_iid=0x80200000 + pack, ordinal=index)
    for pack in range(_INVENTORY_PACKS) for index in range(_INVENTORY_PACK_ITEMS))

# CharacterSheet: the character records are synthetic_shmem_character's (two untrained skills,
# 37 and 38, train for 4 and 6 of its 8 credits). Every tab but Titles and Property shows one
# 'Loading your character' state for a loading, unavailable, or incomplete character, so that is
# captured once, as 'waiting'.
# Title ids are real title_catalog_v1.json rows.
_TITLES = (1, 2, 3, 5, 8, 9, 11, 12)
_HOUSE = ui.House(
    house_type=2, cell_id=0xA9B40105, origin=(84.2, 131.5, 60.0),
    purchase_time=1_700_000_000, maintenance_time=1_700_600_000,
    purchase=(ui.HousingPayment(273, 150000, 150000, "Pyreal", "Pyreals"),
              ui.HousingPayment(20630, 2, 2, "Trade Note", "Trade Notes")),
    maintenance=(ui.HousingPayment(273, 10000, 2500, "Pyreal", "Pyreals"),))
_GUESTS = (ui.HousingGuest(0x50000201, "Synthetic Guest"),
           ui.HousingGuest(0x50000202, "Synthetic Keeper", storage=True))
# The abandon row's house: no payments or guests, so the Danger zone is reachable at Text Scale 1.5.
_HOUSE_BARE = ui.House(house_type=1, cell_id=0xA9B40105, origin=(84.2, 131.5, 60.0),
                       purchase_time=1_700_000_000)
_CHARACTER_READY = {
    "character": {},
    # The Attributes header's "Male Sho" and PK status come from the player's traits (protocol v199).
    "inventory": {"heritage_group": 3, "gender": 1, "pk_status": 1},
    "titles": {"titles": _TITLES, "display_title": 3},
    "housing": {"house": _HOUSE, "guests": _GUESTS},
}

# Social: object_id 0 is the player. The four families share one status line, so the
# unavailable and error states (which set it) run last: a later valid publish leaves the
# message in place.
_FELLOWS = (
    ui.FellowshipMember(0, "Synthetic Player", 42, 34),
    ui.FellowshipMember(0x50000301, "Synthetic Archer", 38, 22, health=(61, 140)),
    ui.FellowshipMember(0x50000302, "Synthetic Mage", 51, 22, mana=(12, 260)),
    ui.FellowshipMember(0x50000303, "Synthetic Tank", 60, 22, stamina=(40, 300)),
)
_ALLEGIANCE = {
    "name": "Synthetic Order",
    "self_member": ui.AllegianceMember(0, "Synthetic Player", "Knight", 3, 42, 1250),
    "monarch": ui.AllegianceMember(0x50000401, "Synthetic Monarch", "Lord", 8, 120),
    "patron": ui.AllegianceMember(0x50000402, "Synthetic Patron", "Baron", 5, 88, 5400),
    "vassals": tuple(ui.AllegianceMember(0x50000410 + index, name, "Squire", 1, level, xp)
                     for index, (name, level, xp) in enumerate((
                         ("Synthetic Squire", 12, 310), ("Synthetic Page", 8, 45),
                         ("Synthetic Yeoman", 19, 900)))),
    "total_members": 57,
}
_SOCIAL_POPULATED = {
    "fellowship": {"name": "Synthetic Company", "members": _FELLOWS},
    "allegiance": _ALLEGIANCE,
    "friends": {"friends": (ui.Friend(0x50000501, "Synthetic Friend", online=True),
                            ui.Friend(0x50000502, "Synthetic Rival"),
                            ui.Friend(0x50000503, "Synthetic Trader", online=True))},
    "squelch": {"entries": (ui.Squelch("Synthetic Spammer"),
                            ui.Squelch("Synthetic Account", account=True))},
}
_SOCIAL_OVERFLOW = {
    "fellowship": {
        "name": ui.abi_max_text(ac.AC_SOCIAL_NAME_MAX),
        "members": tuple(ui.FellowshipMember(0x50000600 + index if index else 0,
                                             ui.abi_max_text(ac.AC_SOCIAL_NAME_MAX,
                                                             f"{index} "),
                                             275, 100)
                         for index in range(ac.AC_FELLOWSHIP_MAX_MEMBERS))},
    "allegiance": {
        **_ALLEGIANCE,
        "name": ui.abi_max_text(ac.AC_SOCIAL_NAME_MAX),
        "vassals": tuple(ui.AllegianceMember(0x50000700 + index,
                                             ui.abi_max_text(ac.AC_SOCIAL_NAME_MAX,
                                                             f"{index:02d} "),
                                             ui.abi_max_text(ac.AC_SOCIAL_NAME_MAX),
                                             10, 275, 2_147_483_647)
                         for index in range(ac.AC_ALLEGIANCE_MAX_VASSALS)),
        "total_members": 65535},
    "friends": {"friends": tuple(
        ui.Friend(0x50000800 + index,
                  ui.abi_max_text(ac.AC_SOCIAL_NAME_MAX, f"{index:03d} "),
                  online=index % 3 == 0)
        for index in range(ac.AC_FRIENDS_MAX_ENTRIES))},
    "squelch": {"entries": tuple(
        ui.Squelch(ui.abi_max_text(ac.AC_SOCIAL_NAME_MAX, f"{index:03d} "),
                   account=index % 2 == 1)
        for index in range(ac.AC_SQUELCH_MAX_ENTRIES))},
}
_SOCIAL_TABS = (0, 1, 2, 3)
# #3326: the client's own /die question (ClientCommunicationSystem::DoDie's literal).
_DIE_QUESTION = "Do you really want to kill your character? You may drop items and accrue a vitae penalty."
# #2902: the server's words for the ServerDialog rows (retail's welcome popup and a barber's offer).
_WELCOME_POPUP = ("Welcome to Asheron's Call! To begin your training, speak to the Society Greeter. Walk up to "
                  "the Society Greeter using the 'W' key, then double-click on her to initiate a conversation.")
_BARBER_QUESTION = "There will be no refund once you hop in the barber's chair. Would you like to continue?"  # Allegiance, Fellowship, Friends, Squelch
# Requests waiting on the player: a player asking to swear allegiance, and an invite to a
# fellowship (the player is in none, so the tab also shows retail's creation form).
_SOCIAL_INVITES = {
    **_SOCIAL_POPULATED,
    "allegiance": {**_ALLEGIANCE, "invite_from": "Synthetic Recruit"},
    "fellowship": {"invite_from": "Synthetic Leader"},
}

# Contextual windows open from their data, never through ac_ui open. The sell candidates
# are the populated inventory's items. A not-valid Vendor publish hides the window (no
# error state); the Vendor's trade lines are set up through ac_inventory (ROW_CALLS).
# Each carries a realistic ItemType (the category filter, #2403): armor, food, a key, fletching.
_VENDOR_STOCK = (
    ui.VendorItem(0x80001001, "Synthetic Armature", unit_price=6750, quantity=None, item_type=0x2),
    ui.VendorItem(0x80001002, "Synthetic Healing Potion", unit_price=150, quantity=20, item_type=0x20),
    ui.VendorItem(0x80001003, "Synthetic Lockpick", unit_price=400, quantity=5, item_type=0x4000),
    ui.VendorItem(0x80001004, "Synthetic Arrowheads", unit_price=12, quantity=250, item_type=0x8000000),
)
_VENDOR_SELL = (
    ui.VendorItem(0x80000002, "Synthetic Pyreal", "sell", 1, 100, wcid=_PYREAL_WCID, item_type=0x40),
    ui.VendorItem(0x80000007, "Synthetic Two-Hander", "sell", 1200, item_type=0x1),
    ui.VendorItem(0x80000009, "Synthetic Mana Stone", "sell", 300, accepted=False, item_type=0x80000),
    # The inventory's 7 healing kits, the vendor's stack to sell part of (#1989's "Sell how many").
    ui.VendorItem(0x80000008, "Synthetic Healing Kit", "sell", 40, quantity=7, item_type=0x80),
)
# The bought-back sword is the only weapon: the category row's Weapons shows it alone.
_VENDOR_POPULATED = _VENDOR_STOCK + (
    ui.VendorItem(0x70001002, "Recently Sold Sword", "recent", 250, item_type=0x1),) + _VENDOR_SELL
# Ten trade lines (#2403): two sales and eight purchases, more than the trade list's fixed height shows.
_VENDOR_MANY = _VENDOR_STOCK + tuple(
    ui.VendorItem(0x80001005 + index, f"Synthetic Trade Good {index + 1}", unit_price=20 + index,
                  quantity=None)
    for index in range(4)) + _VENDOR_SELL
_VENDOR_MANY_BUYS = tuple(f"0x{0x80001001 + index:08X}" for index in range(8))
_VENDOR_OVERFLOW = tuple(
    ui.VendorItem(0x80400000 + index, ui.abi_max_text(ac.AC_VENDOR_NAME_MAX, f"{index:04d} "),
                  unit_price=999_999, quantity=99_999, icon_id=_SPELL_ICONS[index % 2])
    for index in range(ac.VENDOR_MAX_ITEMS))

_EXTERNAL_ITEMS = ("Synthetic Drudge Charm", "Synthetic Pyreal", "Synthetic Leather Boots",
                   "Synthetic Mana Stone", "Synthetic Iron Ore", "Synthetic Scroll of Frost")
_CORPSE = "Synthetic Corpse of Drudge Skulker"

# CraftingSalvage: a not-valid session hides the window, so it has no unavailable state. Its rows
# publish the inventory with the Two-Hander, the Mana Stone and the Scroll in one material (Steel), so
# they stage together with Salvage Multiple off; the healing kit in another (Iron), and the pyreals with
# none, so the docked Inventory (--pair) shows both dimmed while Steel is staged.
_SALVAGE_STEEL = 64
_SALVAGE_IRON = 20
_SALVAGE_IIDS = (0x80000007, 0x80000009, 0x8000000B)
_INVENTORY_SALVAGE = tuple(
    replace(item, material=_SALVAGE_STEEL) if item.iid in _SALVAGE_IIDS
    else replace(item, material=_SALVAGE_IRON) if item.iid == 0x80000008
    else replace(item, material_known=True) if item.wcid == _PYREAL_WCID
    else item
    for item in _INVENTORY_POPULATED)
# HousingContext (ADR 0046 P3-24): 'proxy' is another player's property, whose maintenance the
# player may pay after retail's question (#2083; a not-valid profile hides the window). The small
# purchase (150 pyreals) is what the inventory's pyreal stacks (100 loose, 100 in the Synthetic
# Pack) can stage toward: one stack pays 100 of it, the pack's stack the rest.
_PURCHASE = (ui.HousingPayment(_PYREAL_WCID, 150000, 0, "Pyreal", "Pyreals"),)
_PURCHASE_SMALL = (ui.HousingPayment(_PYREAL_WCID, 150, 0, "Pyreal", "Pyreals"),)
_MAINTENANCE = (ui.HousingPayment(_PYREAL_WCID, 10000, 2500, "Pyreal", "Pyreals"),)
_MAINTENANCE_PAID = (ui.HousingPayment(_PYREAL_WCID, 10000, 10000, "Pyreal", "Pyreals"),)
# The Settings pages' categories, in the rail's order (#2397; the page's rail button is Category<page>).
_SETTINGS_PAGES = ("Interface", "Presentation", "Graphics", "Controls", "Accessibility", "Audio", "Gameplay")

# #3019: the Trade rows' offers: the player's own (iid, name) from the baseline inventory, and the partner's names.
_TRADE_SELF = ((0x80000007, "Synthetic Two-Hander"), (0x80000009, "Synthetic Mana Stone"))
_TRADE_PARTNER = ("Sapphire", "Tiger Eye", "Scroll of Blood Drinker VI")
# #3225: the Chess rows' moves, one game (so each row shows the move since the row before), then a second as black.
_CHESS_OPENING = (("e2", "e4"),)
_CHESS_REPLY = _CHESS_OPENING + (("e7", "e5"),)
_CHESS_CHECK = _CHESS_REPLY + (("d2", "d4"), ("f8", "b4"))
_CHESS_BLOCKED = _CHESS_CHECK + (("c2", "c3"),)
# #3987: the Book rows' pages: a prewritten journal's (its author on each), the third still to fetch.
_BOOK_TEXT = ac.AC_BOOK_PAGE_TEXT_INCLUDED
_BOOK_AUTHOR = "Aragorn of Thistledown"
_BOOK_PAGES = (
    (_BOOK_AUTHOR, "12th of Verdantine, Western banks of the Canfeld River\n\nI am writing this by the light of "
                   "a small fire. Kilik says we will reach the marshes by tomorrow's evening.", _BOOK_TEXT),
    (_BOOK_AUTHOR, "3rd of the month, we entered the marshes around the southern lakes. The ground is soft and the "
                   "air is thick with insects, and every step takes twice the effort it should.\n\nWe made camp on "
                   "a rise of dry ground as the light failed.", _BOOK_TEXT),
    (_BOOK_AUTHOR, "", 0),
)
# v160: a blank book the player has written in (their own pages, EDITABLE), with room for more.
_BOOK_OWN = ac.AC_BOOK_PAGE_TEXT_INCLUDED | ac.AC_BOOK_PAGE_EDITABLE
_BOOK_PLAYER = "Lenna"
_BOOK_OWN_PAGES = (
    (_BOOK_PLAYER, "Supplies for the road north:\n\nTwo healing kits, a lockpick and rations for four days.", _BOOK_OWN),
    (_BOOK_PLAYER, "Ask the healer in Holtburg about the drudge charms.", _BOOK_OWN),
)


def _book_text(length: int) -> str:
    """Prose of exactly length characters, in words and paragraphs, for the long-page rows."""
    words = ("The portals from Ispar to Dereth allowed only war and warriors through at first, and those who "
             "came after found a land already marked by the struggle. ")
    text = (words * (length // len(words) + 1))[:length]
    return text[:length // 2] + "\n\n" + text[length // 2 + 2:]


# Every record above, underscore names too (a star import skips those unless __all__ names them):
# ui_gallery_states.py and ui_gallery_row_calls.py build their rows from these.
__all__ = [name for name in tuple(globals()) if name not in _NOT_RECORDS and name != "_NOT_RECORDS"]
