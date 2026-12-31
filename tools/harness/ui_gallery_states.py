"""UI gallery state tables (ADR 0046 P1): what each (panel, state) row publishes.

Data only: ui_gallery.py plans, publishes, and captures these rows. STATES maps a panel to
its rows, CONTEXTUAL names the channel whose active publish opens a contextual window,
ROW_CALLS holds the in-editor calls around a capture, and BASELINE is what the fixture seeds.
The records the rows publish live in ui_gallery_state_data.py and RowCall/ROW_CALLS in
ui_gallery_row_calls.py; this module re-exports them, so callers import only this one.
"""
from __future__ import annotations

try:
    from . import ac1_shmem as ac
    from . import external_v43 as external
    from . import synthetic_shmem_ui as ui
    from .ui_gallery_row_calls import ROW_CALLS, RowCall
    from .ui_gallery_state_data import *  # noqa: F403 -- the records (its __all__)
except ImportError:  # direct script execution, or a file-path load (no package parent)
    import sys
    from pathlib import Path
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    if str(Path(__file__).resolve().parent) not in sys.path:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
    import ac1_shmem as ac
    import external_v43 as external
    import synthetic_shmem_ui as ui
    from ui_gallery_row_calls import ROW_CALLS, RowCall
    from ui_gallery_state_data import *  # noqa: F403
from tools.interface_art import remastered_item_icons  # noqa: F401 -- the tests read it here


# --- state table ---------------------------------------------------------------------
# panel -> [(state, writes, tab)]. writes maps a synthetic_shmem_ui.PACKERS channel to the
# packer keywords for that state; the publisher supplies seq, generation, and the player.
# A state is listed only when the widget/domain code renders it distinctly. Magic has no
# loading state: out of world and on a player change the domain shows the unavailable
# text. Its unavailable and error states show one state block on both tabs, so they
# are captured on the Spellbook tab only. The Journal's page tabs (JOURNAL_PAGE_TABS) show the
# local page store, so a run that captures them stages the page fixture there first
# (ui_gallery_fixtures.py, fixtures/journal_pages.json); their writes only keep the contracts set.

STATES = {
    "Lobby": [
        ("server_status", {"character": {}}, None),
        *((state, {"character": {}}, None) for state in ("folders", "folder_wait", "folder_wait_failed")),
    ],
    "Magic": [
        *(("empty", {"magic": {}}, tab) for tab in _MAGIC_TABS),
        *(("populated", {"magic": {"spells": _MAGIC_SPELLS, "effects": _MAGIC_EFFECTS}}, tab)
          for tab in _MAGIC_TABS),
        # valid=false -> 'Magic is unavailable' / 'Your spellbook has not arrived yet.'
        ("unavailable", {"magic": {"valid": False}}, 0),
        # A coherent publish with a nonzero reserved word -> 'Your spellbook could not be read. ...'
        ("error", {"magic": {"spells": _MAGIC_SPELLS, "reserved": 1}}, 0),
        *(("overflow", {"magic": {"spells": _MAGIC_OVERFLOW,
                                  "effects": _MAGIC_EFFECTS_OVERFLOW}}, tab)
          for tab in _MAGIC_TABS),
    ],
    "Journal": [
        # A valid empty table -> the 'No contracts' state block and '0 contracts'
        ("empty", {"contracts": {}}, 0),
        ("populated", {"contracts": {"contracts": _CONTRACTS}}, 0),
        # The first contract selected (ROW_CALLS clicks its row) -> its detail on the vellum sheet
        ("selected", {"contracts": {"contracts": _CONTRACTS}}, 0),
        # valid=false -> the 'Contracts are unavailable' state block
        ("unavailable", {"contracts": {"valid": False}}, 0),
        # A coherent publish with a nonzero reserved word -> 'Your contracts couldn't be read.'
        ("error", {"contracts": {"contracts": _CONTRACTS, "reserved": 1}}, 0),
        ("overflow", {"contracts": {"contracts": _CONTRACTS_OVERFLOW,
                                    "source_count": ac.JOURNAL_MAX_CONTRACTS + 37}}, 0),
        # The staged pages: page 1 in the editor (a stopped timer's steppers, a location), and
        # the page list (a running timer, a long title and label).
        *(("pages", {"contracts": {"contracts": _CONTRACTS}}, tab) for tab in (1, 2)),
        # Page 2 in the editor (ROW_CALLS pages to it): a running timer's time left and Reset.
        ("timer", {"contracts": {"contracts": _CONTRACTS}}, 1),
    ],
    "Inventory": [
        # VALID without COMPLETE: the bridge is still enumerating (only what has arrived shows;
        # item actions stay off until it completes).
        ("loading", {"inventory": {"items": _INVENTORY_POPULATED[:4], "complete": False,
                                   "declared_count": len(_INVENTORY_POPULATED)}}, None),
        ("empty", {"inventory": {}}, None),
        ("populated", {"inventory": {"items": _INVENTORY_POPULATED}}, None),
        # Four-digit counts near the slot's fit boundary, alongside shorter and abbreviated stacks.
        ("stack_counts", {"inventory": {"items": tuple(
            ui.InventoryItem(0x80000800 + index, f"Stack {count}", ordinal=index,
                             stack_size=count, max_stack_size=25000, icon_id=_SPELL_ICONS[0])
            for index, count in enumerate((999, 1000, 1016, 1999, 9999, 25000)))}}, None),
        # The settings menu open over the populated window (ROW_CALLS opens it, Escape closes it).
        ("settings", {"inventory": {"items": _INVENTORY_POPULATED}}, None),
        # Over a full load: the burden number and the meter's middle segment in the warning colour.
        ("encumbered", {"inventory": {"items": _INVENTORY_POPULATED, "burden": (8040, 6000),
                                      "encumbrance": 1}}, None),
        # Main pack, every side pack, and every pack slot full, names at the ABI width,
        # and past twice a full load.
        ("overflow", {"inventory": {"items": _INVENTORY_OVERFLOW, "burden": (31000, 15000),
                                    "encumbrance": 2}}, None),
        # P3-20b (ROW_CALLS set each up and put it back): the pyreals selected; selection mode with
        # the healing kits chosen; the Synthetic Pack full and open (no empty slots); a pack column
        # with a focus, an empty pack and empty pack slots; a drag's verdicts, painted without a drag
        # (a stack combining, an insertion, into a pack, a worn item refused by a full pack, taken by
        # an empty slot); and the grid at the Small and Large icon sizes.
        ("selected", {"inventory": {"items": _INVENTORY_POPULATED}}, None),
        ("select_mode", {"inventory": {"items": _INVENTORY_POPULATED}}, None),
        ("full_pack", {"inventory": {"items": _INVENTORY_FULL_PACK}}, None),
        ("pack_column", {"inventory": {"items": _INVENTORY_PACK_COLUMN}}, None),
        ("drag_merge", {"inventory": {"items": _INVENTORY_DRAG}}, None),
        ("drag_insert", {"inventory": {"items": _INVENTORY_DRAG}}, None),
        ("drag_into_pack", {"inventory": {"items": _INVENTORY_DRAG}}, None),
        ("drag_reject", {"inventory": {"items": _INVENTORY_FULL_PACK}}, None),
        ("drag_empty_slot", {"inventory": {"items": _INVENTORY_DRAG}}, None),
        ("icons_small", {"inventory": {"items": _INVENTORY_POPULATED}}, None),
        ("icons_large", {"inventory": {"items": _INVENTORY_POPULATED}}, None),
        # P3-20d, the kit menus (ROW_CALLS open each and Escape closes it): the item menu of the pyreal
        # stack and of the worn sword (its doll place), and the settings menu with the grid at the
        # Small and Large icon sizes, chosen in the menu and put back to Medium.
        ("item_menu", {"inventory": {"items": _INVENTORY_POPULATED}}, None),
        ("item_menu_worn", {"inventory": {"items": _INVENTORY_POPULATED}}, None),
        ("settings_small", {"inventory": {"items": _INVENTORY_POPULATED}}, None),
        ("settings_large", {"inventory": {"items": _INVENTORY_POPULATED}}, None),
        # P3-20c, the paper doll in retail's layout (ROW_CALLS set each up and put it back): the worn gear
        # in its places, the figure among them (#2914; the red sigil place hidden); the coat selected; the
        # band collapsed; retail's Slots option (the armour places instead of the figure); a drag's Legal
        # places and verdicts with the Slots shown (leggings over the upper legs, a breastplate refused by the
        # coat), painted without a drag; a sigil worn in a place locked again (after enlightenment: shown, in a
        # warning ring, the red place hidden); and the doll with little worn, every sigil unlocked and the
        # Slots shown, so nearly every place shows its underlay.
        ("doll", {"inventory": {"items": _INVENTORY_DOLL, **_DOLL_TRAITS}}, None),
        ("doll_selected", {"inventory": {"items": _INVENTORY_DOLL, **_DOLL_TRAITS}}, None),
        ("doll_collapsed", {"inventory": {"items": _INVENTORY_DOLL, **_DOLL_TRAITS}}, None),
        ("doll_slots", {"inventory": {"items": _INVENTORY_DOLL, **_DOLL_TRAITS}}, None),
        ("doll_drag_legal", {"inventory": {"items": _INVENTORY_DOLL, **_DOLL_TRAITS}}, None),
        ("doll_drag_reject", {"inventory": {"items": _INVENTORY_DOLL, **_DOLL_TRAITS}}, None),
        # #1944, #2914: the leggings over the doll's figure (worn where they go: accept).
        ("doll_portrait_drag", {"inventory": {"items": _INVENTORY_DOLL, **_DOLL_TRAITS}}, None),
        ("doll_sigil_locked", {"inventory": {"items": _INVENTORY_DOLL, "heritage_group": 1,
                                             "aetheria_bitfield": 1}}, None),
        ("doll_underlays", {"inventory": {"items": _INVENTORY_POPULATED, "heritage_group": 1,
                                          "aetheria_bitfield": 7}}, None),
        *REMASTERED_STATES,
    ],
    "CharacterSheet": [
        ("waiting", {"character": {"valid": False}}, 0),
        # Tab 0 (retail's Character Information page) shows as Attributes, so the populated pages start at 1.
        *(("populated", _CHARACTER_READY, tab) for tab in range(1, 6)),
        # A skill search (ROW_CALLS sets it and selects the first match): the sections it opened,
        # a selected row and the footer's actions.
        ("search", _CHARACTER_READY, 2),
        ("no_match", _CHARACTER_READY, 2),  # a skill search that matches nothing
        ("empty", {**_CHARACTER_READY, "titles": {}}, 4),  # no earned titles
        ("no_house", {**_CHARACTER_READY, "housing": {}}, 5),
        # Housing review 12, H4: a guest row selected (ROW_CALLS clicks it), with the actions on it.
        ("guest_selected", _CHARACTER_READY, 5),
        # P3-22: the kit questions, asked in place (ROW_CALLS asks and answers them).
        ("train_confirm", _CHARACTER_READY, 2),
        ("abandon_confirm", {**_CHARACTER_READY, "housing": {"house": _HOUSE_BARE}}, 5),
        # Health selected (ROW_CALLS clicks it) under a vitae penalty: the footer's heading reads retail's
        # "Health: current/maximum", then what vitae takes and what enchantments add. Last, so the selection
        # it leaves on the Attributes page shows in no other row.
        ("vital_selected", {**_CHARACTER_READY, "character": {"vitae": (0.95, 1000, 5000)}}, 1),
    ],
    "Social": [
        # Not in a fellowship -> the create-a-fellowship help text.
        ("empty", {"fellowship": {}, "allegiance": {}, "friends": {}, "squelch": {}}, 1),
        *(("populated", _SOCIAL_POPULATED, tab) for tab in _SOCIAL_TABS),
        *(("overflow", _SOCIAL_OVERFLOW, tab) for tab in _SOCIAL_TABS),
        # Incoming requests: inline Accept and Decline, and an alert on each tab.
        ("invite", _SOCIAL_INVITES, 0),
        ("invite", _SOCIAL_INVITES, 1),
        # Disband asks first (ROW_CALLS clicks it, then answers Cancel).
        ("confirm", _SOCIAL_POPULATED, 1),
        # valid=false -> the Fellowship tab's 'not available' state block.
        ("unavailable", {**_SOCIAL_POPULATED, "fellowship": {"valid": False}}, 1),
        # A coherent publish with a nonzero reserved word is refused: the same state block.
        ("error", {**_SOCIAL_POPULATED,
                   "fellowship": {**_SOCIAL_POPULATED["fellowship"], "reserved": 1}}, 1),
    ],
    # #2414: a fellowship invitation on the HUD while Social is closed (SHOWN_BY_DATA: a pending invitation
    # shows it), top centre under the centre-screen lines: a short name, and one at the ABI width. The rest
    # after it publishes the baseline's empty fellowship, which takes the invitation away again.
    "FellowshipInvite": [
        ("invite", {"fellowship": {"invite_from": "Synthetic Leader"}}, None),
        ("long_name", {"fellowship": {"invite_from": ui.abi_max_text(ac.AC_SOCIAL_NAME_MAX)}}, None),
    ],
    # #3336: another player's request to swear allegiance, on the HUD while Social is closed (SHOWN_BY_DATA: a
    # pending request shows it), where the fellowship invitation's plate stands: a short name, and one at the ABI
    # width. The rest after it publishes the baseline's empty allegiance, which takes the request away again.
    "AllegianceRequest": [
        ("request", {"allegiance": {"invite_from": "Synthetic Recruit"}}, None),
        ("long_name", {"allegiance": {"invite_from": ui.abi_max_text(ac.AC_SOCIAL_NAME_MAX)}}, None),
    ],
    # #2902: the server's dialogs on the HUD (SHOWN_BY_DATA: a new dialog shows it), centred a little high: the
    # welcome popup (OK), a barber's question (Yes and No) and a popup at the ABI's widest text. A popup's Escape
    # (ROW_CALLS) dismisses it after the capture; the next publish withdraws a question, so the next row's dialog
    # is the one showing.
    "ServerDialog": [
        ("notice", {"server_dialogs": {"dialogs": (("notice", _WELCOME_POPUP),)}}, None),
        ("question", {"server_dialogs": {"dialogs": (("question", _BARBER_QUESTION),)}}, None),
        # v149 (#3326): the client's own question, /die's.
        ("client_question", {"server_dialogs": {"dialogs": (("client_question", _DIE_QUESTION),)}}, None),
        ("long_text", {"server_dialogs": {"dialogs": (("notice", ui.abi_max_text(512)),)}}, None),
    ],
    # #2903: the barber's window (SHOWN_BY_DATA: an open barber session shows it), centred on screen: the session open
    # before the look arrives (Apply off), then an Undead's look with the flame offered (off, then on), and an
    # Umbraen's with the shadow crown. The synthetic section carries no preview figure, so the face's plate is empty.
    # The rest (BASELINE) closes the session, as the bridge's Cancel does.
    "Barber": [
        ("waiting", {"barber": {"active": True, "look": False}}, None),
        ("ready", {"barber": {"active": True}}, None),
        ("no_flame", {"barber": {"active": True, "option_state": 1}}, None),
        ("no_shadow_crown", {"barber": {"active": True, "heritage": 5}}, None),
    ],
    # #3019: the trade window beside the Inventory (SHOWN_BY_DATA: an open trade shows it, and opens the Inventory):
    # just opened (both sides empty, Accept off), both sides offering, the partner accepted, both accepted (Accept
    # reads "Withdraw acceptance"), ended by the other side (the window stays up, as retail's, until the player closes
    # it), and a long list on each side (the scroll bars; its row closes the window after the capture).
    "Trade": [
        ("opened", {"trade": {"active": True}}, None),
        ("offered", {"trade": {"active": True, "self_items": _TRADE_SELF, "partner_items": _TRADE_PARTNER}}, None),
        ("partner_accepted", {"trade": {"active": True, "self_items": _TRADE_SELF, "partner_items": _TRADE_PARTNER,
                                        "partner_accepted": True}}, None),
        ("both_accepted", {"trade": {"active": True, "self_items": _TRADE_SELF, "partner_items": _TRADE_PARTNER,
                                     "accepted": True, "partner_accepted": True}}, None),
        ("ended", {"trade": {}}, None),
        ("long_lists", {"trade": {"active": True, "partner": ui.abi_max_text(64),
                                  "self_items": tuple((0x80000500 + index, f"Packed Scroll {index:02d}")
                                                      for index in range(24)),
                                  "partner_items": tuple(f"Offered Gem {index:02d}" for index in range(40))}}, None),
    ],
    # #3225: the Chess window, centred (SHOWN_BY_DATA: retail's window shown shows it): waiting for an opponent, the
    # opponent's turn after your e4, your move after their e5 (the last move washed), in check from Bb4, a stalemate
    # offered, a second game seated as black (the board turned), and that game won (its board kept, retail's words).
    # A refused move needs the window's own request answered, which the synthetic section cannot do: it is a test.
    "MiniGame": [
        ("waiting", {"minigame": {"active": True, "state": "waiting_to_start"}}, None),
        ("opponent_turn", {"minigame": {"active": True, "state": "opponent_turn", "moves": _CHESS_OPENING}}, None),
        ("my_turn", {"minigame": {"active": True, "moves": _CHESS_REPLY}}, None),
        ("check", {"minigame": {"active": True, "moves": _CHESS_CHECK, "check": True}}, None),
        ("stalemate_offered", {"minigame": {"active": True, "state": "opponent_turn", "moves": _CHESS_BLOCKED,
                                            "stalemate_offered": True}}, None),
        ("black_side", {"minigame": {"active": True, "game": 2, "team": 1, "moves": _CHESS_OPENING}}, None),
        ("won", {"minigame": {"active": True, "game": 2, "team": 1, "moves": _CHESS_REPLY, "in_game": False,
                              "state": "not_playing", "outcome": "won", "outcome_generation": 1}}, None),
    ],
    # #3987: the Book window, centred (SHOWN_BY_DATA: retail's book window shown shows it): a page of a prewritten
    # journal with its author, a page whose text has not come yet, a blank book with room (Next reads Add page), the
    # longest page the world data holds (it scrolls), a page longer than the protocol holds (cut short, noted), and a
    # title at the ABI's width. v160: a page of the player's own in its text area, the last page of a book with room
    # (Add page), and the player's own blank last page (Add page off: retail adds none after it).
    "Book": [
        ("page", {"book": {"title": "The Journals of Change", "current_page": 1, "pages": _BOOK_PAGES}}, None),
        ("fetching", {"book": {"title": "The Journals of Change", "current_page": 2, "pages": _BOOK_PAGES}}, None),
        ("blank_book", {"book": {"title": "Blank Book", "max_pages": 100, "pages": ()}}, None),
        ("long_page", {"book": {"title": "Words of the High Matriarch", "pages": (
            ("Prewritten", _book_text(2000), _BOOK_TEXT),)}}, None),
        ("cut_short", {"book": {"title": "Words of the High Matriarch", "pages": (
            ("Prewritten", _book_text(2100), _BOOK_TEXT),)}}, None),
        ("long_title", {"book": {"title": ui.abi_max_text(128), "current_page": 0, "pages": _BOOK_PAGES}}, None),
        ("own_page", {"book": {"title": "Book", "max_pages": 100, "current_page": 0, "pages": _BOOK_OWN_PAGES}}, None),
        ("add_page", {"book": {"title": "Book", "max_pages": 100, "current_page": 1, "pages": _BOOK_OWN_PAGES}}, None),
        ("own_blank_page", {"book": {"title": "Book", "max_pages": 100, "current_page": 2, "pages": _BOOK_OWN_PAGES + (
            (_BOOK_PLAYER, "", _BOOK_OWN),)}}, None),
    ],
    # #2401: the HUD's fellowship under the pinned effects (SHOWN_BY_CALL: its data shows it, and the edit_hud row's
    # call shows the placeholder). Four members (the player leads; the others are off the fixture's radar, so out of
    # range and dimmed), nine at the ABI's widest names, both stamina and mana shown (ROW_CALLS steps the element's
    # options in Edit HUD and back after), and Edit HUD's placeholder row outside a fellowship.
    "Fellowship": [
        ("populated", {"fellowship": _SOCIAL_POPULATED["fellowship"]}, None),
        ("full", {"fellowship": _SOCIAL_OVERFLOW["fellowship"]}, None),
        ("stamina_mana", {"fellowship": _SOCIAL_POPULATED["fellowship"]}, None),
        ("edit_hud", {"fellowship": {}}, None),
    ],
    "Vendor": [
        # VALID and ACTIVE without COMPLETE -> both lists' loading state blocks.
        ("loading", {"vendor": {"items": _VENDOR_POPULATED[:2], "complete": False,
                                "declared_count": len(_VENDOR_POPULATED)}}, None),
        ("empty", {"vendor": {}}, None),
        ("populated", {"vendor": {"items": _VENDOR_POPULATED}}, None),
        ("overflow", {"vendor": {"items": _VENDOR_OVERFLOW,
                                 "vendor_name": ui.abi_max_text(ac.AC_VENDOR_NAME_MAX)}},
         None),
        ("alternate_currency", {"vendor": {
            "items": _VENDOR_STOCK + _VENDOR_SELL, "alternate_currency": True,
            "currency_name": "Trade Note", "currency_wcid": 20630,
            "available_currency": 12}}, None),
        ("staged", {"vendor": {"items": _VENDOR_POPULATED}}, None),
        # A sale and a purchase: the sell list, then the buy list, and "Sell and buy".
        ("staged_both", {"vendor": {"items": _VENDOR_POPULATED}}, None),
        # A commit that asks first (the vendor takes another currency): ROW_CALLS stages a
        # purchase and commits, and the question takes the footer (Escape answers it no).
        ("confirm", {"vendor": {
            "items": _VENDOR_STOCK + _VENDOR_SELL, "alternate_currency": True,
            "currency_name": "Trade Note", "currency_wcid": 20630,
            "available_currency": 1000}}, None),
        # Ten lines (#2403): the trade list keeps its height and scrolls, the newest line in view.
        ("staged_many", {"vendor": {"items": _VENDOR_MANY}}, None),
        # A buy list past the purse: the commit is off and the footer says why.
        ("not_enough", {"vendor": {"items": _VENDOR_POPULATED}}, None),
        # A clicked row: the selection plate (the panel's restore ends the session and it).
        ("selected", {"vendor": {"items": _VENDOR_POPULATED}}, None),
        # The category filter (#2403): Weapons chosen through ac_ui choose (ROW_CALLS), put back to All.
        ("category", {"vendor": {"items": _VENDOR_POPULATED}}, None),
        # A drag's verdict over the window (#1951), centred on the trade area: an item the vendor
        # buys (retail's accept ring), and one it won't (the reject slash).
        ("drag_accept", {"vendor": {"items": _VENDOR_POPULATED}}, None),
        ("drag_reject", {"vendor": {"items": _VENDOR_POPULATED}}, None),
        # #1989: a stack dropped on the window asks how many to sell in the footer, all 7 to start
        # (ROW_CALLS drops it; vendor_clear answers it no).
        ("sell_quantity", {"vendor": {"items": _VENDOR_POPULATED}}, None),
    ],
    "ExternalContainer": [
        # VALID and ACTIVE without COMPLETE: the items so far show, and Loot all stays off.
        ("loading", {"external": {"name": _CORPSE, "items": _EXTERNAL_ITEMS[:3],
                                  "complete": False}}, None),
        # Nothing inside: empty slots fill the view (a chest takes owned items dropped on it).
        ("empty", {"external": {"name": "Synthetic Chest"}}, None),
        ("populated", {"external": {"name": _CORPSE, "items": _EXTERNAL_ITEMS}}, None),
        # Every direct slot, names at the ABI width: the fullness bar full.
        ("overflow", {"external": {
            "name": ui.abi_max_text(ac.INVENTORY_NAME_MAX),
            "items": tuple(ui.abi_max_text(ac.INVENTORY_NAME_MAX, f"{index:03d} ")
                           for index in range(external.MAX_DIRECT)),
            "item_capacity": external.MAX_DIRECT}}, None),
        # Housing storage: a pack slot counted in the icon's tooltip.
        ("house_storage", {"external": {"name": "Synthetic Storage Chest",
                                        "items": _EXTERNAL_ITEMS[:4],
                                        "house_storage": True, "container_capacity": 1}}, None),
        # A bare housing hook: its one place, an empty slot.
        ("house_hook", {"external": {"name": "Synthetic Wall Hook", "house_hook": True,
                                     "item_capacity": 1}}, None),
        # P3-20d: a loot item's menu (Take, Take to the open pack), opened by its right-click.
        ("loot_menu", {"external": {"name": _CORPSE, "items": _EXTERNAL_ITEMS}}, None),
        # P3-20e: an owned item dragged over the first empty slot (painted without a drag): it would be stored.
        ("loot_drag_accept", {"external": {"name": "Synthetic Chest", "items": _EXTERNAL_ITEMS[:4]}}, None),
        # #1800: a chest with a pack: the root shown (ringed), the pack in the strip between its icon and the grid.
        ("with_pack", {"external": {"name": "Synthetic Chest", "items": _EXTERNAL_ITEMS[:3],
                                    "container_capacity": 2,
                                    "packs": (("Sack", _EXTERNAL_ITEMS[3:6]),)}}, None),
        # #1800: the pack clicked open: its items in the grid, the pack ringed.
        ("pack_open", {"external": {"name": "Synthetic Chest", "items": _EXTERNAL_ITEMS[:3],
                                    "container_capacity": 2,
                                    "packs": (("Sack", _EXTERNAL_ITEMS[3:6]),)}}, None),
    ],
    "CraftingSalvage": [
        # Transport recovery: items may be staged, salvage submission is paused.
        ("staging_only", {"crafting": {"tool_iid": _UST_IID, "staging_only": True},
                          "inventory": {"items": _INVENTORY_SALVAGE}}, None),
        # Nothing staged: the empty slots and how to start.
        ("mutation_ready", {"crafting": {"tool_iid": _UST_IID},
                            "inventory": {"items": _INVENTORY_SALVAGE}}, None),
        # A drag's verdict on the first empty slot (painted without a drag): an item that would
        # stage (retail's accept ring), and the worn sword (the reject slash).
        ("drag_accept", {"crafting": {"tool_iid": _UST_IID},
                         "inventory": {"items": _INVENTORY_SALVAGE}}, None),
        ("drag_reject", {"crafting": {"tool_iid": _UST_IID},
                         "inventory": {"items": _INVENTORY_SALVAGE}}, None),
        # Three items staged (ROW_CALLS drops them on the window, then clears).
        ("staged", {"crafting": {"tool_iid": _UST_IID},
                    "inventory": {"items": _INVENTORY_SALVAGE}}, None),
        # A pack dropped on the window (the Synthetic Sack): its salvage stages, with one summary.
        ("pack", {"crafting": {"tool_iid": _UST_IID},
                  "inventory": {"items": _INVENTORY_SALVAGE}}, None),
        # The options menu under the settings button (ROW_CALLS opens it; Escape closes it).
        ("settings", {"crafting": {"tool_iid": _UST_IID},
                      "inventory": {"items": _INVENTORY_SALVAGE}}, None),
        # Salvage asks first, in place of Clear and Salvage (ROW_CALLS presses it; Clear answers it).
        ("confirm", {"crafting": {"tool_iid": _UST_IID},
                     "inventory": {"items": _INVENTORY_SALVAGE}}, None),
        # #2010: a result in the footer over an earlier one in the history (ROW_CALLS settles two
        # fixture salvages; nothing is sent), then a salvage in flight. Last, since the history lasts.
        ("salvaged", {"crafting": {"tool_iid": _UST_IID},
                      "inventory": {"items": _INVENTORY_SALVAGE}}, None),
        ("salvaging", {"crafting": {"tool_iid": _UST_IID},
                       "inventory": {"items": _INVENTORY_SALVAGE}}, None),
    ],
    "HousingContext": [
        # For sale: the requirement rows and the empty payment slots a drag lands in.
        ("purchase", {"housing_context": {"purchase": _PURCHASE}}, None),
        ("maintenance", {"housing_context": {"owned_by_player": True,
                                             "maintenance": _MAINTENANCE}}, None),
        # A drag's verdict on the first empty slot (painted without a drag): pyreals the house
        # needs (retail's accept ring), and the worn sword (the reject slash).
        ("drag_accept", {"housing_context": {"purchase": _PURCHASE_SMALL}}, None),
        ("drag_reject", {"housing_context": {"purchase": _PURCHASE_SMALL}}, None),
        # One pyreal stack staged: 100 of 150 paid, Buy waits (ROW_CALLS stages it, then clears).
        ("staged", {"housing_context": {"purchase": _PURCHASE_SMALL}}, None),
        # The Synthetic Pack dropped on the window: its Nested Pyreal stages.
        ("pack", {"housing_context": {"purchase": _PURCHASE_SMALL}}, None),
        # Paid in full, Buy asks retail's landscape question in place of Clear and Buy.
        ("confirm", {"housing_context": {"purchase": _PURCHASE_SMALL}}, None),
        ("proxy", {"housing_context": {"owner_iid": 0x50000999, "owner_name": "Aerlinthe",
                                       "maintenance": _MAINTENANCE}}, None),
        # A pyreal stack staged there, and Pay asking retail's someone-else's-house question.
        ("proxy_confirm", {"housing_context": {"owner_iid": 0x50000999, "owner_name": "Aerlinthe",
                                               "maintenance": _MAINTENANCE}}, None),
        # The owner's maintenance, paid up: nothing to pay.
        ("paid_up", {"housing_context": {"owned_by_player": True,
                                         "maintenance": _MAINTENANCE_PAID}}, None),
        # #2085: the full payment in flight on its tiles, then its failure line (fixture ops; nothing
        # is sent). Each row's after-calls settle a payment as succeeded, which clears both lines.
        ("paying", {"housing_context": {"purchase": _PURCHASE_SMALL}}, None),
        ("payment_failed", {"housing_context": {"purchase": _PURCHASE_SMALL}}, None),
    ],
    # The Map reads the installed map pack, not the synthetic section: without one, "open" shows
    # the "Map not installed" state block (and marker_remove cannot add its marker). Its rows
    # publish the baseline character, which the Map does not show.
    "Map": [
        ("open", {"character": {}}, None),
        # #4956: the right-click menu on an empty spot (ac.Map.MarkerMenu; ROW_CALLS closes it).
        ("marker_menu", {"character": {}}, None),
        # Its "Add marker here": the marker dialog over the map (ROW_CALLS; Cancel adds nothing).
        ("marker_add", {"character": {}}, None),
        # A marker added through the dialog, then its menu's Remove asking in the dialog (ROW_CALLS; the
        # marker is removed after).
        ("marker_remove", {"character": {}}, None),
        # The settings menu open under the title row's settings button (ROW_CALLS; Escape closes it).
        ("settings", {"character": {}}, None),
        # ADR 0058: posed in Glenden Wood Dungeon, the Map opens on its dungeon tab (ROW_CALLS; needs the DATs).
        ("dungeon", {"character": {}}, None),
    ],
    # P3-27c: Chat Settings shows the theme's chat colours (Speech selected); custom_warning gives Speech
    # a dark colour for the session (ROW_CALLS; never saved) so the Custom note and the legibility
    # warning show, and reads the player's saved colours back after. combat_options checks both combat
    # options (#2114) for the session (a pointer op is tooling: never saved) and reads the saved ones back.
    # ADR 0046 P4-8 (#2226): the Chat window (SHOWN_BY_DATA: always up in world) with one line in each chat
    # colour and the speech line last, its speaker's name actionable (ROW_CALLS: ac_ui chat sample_lines),
    # and that name's menu (Tell, and Select off: the sample speaker has no object id), opened by a right
    # click on it and closed with Escape. The hand cursor over a name is the OS cursor: no capture shows it.
    # selection (P3-27c): text selected across the sample lines (ROW_CALLS: a selection drag), ended after.
    "Chat": [
        ("lines", {"character": {}}, None),
        ("name_menu", {"character": {}}, None),
        ("talk_focus_menu", {"character": {}}, None),
        ("selection", {"character": {}}, None),
    ],
    "ChatSettings": [
        ("open", {"character": {}}, None),
        ("custom_warning", {"character": {}}, None),
        ("combat_options", {"character": {}}, None),
    ],
    # #7423: the feedback window, opened by its rows' own call (SHOWN_BY_CALL: ac.Feedback.Open with a local
    # developer key, so nothing is sent): the Feedback kind empty, Send off with why; a bug report with a message,
    # the log check on; #7489: a send that could not reach the service, offering to save the report.
    "Feedback": [
        ("feedback", {"character": {}}, None),
        ("bug", {"character": {}}, None),
        ("send_failed", {"character": {}}, None),
    ],
    # Display-only poses: these never apply audio controls or write recording files.
    "MusicLab": [
        (pose, {"character": {}}, None)
        for pose in ("automatic", "audition", "quiet", "disabled", "recording", "saving", "unavailable")
    ],
    # The spell bar the fixture seeds (two favorites; SHOWN_BY_DATA: it shows from its data) and,
    # ADR 0035 P1 (#2191), a spell drag's insertion marker painted without a drag (ROW_CALLS):
    # before slot 2, past the last slot, and refused for a spell the spellbook does not hold (a
    # refusal's line is centre-screen since P4-4, #2217: no row of the bar's); #2528 S2: a 1x5 edge bar that
    # scrolls up and down (the compact tab stepper) and a 4x3 block that scrolls sideways, posed for the session by
    # ac.ActionBar.Preview shape; #2655: Show tabs set to Only in Edit HUD in the element menu (session only), the bar
# without its strip after Done and with it in Edit HUD. Every row writes the spellbook the bar's learned check reads
# (a row needs a write).
    "ActionBar": [
        ("spells", {"magic": {"spells": _MAGIC_SPELLS}}, None),
        ("drop_insert", {"magic": {"spells": _MAGIC_SPELLS}}, None),
        ("drop_append", {"magic": {"spells": _MAGIC_SPELLS}}, None),
        ("drop_reject", {"magic": {"spells": _MAGIC_SPELLS}}, None),
        ("vertical_column", {"magic": {"spells": _MAGIC_SPELLS}}, None),
        ("grid_block", {"magic": {"spells": _MAGIC_SPELLS}}, None),
        ("empty", {"magic": {"spells": _MAGIC_SPELLS}}, None),
        ("tabs_hidden", {"magic": {"spells": _MAGIC_SPELLS}}, None),
        ("tabs_edit_hud", {"magic": {"spells": _MAGIC_SPELLS}}, None),
    ],
    # The item shortcuts the fixture seeds (SHOWN_BY_DATA): slot 0 (key 1, #2585) the Pyreal coin stack, slot 1
    # an item cooling down, slot 2 a retail spell shortcut (read-only), the rest empty; each slot's hotkey label
    # in its corner (P4-3, #2216). ROW_CALLS: twelve slots shown (4x3), so the 10th to 12th have no hotkey (only
    # .1 to .9 exist); the bar resized (#2528) to 3x2, a tall 2x9 (all 18) and 1x1, posed for the session by
    # ac.ItemShortcuts.Preview size; a
    # drag's verdict over slot 3 and slot 2 posed without a drag; slot 1's edit in flight.
    # Every row writes the baseline character (a row needs a write).
    "ItemShortcuts": [
        ("slots", {"character": {}}, None),
        ("unbound", {"character": {}}, None),
        ("grid_3x2", {"character": {}}, None),
        ("tall_2x9", {"character": {}}, None),
        ("single_1x1", {"character": {}}, None),
        ("drop_accept", {"character": {}}, None),
        ("drop_reject", {"character": {}}, None),
        ("pending", {"character": {}}, None),
    ],
    # #2209: the world tooltip, posed on a synthetic id (ROW_CALLS; the synthetic section has no hover) as a
    # selected creature at 72% health: at its Bottom Right zone above the menu bar, and beside a posed
    # pointer. Every row writes the baseline character (a row needs a write).
    "WorldTooltip": [
        ("bottom_right", {"character": {}}, None),
        ("at_cursor", {"character": {}}, None),
    ],
    # ADR 0046 P4: the HUD frames the fixture shows by itself: the player's vitals, the radar with its
    # selected red pip, and the target frame for that selection (a creature at 79%, with its appraisal).
    # #2402: the vitals' Layout set to Horizontal in Edit HUD's element menu for the session (ROW_CALLS: a tooling
    # click, never recorded), captured after Done, and set back to Stacked after. #2454: its Style set to Compact the
    # same way, stacked and with the Horizontal layout, both set back to Standard and Stacked after.
    "Vitals": [("default", {"character": {}}, None), ("horizontal", {"character": {}}, None),
               ("compact", {"character": {}}, None), ("horizontal_compact", {"character": {}}, None)],
    # dungeon (ADR 0058): posed in Glenden Wood Dungeon, the radar draws its dungeon underlay (ROW_CALLS).
    "Radar": [("default", {"character": {}}, None), ("dungeon", {"character": {}}, None)],
    "Target": [("selected", {"character": {}}, None)],
    # ADR 0046 P4-6 (#2220): the helpful and harmful effects indicators under the vitals. No effects (both
    # dimmed at 0), the Magic rows' mix (2 and 2), and every effect slot (256 and 256). An invalid model
    # hides the panel, so it has no row. #3311: the vitae chip after them while the player carries vitae (15% lost).
    "Effects": [
        ("empty", {"magic": {}}, None),
        ("populated", {"magic": {"spells": _MAGIC_SPELLS, "effects": _MAGIC_EFFECTS}}, None),
        ("overflow", {"magic": {"spells": _MAGIC_OVERFLOW, "effects": _MAGIC_EFFECTS_OVERFLOW}}, None),
        ("vitae", {"magic": {"spells": _MAGIC_SPELLS, "effects": _MAGIC_EFFECTS},
                   "character": {"vitae": [0.85, 1000, 62744]}}, None),
    ],
    # #2190: the pinned effects under the effects indicator, posed for the session (ROW_CALLS: ac.Magic.EffectPins
    # pose, never recorded; cleared after). Active pins (a timed one part spent, a sustained harmful one, a long
    # timed one), pins further drained (40%, 75% and 90% spent: the spent band from the top in greys, lightly darkened,
    # #2486) beside an inactive one (the whole art so), inactive pins beside an active one, and Edit HUD's placeholder
    # row with nothing pinned (ROW_CALLS enters Edit HUD and leaves it with Done, which writes nothing under the
    # read-only profile scope).
    "EffectPins": [
        ("active", {"magic": {"spells": _MAGIC_SPELLS, "effects": _MAGIC_EFFECTS}}, None),
        ("draining", {"magic": {"spells": _MAGIC_SPELLS, "effects": _MAGIC_EFFECTS_DRAINING}}, None),
        ("inactive", {"magic": {"spells": _MAGIC_SPELLS, "effects": _MAGIC_EFFECTS}}, None),
        ("edit_hud", {"magic": {"spells": _MAGIC_SPELLS, "effects": _MAGIC_EFFECTS}}, None),
    ],
    # ADR 0039 / P4-5 (#2219): the link status dot in the radar's corner (#2248), one row per band. Connected (green),
    # 8 s since the last packet with a ping pending (yellow), disconnected (red) and no link data (grey).
    # The publisher's heartbeat republishes the row's snapshot each second, as the bridge does, so the
    # domain's 5 s staleness rule never greys a capture.
    "LinkStatus": [
        ("connected", {"link_status": {}}, None),
        ("slow", {"link_status": {"heartbeat_age_ms": 8000, "latency_ms": None, "ping_pending": True}}, None),
        ("disconnected", {"link_status": {"connection_state": ui.LINK_CONNECTION_DISCONNECTED}}, None),
        ("unavailable", {"link_status": {"valid": False}}, None),
    ],
    # #2624: the experience bar at the bottom centre, shown from the character's data (the DAT's level table): level 42
    # three fifths of the way to 43, one XP short of 43 (never reads full), the highest level (full, positive), and
    # the fixture's own 5,000,000 total at level 42 (under the level's start: an empty bar).
    "Experience": [
        ("progress", {"character": {"skill_credits": 0, "level": 42, "total_xp": 27_179_178}}, None),
        ("almost", {"character": {"skill_credits": 0, "level": 42, "total_xp": 28_310_687}}, None),
        ("highest", {"character": {"skill_credits": 0, "level": 275, "total_xp": 191_226_310_247,
                                   "available_xp": 108_218_032_238}}, None),
        ("empty", {"character": {"skill_credits": 0}}, None),
    ],
    # ADR 0046 P5-1 (#2304): the Edit HUD toolbar (Done, Reset, Cancel), opened through the registry (Edit HUD
    # mode; ROW_CALLS enters it and leaves it with Done, which writes nothing under the gallery's read-only
    # profile scope). The HUD around it is outlined and named in the frame capture.
    "EditHud": [
        ("editing", {"character": {"skill_credits": 0}}, None),
        ("reset_confirm", {"character": {"skill_credits": 0}}, None),
        ("element_menu", {"character": {"skill_credits": 0}}, None),
    ],
    # ADR 0046 P4-7 (#2225): the menu bar, bottom-right. At rest, Inventory open (its button lit; ROW_CALLS
    # opens and closes it), and the System Menu open (every closed window's button disabled; ROW_CALLS). Closing the
    # System Menu applies the player's settings, which ends the pass's contrast and Text Scale overrides, so the
    # gallery sets the pass's variant again after gated (ends_variant).
    "MenuBar": [
        ("default", {"character": {"skill_credits": 0}}, None),
        ("one_open", {"character": {"skill_credits": 0}}, None),
        ("gated", {"character": {"skill_credits": 0}}, None),
    ],
    # The System Menu shell (#2397): its root, then each Settings page (ROW_CALLS opens Settings and clicks the
    # page's category; the first rows of each page show), and #2317's Settings > Interface with Reset HUD Layout's
    # question asked (ROW_CALLS presses the button and answers Keep after the capture): the question in the
    # button's place, from its leading edge, and #9542's search with results and with none. Each row closes the menu after its capture; a close over a settings
    # preview applies the player's settings and so ends the pass's contrast and Text Scale overrides, so the gallery
    # sets the pass's variant again after it (ends_variant).
    "SystemMenu": [
        ("root", {"character": {"skill_credits": 0}}, None),
        *((page.lower(), {"character": {"skill_credits": 0}}, None) for page in _SETTINGS_PAGES),
        ("layout_confirm", {"character": {"skill_credits": 0}}, None),
        ("search", {"character": {"skill_credits": 0}}, None),
        ("search_no_match", {"character": {"skill_credits": 0}}, None),
        ("controls_save_profile", {"character": {"skill_credits": 0}}, None),
        ("interface_nameplates", {"character": {"skill_credits": 0}}, None),
        ("interface_combat_text", {"character": {"skill_credits": 0}}, None),
        ("presentation_season_automatic", {"character": {"skill_credits": 0}}, None),
        ("presentation_season_choose", {"character": {"skill_credits": 0}}, None),
        ("credits", {"character": {"skill_credits": 0}}, None),
    ],
}


def ends_variant(panel: str, state: str) -> bool:
    """The row closes the System Menu after its capture (MenuBar's gated row and every SystemMenu row). A close over a
    settings preview applies the player's settings and ends the pass's contrast and Text Scale overrides (#2502: a
    close with none applies nothing), so the variant is set again either way."""
    return panel == "SystemMenu" or (panel, state) == ("MenuBar", "gated")

# Panels the gallery never opens: they show from the data the fixture already seeds (the spell
# bar), so a row waits for them to be visible instead.
SHOWN_BY_DATA = ("ActionBar", "ItemShortcuts", "Vitals", "Radar", "Target", "LinkStatus", "Effects", "MenuBar",
                 "Chat", "FellowshipInvite", "AllegianceRequest", "ServerDialog", "Experience", "Barber", "Trade",
                 "MiniGame", "Book")

# Panels the gallery never opens and no fixture shows: the row's own call (ROW_CALLS) shows them, so the
# row waits for them to be visible after it (the world tooltip's pose).
SHOWN_BY_CALL = ("WorldTooltip", "EditHud", "EffectPins", "Fellowship", "Feedback", "Lobby")

# The Map rows that add a personal marker: a run with one stages an empty marker file for the
# editor's account before its PIE and puts the developer's files back after.
MAP_MARKER_STATES = ("marker_remove",)

# The Journal tabs that show the local page store (Journal, Pages): a run with a row on one stages
# the page fixture before its PIE and puts the developer's files back after.
JOURNAL_PAGE_TABS = (1, 2)

# Contextual panel -> the one channel whose active publish opens it. The planner rests a
# contextual channel inactive after its panel's rows, so a capture shows at most one.
CONTEXTUAL = {
    "Vendor": "vendor",
    "ExternalContainer": "external",
    "CraftingSalvage": "crafting",
    "HousingContext": "housing_context",
}
CONTEXTUAL_REST = {"active": False}
# Crafting rests not-valid: that ends the salvage window's result history (#2010), so the results
# the in-flight rows settle never reach a later pass.
CONTEXTUAL_RESTS = {"crafting": {"active": False, "valid": False}}

# The channels the fixture region seeds. The publisher starts each from this state, and a
# panel whose rows changed one restores it afterwards, so later panels (and a --keep-pie
# session) see a populated inventory and a complete character.
BASELINE = {
    "inventory": {"items": _INVENTORY_POPULATED},
    "character": {},
    "squelch": {},
    # No fellowship and no invitation: the rest after FellowshipInvite's rows takes its invitation away (#2414).
    "fellowship": {},
    # No allegiance and no swear request: the rest after AllegianceRequest's rows takes its request away (#3336).
    "allegiance": {},
    # An empty ring the UE reader first reads, so the ServerDialog rows' popups are new to it (#2902).
    "server_dialogs": {},
    # A connected link, so every capture's link status dot is green (the LinkStatus rows vary it).
    "link_status": {},
    # No barber session (#2903): the rest after the Barber rows closes its window.
    "barber": {},
    # No trade (#3019); the Trade rows close their window themselves (an ended trade's stays up).
    "trade": {},
    # Retail's chess window hidden (#3225): the rest after the MiniGame rows closes the Chess window.
    "minigame": {},
    # No book open (#3987): the rest after the Book rows closes the Book window.
    "book": {"iid": 0},
}
