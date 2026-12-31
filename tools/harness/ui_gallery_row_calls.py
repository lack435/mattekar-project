"""UI gallery row calls (ADR 0046 P1): the in-editor MCP calls around one row's capture.

RowCall and ROW_CALLS, keyed by (panel, state) in ui_gallery_states.py's STATES; ui_gallery.py runs
them around each capture and ui_perf.py loops the live-safe ones. Re-exported by ui_gallery_states.
"""
from __future__ import annotations

from dataclasses import dataclass

try:
    from .ui_gallery_state_data import *  # noqa: F403 -- the records (its __all__)
except ImportError:  # direct script execution, or a file-path load (no package parent)
    import sys
    from pathlib import Path
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    if str(Path(__file__).resolve().parent) not in sys.path:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
    from ui_gallery_state_data import *  # noqa: F403


@dataclass(frozen=True)
class RowCall:
    """An in-editor MCP call around one capture: before it (its text result must contain
    before_expect, the setup calls run first, in order, and the then calls run after it, in
    order), and after it (the last result must contain after_expect). wait, when set, is a (tool,
    arguments, expect) polled after those calls until its text result contains expect, so the capture
    waits for what the panel is still loading (#3023: item art that streams in late)."""
    tool: str
    before: dict
    before_expect: str
    after: tuple
    after_expect: str
    setup: tuple = ()
    then: tuple = ()
    wait: tuple = ()


# In-editor calls around one capture. Vendor staging is client-local, so the staged row stages
# through ac_inventory, and the row clears it (and checks it clear) before the window rests.
# Glenden Wood Dungeon (landblock 0x01E3): a cell near its entrance and the player's place in it (landblock-local
# metres) and heading, as get_player read them live.
DUNGEON_PREVIEW_POSE = "01E302AD 96.365 -145.181 0.005 20"


def _console(command: str) -> dict:
    return {"toolset_name": "AcBridgeEditor.AcBridgeToolset", "tool_name": "ExecConsole",
            "arguments": {"command": command}}


# The Map's Dereth tab, a control of its window frame (refused when the Map has no dungeon tab).
_MAP_DERETH_TAB = _console("ac.Ui click Map Tab0")


def _spell_drop_call(command: str) -> RowCall:
    """An ac.ActionBar.SpellDrag preview before the capture, cleared after it."""
    return RowCall("call_tool", _console(command), "ok",
                   (_console("ac.ActionBar.SpellDrag clear"),), "ok")


def _spell_bar_shape_call(pose: str) -> RowCall:
    """An ac.ActionBar.Preview shape before the capture, cleared after it."""
    return RowCall("call_tool", _console(f"ac.ActionBar.Preview shape {pose}"), "ok",
                   (_console("ac.ActionBar.Preview clear"),), "ok")


def _shortcut_preview_call(pose: str) -> RowCall:
    """An ac.ItemShortcuts.Preview pose before the capture, cleared after it."""
    return RowCall("call_tool", _console(f"ac.ItemShortcuts.Preview {pose}"), "ok",
                   (_console("ac.ItemShortcuts.Preview clear"),), "ok")


def _effect_pins_call(spell_ids: tuple) -> RowCall:
    """The HUD's pinned effects posed for the capture (#2190; session only, never recorded), cleared after."""
    spells = " ".join(str(spell_id) for spell_id in spell_ids)
    return RowCall("call_tool", _console(f"ac.Magic.EffectPins pose {spells}"), "ok",
                   (_console("ac.Magic.EffectPins clear"),), "ok")


def _world_tooltip_call(anchor: str, **pointer) -> RowCall:
    """The world tooltip posed on a synthetic creature for the capture (#2209), ended after it."""
    return RowCall("ac_ui", {"action": "world_tooltip", "op": "pose", "iid": "0x80001234", "anchor": anchor,
                             "label": "Synthetic Drudge Skulker", "kind": "creature", "health": 72, "level": 12,
                             **pointer},
                   "Selected", ({"action": "world_tooltip", "op": "end"},), "ended")


def _fellowship_option_calls(arrow: str) -> tuple:
    """#2401: enter Edit HUD, open the fellowship's element menu, step both its options (Stamina, Mana), close the menu."""
    return ({"action": "open", "id": "EditHud", "settle_frames": 10},
            {"action": "click", "id": "Fellowship", "widget": "HudElementSettings", "settle_frames": 10},
            *({"action": "click", "id": "EditHud", "widget": f"EditHudElementMenu/EditHudElementOption{index}/{arrow}",
               "settle_frames": 10} for index in (0, 1)),
            {"action": "escape"})


def _vitals_layout_calls(arrow: str, options: tuple = (0,)) -> tuple:
    """#2402: enter Edit HUD, open the vitals' element menu and press the arrow of its option steppers (0 Layout, 1 Style,
    #2454), then close the menu."""
    return ({"action": "open", "id": "EditHud", "settle_frames": 10},
            {"action": "click", "id": "Vitals", "widget": "HudElementSettings", "settle_frames": 10},
            *({"action": "click", "id": "EditHud", "widget": f"EditHudElementMenu/EditHudElementOption{index}/{arrow}",
               "settle_frames": 10} for index in options),
            {"action": "escape"})


def _spell_bar_tabs_calls(arrow: str) -> tuple:
    """#2655: enter Edit HUD, open the spell bar's element menu and step its Show tabs option (2: after Scroll, Spell
    arrows)."""
    return ({"action": "open", "id": "EditHud", "settle_frames": 10},
            {"action": "click", "id": "ActionBar", "widget": "HudElementSettings", "settle_frames": 10},
            {"action": "click", "id": "EditHud", "widget": f"EditHudElementMenu/EditHudElementOption2/{arrow}",
             "settle_frames": 10})


def _spell_bar_tabs_row(in_edit_hud: bool) -> RowCall:
    """#2655: Show tabs stepped to Only in Edit HUD for the capture, outside Edit HUD (left with Done) or in it, then
    stepped back to Always."""
    restore = _spell_bar_tabs_calls("Decrease") + ({"action": "escape"},
                                                    {"action": "close", "id": "EditHud", "settle_frames": 10})
    if in_edit_hud:
        return RowCall("ac_ui", {"action": "escape"}, "Menus(dismissed)", restore[1:], "closed",
                       setup=_spell_bar_tabs_calls("Increase"))
    return RowCall("ac_ui", {"action": "close", "id": "EditHud", "settle_frames": 10}, "closed", restore, "closed",
                   setup=_spell_bar_tabs_calls("Increase") + ({"action": "escape"},))


def _vitals_option_row(options: tuple) -> RowCall:
    """#2402, #2454: the vitals' options stepped on for the capture (Edit HUD left with Done), then stepped back."""
    return RowCall(
        "ac_ui", {"action": "close", "id": "EditHud", "settle_frames": 10}, "closed",
        _vitals_layout_calls("Decrease", options) + ({"action": "close", "id": "EditHud", "settle_frames": 10},), "closed",
        setup=_vitals_layout_calls("Increase", options))


ROW_CALLS = {
    ("Lobby", "server_status"): RowCall(
        "call_tool", _console("ac.Lobby.Preview status"), "ok",
        (_console("ac.Lobby.Preview off"),), "ok"),
    **{
        ("Lobby", state): RowCall(
            "call_tool", _console(f"ac.Lobby.Preview {pose}"), "ok",
            (_console("ac.Lobby.Preview off"),), "ok")
        for state, pose in (("folders", "folders"), ("folder_wait", "wait"), ("folder_wait_failed", "waitfailed"))
    },
    **{
        ("MusicLab", pose): RowCall(
            "call_tool", _console(f"ac.music.Lab.Pose {pose}"), "ok",
            (_console("ac.music.Lab.Pose clear"),), "ok")
        for pose in ("automatic", "audition", "quiet", "disabled", "recording", "saving", "unavailable")
    },
    # P4-8 (#2226): the sample lines (the speech line last, its name actionable), and its name's menu
    # (on the lines row's lines, laid out by its capture: lines added in the same frame have no geometry).
    ("Chat", "lines"): RowCall("ac_ui", {"action": "chat", "op": "sample_lines"}, "added",
                               ({"action": "state", "id": "Chat"},), "Chat"),
    # P3-27c: text selected across the sample lines by a selection drag from the newest line's start up into
    # the lines above it (the log shows its end, so the oldest lines are out of view), ended after the capture.
    ("Chat", "selection"): RowCall(
        "ac_ui", {"action": "drag", "id": "Chat", "handle": "widget", "widget": "ChatLogLineLast", "dx": 220, "dy": -60},
        "dragged", ({"action": "chat", "op": "clear_selection"},), "cleared",
        setup=({"action": "focus", "id": "Chat"},)),
    ("Chat", "name_menu"): RowCall(
        "ac_ui", {"action": "click", "id": "Chat", "widget": "ChatLogLineLast", "button": "right"}, "clicked",
        ({"action": "escape"},), "Menus(dismissed)",
        setup=({"action": "focus", "id": "Chat"},)),
    ("Chat", "talk_focus_menu"): RowCall(
        "ac_ui", {"action": "click", "id": "Chat", "widget": "ChatTalkFocus"}, "clicked",
        ({"action": "escape"},), "Menus(dismissed)",
        setup=({"action": "focus", "id": "Chat"},)),
    # P4-7 (#2225): a window open through its owner (the button lights), and the System Menu open (the
    # gate disables the others); each closed again after the capture. The bar reads the registry five
    # times a second, so the then call (already open: nothing changes) gives it frames to repaint.
    ("MenuBar", "one_open"): RowCall("ac_ui", {"action": "open", "id": "Inventory", "settle_frames": 10}, "opened",
                                     ({"action": "close", "id": "Inventory"},), "closed",
                                     then=({"action": "open", "id": "Inventory", "settle_frames": 10},)),
    ("MenuBar", "gated"): RowCall("ac_ui", {"action": "open", "id": "SystemMenu", "settle_frames": 10}, "opened",
                                  ({"action": "close", "id": "SystemMenu"},), "closed",
                                  then=({"action": "open", "id": "SystemMenu", "settle_frames": 10},)),
    # #2397: a Settings page, opened from the root and its category clicked for the capture (the row's close ends it).
    **{
        ("SystemMenu", page.lower()): RowCall(
            "ac_ui", {"action": "click", "id": "SystemMenu", "widget": f"Category{page}", "settle_frames": 10},
            "clicked", (), "", setup=({"action": "click", "id": "SystemMenu", "widget": "SystemSettings"},))
        for page in _SETTINGS_PAGES
    },
    ("SystemMenu", "controls_save_profile"): RowCall(
        "ac_ui", {"action": "click", "id": "SystemMenu", "widget": "SettingsSaveBindingProfileAs",
                  "settle_frames": 10}, "clicked", (), "",
        setup=({"action": "click", "id": "SystemMenu", "widget": "SystemSettings"},
               {"action": "click", "id": "SystemMenu", "widget": "CategoryControls"},
               {"action": "scroll", "id": "SystemMenu", "widget": "SettingsSaveBindingProfileAs"})),
    # #2317: Settings > Interface, scrolled to Reset HUD Layout, its question asked for the capture and answered
    # Keep after it (never yes: that writes the player's layout).
    ("SystemMenu", "layout_confirm"): RowCall(
        "ac_ui", {"action": "click", "id": "SystemMenu", "widget": "ResetHudLayout", "settle_frames": 10}, "clicked",
        ({"action": "click", "id": "SystemMenu", "widget": "ResetHudLayoutPrompt/Cancel"},), "clicked",
        setup=({"action": "click", "id": "SystemMenu", "widget": "SystemSettings"},
               {"action": "click", "id": "SystemMenu", "widget": "CategoryInterface"},
               {"action": "scroll", "id": "SystemMenu", "widget": "ResetHudLayout"})),
    # #9542: Settings' search with results (an option that is off among them) and with none; the row's close ends it.
    **{
        ("SystemMenu", state): RowCall(
            "call_tool", _console(f"ac.Settings.Search {words}"), "ok", (), "",
            setup=(_console("ac.Ui click SystemMenu SystemSettings"),))
        for state, words in (("search", "compass"), ("search_no_match", "zzz"))
    },
    # #2534: Settings > Interface scrolled to its Nameplates and Combat Text sections (a row of each centred, its
    # heading above it); nothing is changed, and the row's close ends it.
    **{
        ("SystemMenu", state): RowCall(
            "ac_ui", {"action": "scroll", "id": "SystemMenu", "widget": widget, "settle_frames": 10}, "scrolled",
            (), "",
            setup=({"action": "click", "id": "SystemMenu", "widget": "SystemSettings"},
                   {"action": "click", "id": "SystemMenu", "widget": "CategoryInterface", "settle_frames": 10}))
        for state, widget in (("interface_nameplates", "NameplateVisibilityChoice"),
                              ("interface_combat_text", "FloatingCombatTextHideNoDamageTakenCheck"))
    },
    # ADR 0062 section 11: Settings > Presentation scrolled to the Season rows, with Automatic (its pace row) or Choose
    # (its seasons, the unbuilt ones off) pressed for the capture. Seasons are offered in the editor already; the switch
    # is set for a session that turned them off. The row's close cancels the draft, so nothing is changed.
    **{
        ("SystemMenu", f"presentation_season_{mode}"): RowCall(
            "call_tool", _console(f"ac.Ui click SystemMenu SeasonMode/Tab{tab}"), "clicked", (), "",
            setup=(_console("ac.Seasons.Available 1"),
                   _console("ac.Ui click SystemMenu SystemSettings"),
                   _console("ac.Ui click SystemMenu CategoryPresentation"),
                   _console("ac.Ui scroll SystemMenu Season")))
        for mode, tab in (("automatic", 0), ("choose", 1))
    },
    # #2475 S3: the Credits page, opened from the root for the capture (the row's close ends it).
    ("SystemMenu", "credits"): RowCall(
        "ac_ui", {"action": "click", "id": "SystemMenu", "widget": "SystemCredits", "settle_frames": 10}, "clicked",
        (), ""),
    # P5-1 (#2304): Edit HUD entered through the registry (the menu bar's button and the key's owner), left
    # with Done after the capture.
    ("EditHud", "editing"): RowCall("ac_ui", {"action": "open", "id": "EditHud", "settle_frames": 10}, "opened",
                                    ({"action": "close", "id": "EditHud"},), "closed"),
    # #2316: Reset's question asked at its button (answered Keep after the capture), and the Vitals' element menu
    # opened by the settings button beside its name bar (closed by Escape after it); both leave with Done.
    ("EditHud", "reset_confirm"): RowCall(
        "ac_ui", {"action": "click", "id": "EditHud", "widget": "EditHudReset", "settle_frames": 10}, "clicked",
        ({"action": "click", "id": "EditHud", "widget": "EditHudResetPrompt/Cancel"},
         {"action": "close", "id": "EditHud"}), "closed",
        setup=({"action": "open", "id": "EditHud", "settle_frames": 10},)),
    ("EditHud", "element_menu"): RowCall(
        "ac_ui", {"action": "click", "id": "Vitals", "widget": "HudElementSettings", "settle_frames": 10}, "clicked",
        ({"action": "escape"}, {"action": "close", "id": "EditHud"}), "closed",
        setup=({"action": "open", "id": "EditHud", "settle_frames": 10},)),
    # #2402: the vitals' Layout stepped to Horizontal in the element menu (session only), the menu closed and Edit HUD
    # left with Done for the capture; after it the same steps put Stacked back.
    ("Vitals", "horizontal"): _vitals_option_row((0,)),
    # #2454: the vitals' Style stepped to Compact, stacked and in the Horizontal row.
    ("Vitals", "compact"): _vitals_option_row((1,)),
    ("Vitals", "horizontal_compact"): _vitals_option_row((0, 1)),
    # #2401: both options shown for the capture (Edit HUD left with Done, which records nothing a tooling op did), then
    # stepped back; and Edit HUD's placeholder outside a fellowship.
    ("Fellowship", "stamina_mana"): RowCall(
        "ac_ui", {"action": "close", "id": "EditHud", "settle_frames": 10}, "closed",
        _fellowship_option_calls("Decrease") + ({"action": "close", "id": "EditHud", "settle_frames": 10},), "closed",
        setup=_fellowship_option_calls("Increase")),
    ("Fellowship", "edit_hud"): RowCall("ac_ui", {"action": "open", "id": "EditHud", "settle_frames": 10}, "opened",
                                        ({"action": "close", "id": "EditHud"},), "closed"),
    # #2190: active pins, inactive pins beside an active one, and Edit HUD's placeholder with nothing pinned.
    ("EffectPins", "active"): _effect_pins_call((0x0202, 0x0501, 0x0402)),
    ("EffectPins", "draining"): _effect_pins_call((0x0202, 0x0402, 0x0102, 0x0301)),
    ("EffectPins", "inactive"): _effect_pins_call((0x0202, 0x0101, 0x0301)),
    ("EffectPins", "edit_hud"): RowCall("ac_ui", {"action": "open", "id": "EditHud", "settle_frames": 10}, "opened",
                                        ({"action": "close", "id": "EditHud"},), "closed"),
    ("WorldTooltip", "bottom_right"): _world_tooltip_call("bottom_right"),
    ("WorldTooltip", "at_cursor"): _world_tooltip_call("at_cursor", x=640, y=360),
    # ADR 0035 P1: a learned spell's drag over the bar, before slot 2 and past the last slot; a spell
    # the spellbook does not hold, refused.
    ("ActionBar", "drop_insert"): _spell_drop_call(f"ac.ActionBar.SpellDrag preview {0x0101} 1"),
    ("ActionBar", "drop_append"): _spell_drop_call(f"ac.ActionBar.SpellDrag preview {0x0101} 2"),
    ("ActionBar", "drop_reject"): _spell_drop_call("ac.ActionBar.SpellDrag preview 4095 1"),
    # #2528 S2: the bar at other shapes and scrolls (session only, put back by clear).
    ("ActionBar", "vertical_column"): _spell_bar_shape_call("1 5 vertical"),
    ("ActionBar", "grid_block"): _spell_bar_shape_call("4 3 horizontal"),
    # #10473: no spell on any tab, with its tip.
    ("ActionBar", "empty"): RowCall("call_tool", _console("ac.ActionBar.Preview empty"), "ok",
                                    (_console("ac.ActionBar.Preview clear"),), "ok"),
    # #2655: Show tabs: Only in Edit HUD, outside Edit HUD (no strip, its room gone) and in it (the strip back).
    ("ActionBar", "tabs_hidden"): _spell_bar_tabs_row(False),
    ("ActionBar", "tabs_edit_hud"): _spell_bar_tabs_row(True),
    # P4-3 (#2216): slots past the ninth have no hotkey; #2528: the bar at other shapes (session only, its size
    # put back by clear); a drag's verdict and an edit in flight, posed.
    ("ItemShortcuts", "unbound"): _shortcut_preview_call("size 4 3"),
    ("ItemShortcuts", "grid_3x2"): _shortcut_preview_call("size 3 2"),
    ("ItemShortcuts", "tall_2x9"): _shortcut_preview_call("size 2 9"),
    ("ItemShortcuts", "single_1x1"): _shortcut_preview_call("size 1 1"),
    ("ItemShortcuts", "drop_accept"): _shortcut_preview_call("drop 3 accept"),
    ("ItemShortcuts", "drop_reject"): _shortcut_preview_call("drop 2 reject"),
    ("ItemShortcuts", "pending"): _shortcut_preview_call("pending 1"),
    # Selecting a contract and paging are the window's own state: the next row's publish (or
    # paging back) puts it back.
    ("Journal", "selected"): RowCall(
        "ac_ui", {"action": "click", "id": "Journal", "widget": "JournalContractRow0"}, "clicked",
        ({"action": "state", "id": "Journal"},), "Journal"),
    ("Journal", "timer"): RowCall(
        "ac_ui", {"action": "click", "id": "Journal", "widget": "JournalNextPage"}, "clicked",
        ({"action": "click", "id": "Journal", "widget": "JournalFirstPage"},), "clicked"),
    # Disband's question: asked by its click, put back by Cancel (the window's own state).
    ("Social", "confirm"): RowCall(
        "ac_ui", {"action": "click", "id": "Social", "widget": "SocialDisband"}, "clicked",
        ({"action": "click", "id": "Social", "widget": "SocialFellowshipPrompt/Cancel"},), "clicked"),
    # The search and selection are the sheet's own state (never saved while the gallery runs):
    # the row puts the search back on tab 0 (retail's Character Information, shown as Attributes), which selects nothing.
    ("CharacterSheet", "search"): RowCall(
        "ac_character", {"action": "configure", "tab": 2, "search": "a", "visible": True}, "accepted=1",
        ({"action": "configure", "tab": 0, "search": "", "visible": True},), "accepted=1"),
    ("CharacterSheet", "no_match"): RowCall(
        "ac_character", {"action": "configure", "tab": 2, "search": "zzz", "visible": True}, "accepted=1",
        ({"action": "configure", "tab": 0, "search": "", "visible": True},), "accepted=1"),
    # The training question for an untrained skill, answered no (nothing is spent).
    ("CharacterSheet", "train_confirm"): RowCall(
        "ac_character", {"action": "train", "target_id": 37}, "accepted=1",
        ({"action": "cancel_train"},), "accepted=1"),
    # A guest row selected (the sheet's own state; the next row's guests clear it). The list is near or
    # below the fold at the default size, so the setup scrolls the row into view and the row scrolls the
    # page back to its top. A taller window would reach the HUD under it on a short viewport (#8838).
    ("CharacterSheet", "guest_selected"): RowCall(
        "ac_ui", {"action": "click", "id": "CharacterSheet", "widget": "CharacterGuestRow0"}, "clicked",
        ({"action": "scroll", "id": "CharacterSheet", "widget": "CharacterGuestRow0", "to": "start"},), "scrolled",
        setup=({"action": "focus", "id": "Chat"},
               {"action": "scroll", "id": "CharacterSheet", "widget": "CharacterGuestRow0"})),
    # Abandon's question: asked by its click, put back by Keep (the window's own state). The Danger
    # zone is below the fold (at any size at Text Scale 1.5, #2201), so the setup scrolls the Property
    # tab to it, as a player would (no pointer event; Chat's focus keeps the viewport's pointer live
    # for the click); the question (taller than the button it replaces) scrolls its own answers into
    # view (#2205), and the row scrolls the tab back to its top.
    ("CharacterSheet", "abandon_confirm"): RowCall(
        "ac_ui", {"action": "click", "id": "CharacterSheet", "widget": "CharacterAbandon"}, "clicked",
        ({"action": "click", "id": "CharacterSheet", "widget": "CharacterAbandonPrompt/Cancel"},
         {"action": "scroll", "id": "CharacterSheet", "widget": "CharacterAbandonPrompt", "to": "start"}),
        "scrolled",
        setup=({"action": "focus", "id": "Chat"},
               {"action": "scroll", "id": "CharacterSheet", "widget": "CharacterAbandonPrompt"})),
    # A vital selected (the sheet's own state, never saved; the panel's last row). At Text Scale 1.5 the vitals are
    # below the fold, so the setup scrolls Health into view (Chat's focus keeps the viewport's pointer live for the
    # click, as above) and the row scrolls the list back to its top.
    ("CharacterSheet", "vital_selected"): RowCall(
        "ac_ui", {"action": "click", "id": "CharacterSheet", "widget": "CharacterVitalRow1"}, "clicked",
        ({"action": "scroll", "id": "CharacterSheet", "widget": "CharacterVitalRow1", "to": "start"},), "scrolled",
        setup=({"action": "focus", "id": "Chat"},
               {"action": "scroll", "id": "CharacterSheet", "widget": "CharacterVitalRow1"})),
    # The settings menu is the window's own state: its button opens it, Escape closes it (menus go
    # before Chat's entry, which the setup focuses so the viewport's pointer is live for the click).
    ("Inventory", "settings"): RowCall(
        "ac_ui", {"action": "click", "id": "Inventory", "widget": "InventorySettings"}, "clicked",
        ({"action": "escape"},), "Menus(dismissed)", setup=({"action": "focus", "id": "Chat"},)),
    # P3-20b: the window's own state, set through the tooling (never saved) and put back.
    ("Inventory", "selected"): RowCall(
        "ac_inventory", {"action": "select_item", "iid": "0x80000002"}, "accepted=1",
        ({"action": "select_item", "iid": "0"},), "accepted=1"),
    ("Inventory", "select_mode"): RowCall(
        "ac_inventory", {"action": "select_item", "iid": "0x80000008", "ctrl": True}, "accepted=1",
        ({"action": "select_item", "iid": "0"},), "accepted=1",
        setup=({"action": "select_item", "iid": "0x80000002", "ctrl": True},)),
    # Item art streams in after the pack fills (each PIE loads it anew), and art a later row asks for first
    # (the effects' colours) queues behind the earlier row's builds (#3023): wait until none is loading.
    **{("Inventory", state): RowCall(
        "ac_ui", {"action": "open", "id": "Inventory", "settle_frames": 10}, "already_open",
        ({"action": "state", "id": "Inventory"},), "Inventory",
        setup=({"action": "open", "id": "Inventory", "settle_frames": 10},),
        wait=("ac_inventory", {"action": "art_status"}, "loading=0"))
       for state, _payload, _tab in REMASTERED_STATES},
    ("Inventory", "full_pack"): RowCall(
        "ac_ui", {"action": "click", "id": "Inventory", "widget": "InventoryPack1"}, "clicked",
        ({"action": "click", "id": "Inventory", "widget": "InventoryPack0"},), "clicked",
        setup=({"action": "focus", "id": "Chat"},)),
    ("Inventory", "drag_merge"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x8000000D", "target": "0x80000002"},
        "shows=accept", ({"action": "preview_clear"},), "accepted=1"),
    ("Inventory", "drag_insert"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000009", "target": "0x80000007"},
        "shows=insert_before", ({"action": "preview_clear"},), "accepted=1"),
    ("Inventory", "drag_into_pack"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000009", "target": "0x8000000A"},
        "shows=into", ({"action": "preview_clear"},), "accepted=1"),
    ("Inventory", "drag_reject"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000001", "target": "0x80000003"},
        "shows=reject", ({"action": "preview_clear"},), "accepted=1"),
    ("Inventory", "drag_empty_slot"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000001", "target": "empty"},
        "shows=accept", ({"action": "preview_clear"},), "accepted=1"),
    ("Inventory", "icons_small"): RowCall(
        "ac_inventory", {"action": "icon_size", "size": 0}, "icon_size=32",
        ({"action": "icon_size", "size": -1},), "accepted=1"),
    ("Inventory", "icons_large"): RowCall(
        "ac_inventory", {"action": "icon_size", "size": 2}, "icon_size=64",
        ({"action": "icon_size", "size": -1},), "accepted=1"),
    # P3-20d: the kit menus, opened by a right-click (an item slot) or a click (the settings button); the
    # setup focuses Chat so the viewport's pointer is live, and Escape closes each (menus go first).
    ("Inventory", "item_menu"): RowCall(
        "ac_ui", {"action": "click", "id": "Inventory", "widget": "InventoryItem0/Slot", "button": "right"},
        "clicked", ({"action": "escape"},), "Menus(dismissed)", setup=({"action": "focus", "id": "Chat"},)),
    ("Inventory", "item_menu_worn"): RowCall(
        "ac_ui", {"action": "click", "id": "Inventory", "widget": "InventoryDollWeapon/Slot", "button": "right"},
        "clicked", ({"action": "escape"},), "Menus(dismissed)", setup=({"action": "focus", "id": "Chat"},)),
    ("Inventory", "settings_small"): RowCall(
        "ac_ui", {"action": "click", "id": "Inventory", "widget": "InventorySettingsMenu/InventoryIconSize/Tab0"},
        "clicked", ({"action": "click", "id": "Inventory", "widget": "InventorySettingsMenu/InventoryIconSize/Tab1"},
                    {"action": "escape"}), "Menus(dismissed)",
        setup=({"action": "focus", "id": "Chat"}, {"action": "click", "id": "Inventory", "widget": "InventorySettings"})),
    ("Inventory", "settings_large"): RowCall(
        "ac_ui", {"action": "click", "id": "Inventory", "widget": "InventorySettingsMenu/InventoryIconSize/Tab2"},
        "clicked", ({"action": "click", "id": "Inventory", "widget": "InventorySettingsMenu/InventoryIconSize/Tab1"},
                    {"action": "escape"}), "Menus(dismissed)",
        setup=({"action": "focus", "id": "Chat"}, {"action": "click", "id": "Inventory", "widget": "InventorySettings"})),
    ("ExternalContainer", "loot_menu"): RowCall(
        "ac_ui", {"action": "click", "id": "ExternalContainer", "widget": "ContainerItem0/Slot", "button": "right"},
        "clicked", ({"action": "escape"},), "Menus(dismissed)", setup=({"action": "focus", "id": "Chat"},)),
    ("ExternalContainer", "pack_open"): RowCall(
        "ac_ui", {"action": "click", "id": "ExternalContainer", "widget": "ContainerPack0/Slot"}, "clicked",
        ({"action": "click", "id": "ExternalContainer", "widget": "ContainerRootItem/Slot"},), "clicked",
        setup=({"action": "focus", "id": "Chat"},)),
    ("ExternalContainer", "loot_drag_accept"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000008", "target": "container"},
        "shows=accept", ({"action": "preview_clear"},), "accepted=1"),
    # P3-20c: the doll's rows, through the same tooling (never saved) and put back.
    ("Inventory", "doll_selected"): RowCall(
        "ac_inventory", {"action": "select_item", "iid": "0x80000701"}, "accepted=1",
        ({"action": "select_item", "iid": "0"},), "accepted=1"),
    ("Inventory", "doll_collapsed"): RowCall(
        "ac_inventory", {"action": "equipment_open", "open": False}, "equipment_open=0",
        ({"action": "equipment_open"},), "equipment_open=1"),
    ("Inventory", "doll_slots"): RowCall(
        "ac_inventory", {"action": "doll_slots", "slots": True}, "doll_slots=1",
        ({"action": "doll_slots"},), "accepted=1"),
    # The armour places a drag shows on are the Slots option's (#2914): shown for the row, then the player's own.
    ("Inventory", "doll_drag_legal"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000706", "target": "slot=0x2000"},
        "shows=accept", ({"action": "preview_clear"}, {"action": "doll_slots"}), "accepted=1",
        setup=({"action": "doll_slots", "slots": True},)),
    ("Inventory", "doll_drag_reject"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000707", "target": "slot=0x200"},
        "shows=reject", ({"action": "preview_clear"}, {"action": "doll_slots"}), "accepted=1",
        setup=({"action": "doll_slots", "slots": True},)),
    ("Inventory", "doll_underlays"): RowCall(
        "ac_inventory", {"action": "doll_slots", "slots": True}, "doll_slots=1",
        ({"action": "doll_slots"},), "accepted=1"),
    ("Inventory", "doll_portrait_drag"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000706", "target": "portrait"},
        "shows=accept", ({"action": "preview_clear"},), "accepted=1"),
    ("Vendor", "staged"): RowCall(
        "ac_inventory", {"action": "vendor_stage_buy", "iid": "0x80001002", "quantity": 3},
        "accepted=1", ({"action": "vendor_clear"}, {"action": "vendor_status"}),
        " staged=0 "),
    ("Vendor", "staged_both"): RowCall(
        "ac_inventory", {"action": "vendor_stage_buy", "iid": "0x80001002", "quantity": 3},
        "accepted=1", ({"action": "vendor_clear"}, {"action": "vendor_status"}), " staged=0 ",
        setup=({"action": "vendor_stage_sell", "iid": "0x80000007"},)),
    # Commit with a purchase staged asks first (state 1, awaiting confirmation); clearing the
    # stage answers it.
    ("Vendor", "confirm"): RowCall(
        "ac_inventory", {"action": "vendor_commit"}, " state=1 ",
        ({"action": "vendor_clear"}, {"action": "vendor_status"}), " state=0 steps=0/0 staged=0 ",
        setup=({"action": "vendor_stage_buy", "iid": "0x80001002", "quantity": 3},)),
    # Two sales, then eight purchases; the last staged scrolls into view.
    ("Vendor", "staged_many"): RowCall(
        "ac_inventory", {"action": "vendor_stage_buy", "iid": _VENDOR_MANY_BUYS[-1], "quantity": 1},
        "accepted=1", ({"action": "vendor_clear"}, {"action": "vendor_status"}), " staged=0 ",
        setup=({"action": "vendor_stage_sell", "iid": "0x80000002"},
               {"action": "vendor_stage_sell", "iid": "0x80000007"},
               *({"action": "vendor_stage_buy", "iid": iid, "quantity": 1}
                 for iid in _VENDOR_MANY_BUYS[:-1]))),
    # Two Armatures (13,500) with 7,848 in the purse.
    ("Vendor", "not_enough"): RowCall(
        "ac_inventory", {"action": "vendor_stage_buy", "iid": "0x80001001", "quantity": 2},
        "accepted=1", ({"action": "vendor_clear"}, {"action": "vendor_status"}), " staged=0 "),
    ("Vendor", "selected"): RowCall(
        "ac_ui", {"action": "click", "id": "Vendor", "widget": "VendorStockRow1"}, "clicked",
        ({"action": "state", "id": "Vendor"},), "Vendor", setup=({"action": "focus", "id": "Chat"},)),
    ("Vendor", "category"): RowCall(
        "ac_ui", {"action": "choose", "id": "Vendor", "widget": "VendorCategory", "key": "Weapons"}, "chosen",
        ({"action": "choose", "id": "Vendor", "widget": "VendorCategory", "key": "All"},), "Vendor"),
    ("Vendor", "drag_accept"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000007", "target": "vendor"},
        "shows=accept", ({"action": "preview_clear"},), "accepted=1"),
    ("Vendor", "drag_reject"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000009", "target": "vendor"},
        "shows=reject", ({"action": "preview_clear"},), "accepted=1"),
    ("Vendor", "sell_quantity"): RowCall(
        "ac_inventory", {"action": "vendor_drop", "iid": "0x80000008"}, " asking=1 ",
        ({"action": "vendor_clear"}, {"action": "vendor_status"}), " staged=0 "),
    # P3-23: the salvage window's own state, through its tooling (never salvaged) and put back.
    ("CraftingSalvage", "drag_accept"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000007", "target": "crafting"},
        "shows=accept", ({"action": "preview_clear"},), "accepted=1"),
    ("CraftingSalvage", "drag_reject"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000001", "target": "crafting"},
        "shows=reject", ({"action": "preview_clear"},), "accepted=1"),
    ("CraftingSalvage", "staged"): RowCall(
        "ac_inventory", {"action": "crafting_stage", "iids": ["0x80000007", "0x80000009", "0x8000000B"]},
        "accepted=1", ({"action": "crafting_clear"}, {"action": "crafting_status"}), " staged=0 "),
    ("CraftingSalvage", "pack"): RowCall(
        "ac_inventory", {"action": "crafting_stage", "iid": "0x8000000A"},
        "accepted=1", ({"action": "crafting_clear"}, {"action": "crafting_status"}), " staged=0 "),
    ("CraftingSalvage", "settings"): RowCall(
        "ac_ui", {"action": "click", "id": "CraftingSalvage", "widget": "CraftingSettings"}, "clicked",
        ({"action": "escape"},), "Menus(dismissed)", setup=({"action": "focus", "id": "Chat"},)),
    ("HousingContext", "drag_accept"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000002", "target": "housing"},
        "shows=accept", ({"action": "preview_clear"},), "accepted=1"),
    ("HousingContext", "drag_reject"): RowCall(
        "ac_inventory", {"action": "preview_drop", "iid": "0x80000001", "target": "housing"},
        "shows=reject", ({"action": "preview_clear"},), "accepted=1"),
    ("HousingContext", "staged"): RowCall(
        "ac_inventory", {"action": "housing_stage", "iid": "0x80000002"},
        "accepted=1", ({"action": "housing_clear"}, {"action": "housing_status"}), " staged=0 "),
    ("HousingContext", "pack"): RowCall(
        "ac_inventory", {"action": "housing_stage", "iid": "0x80000003"},
        "accepted=1", ({"action": "housing_clear"}, {"action": "housing_status"}), " staged=0 "),
    ("HousingContext", "confirm"): RowCall(
        "ac_inventory", {"action": "housing_submit"}, " asking=1 ",
        ({"action": "housing_clear"}, {"action": "housing_status"}), " staged=0 pending=0 asking=0 ",
        setup=({"action": "housing_stage", "iids": ["0x80000002", "0x80000003"]},)),
    ("HousingContext", "proxy_confirm"): RowCall(
        "ac_inventory", {"action": "housing_submit"}, " asking=1 ",
        ({"action": "housing_clear"}, {"action": "housing_status"}), " staged=0 pending=0 asking=0 ",
        setup=({"action": "housing_stage", "iid": "0x80000002"},)),
    ("CraftingSalvage", "confirm"): RowCall(
        "ac_inventory", {"action": "crafting_submit"}, " asking=1 ",
        ({"action": "crafting_clear"}, {"action": "crafting_status"}), " staged=0 pending=0 asking=0 ",
        setup=({"action": "crafting_stage", "iid": "0x80000007"},)),
    # #2085 and #2010: in flight through the Harness-only fixture ops (the writer sends nothing on a
    # Harness section); every row settles its own payment or salvage before the next row.
    ("HousingContext", "paying"): RowCall(
        "ac_inventory", {"action": "housing_pending"}, " pending=1 ",
        ({"action": "housing_result", "outcome": "succeeded"}, {"action": "housing_status"}),
        " staged=0 pending=0 asking=0 message= ",
        setup=({"action": "housing_stage", "iids": ["0x80000002", "0x80000003"]},)),
    ("HousingContext", "payment_failed"): RowCall(
        "ac_inventory", {"action": "housing_result", "outcome": "failed"}, "didn't go through",
        ({"action": "housing_stage", "iids": ["0x80000002", "0x80000003"]}, {"action": "housing_pending"},
         {"action": "housing_result", "outcome": "succeeded"}, {"action": "housing_status"}),
        " staged=0 pending=0 asking=0 message= ",
        setup=({"action": "housing_stage", "iids": ["0x80000002", "0x80000003"]},
               {"action": "housing_pending"})),
    ("CraftingSalvage", "salvaged"): RowCall(
        "ac_inventory", {"action": "crafting_result", "units": 5}, "Salvaged ",
        ({"action": "crafting_clear"}, {"action": "crafting_status"}), " staged=0 pending=0 ",
        setup=({"action": "crafting_stage", "iids": ["0x80000007", "0x80000009"]},
               {"action": "crafting_pending"}, {"action": "crafting_result", "units": 12},
               {"action": "crafting_stage", "iid": "0x8000000B"}, {"action": "crafting_pending"})),
    ("CraftingSalvage", "salvaging"): RowCall(
        "ac_inventory", {"action": "crafting_pending"}, " pending=1 ",
        ({"action": "crafting_result"}, {"action": "crafting_clear"}, {"action": "crafting_status"}),
        " staged=0 pending=0 ",
        setup=({"action": "crafting_stage", "iids": ["0x80000007", "0x80000009", "0x8000000B"]},)),
    ("ChatSettings", "custom_warning"): RowCall(
        "ac_ui", {"action": "chat", "op": "color", "key": "chat.speech", "value": "#303030"},
        "chat.speech=#303030", ({"action": "chat", "op": "color", "value": "player"},), "custom"),
    ("ChatSettings", "combat_options"): RowCall(
        "ac_ui", {"action": "click", "id": "ChatSettings", "widget": "ChatSettingsHideEvades"}, "clicked",
        ({"action": "chat", "op": "color", "value": "player"},), "custom",
        setup=({"action": "click", "id": "ChatSettings", "widget": "ChatSettingsHideZeroDamage"},)),
    # #7423: the feedback window opened as the System Menu's Feedback opens it, with a developer key on this machine (a
    # closed port: the rows never send), closed after.
    ("Feedback", "feedback"): RowCall(
        "call_tool", _console("ac.Feedback.Open feedback"), "ok", (_console("ac.Feedback.Open close"),), "ok",
        setup=(_console("ac.Feedback.DevDsn http://gallery@127.0.0.1:9/1"),)),
    ("Feedback", "bug"): RowCall(
        "call_tool", _console("ac.Feedback.Open bug The bank door in Holtburg does not open when I use it."), "ok",
        (_console("ac.Feedback.Open close"),), "ok",
        setup=(_console("ac.Feedback.DevDsn http://gallery@127.0.0.1:9/1"),)),
    # #7489: Send pressed against that closed port: the report cannot reach the service, and the window offers to save
    # it or post it on GitHub (the configured IssueUrl, which every build reads). Nothing is pressed after Send.
    ("Feedback", "send_failed"): RowCall(
        "call_tool", _console("ac.Feedback.Open bug The bank door in Holtburg does not open when I use it."), "ok",
        (_console("ac.Feedback.Open close"),), "ok",
        setup=(_console("ac.Feedback.DevDsn http://gallery@127.0.0.1:9/1"), _console("ac.Feedback.ResetLimits")),
        then=(_console("ac.Ui click Feedback FeedbackSend"),),
        # The window's text is the player's (ac_ui text skips it); a scroll to Save is refused while it is hidden.
        wait=("ac_ui", {"action": "scroll", "id": "Feedback", "widget": "FeedbackSaveReport"}, "scrolled")),
    # #4956, the Map's right-click menu and marker dialog, driven by ac.Map.MarkerMenu (a right click at the map's
    # middle) and ac.Ui on its entries. A spot's menu reads Copy coordinates (Item0), Add marker here (Item1), Add
    # marker where I stand; a marker's Edit marker (Item0), Remove marker (Item1).
    # #7827: the fixture's player stands in an EnvCell, so with the DATs the Map opens on its dungeon tab; these rows
    # pick the Dereth tab first (only the dungeon row shows the dungeon).
    ("Map", "open"): RowCall("call_tool", _MAP_DERETH_TAB, "clicked", (), ""),
    ("Map", "marker_menu"): RowCall(
        "call_tool", _console("ac.Map.MarkerMenu spot 12.5 -34.5"), "AC_MAP_MARKER_MENU opened",
        (_console("ac.Map.MarkerMenu close"),), "AC_MAP_MARKER_MENU closed", setup=(_MAP_DERETH_TAB,)),
    ("Map", "marker_add"): RowCall(
        "call_tool", _console("ac.Ui click Map MapMarkerMenu/Item1"), "clicked",
        (_console("ac.Ui click Map MapMarkerCancel"),), "clicked",
        setup=(_MAP_DERETH_TAB, _console("ac.Map.MarkerMenu spot 12.5 -34.5"))),
    # Remove's question over a marker the setup adds through the dialog (in the staged, empty marker file); its
    # Confirm removes the marker again.
    ("Map", "marker_remove"): RowCall(
        "call_tool", _console("ac.Ui click Map MapMarkerMenu/Item1"), "clicked",
        (_console("ac.Ui click Map MapMarkerPrompt/Confirm"),), "clicked",
        setup=(_MAP_DERETH_TAB, _console("ac.Map.MarkerMenu spot 12.5 -34.5"),
               _console("ac.Ui click Map MapMarkerMenu/Item1"),
               _console("ac.Ui click Map MapMarkerSave"), _console("ac.Map.MarkerMenu selected"))),
    # #2902: Escape dismisses a popup after its capture (OK), so the next row's is the one showing. A question's
    # rows press nothing: on the synthetic section no answer can reach a bridge (the input writer opens none), so
    # its No is refused and the player-facing warning would land in the next capture (#8775). The next publish
    # withdraws the question instead, as the bridge does when a question closes.
    # #3019: an ended trade's window stays up until the player closes it, so the last Trade row closes it.
    ("Trade", "long_lists"): RowCall("ac_ui", {"action": "list"}, "Trade",
                                     ({"action": "close", "id": "Trade"},), "closed"),
    **{("ServerDialog", state): RowCall("ac_ui", {"action": "list"}, "ServerDialog", ({"action": "escape"},),
                                        "AcServerDialogDomain") for state in ("notice", "long_text")},
    ("Map", "settings"): RowCall(
        "ac_ui", {"action": "click", "id": "Map", "widget": "MapSettings"}, "clicked",
        ({"action": "escape"},), "Menus(dismissed)",
        setup=({"action": "click", "id": "Map", "widget": "Tab0"}, {"action": "focus", "id": "Chat"})),
    # ADR 0058: the player posed in Glenden Wood Dungeon (ac.DungeonMap preview; its area builds from the
    # player's DATs on a worker, so the capture waits for it), the Map on its dungeon tab and the radar's
    # dungeon underlay, the whole area shown; the pose is cleared after.
    **{(panel, "dungeon"): RowCall(
        "call_tool", _console(f"ac.DungeonMap preview {DUNGEON_PREVIEW_POSE}"), "AC_DUNGEON_MAP",
        (_console("ac.DungeonMap preview clear"),), "area=none",
        wait=("call_tool", _console("ac.DungeonMap"), "area=01E3"))
       for panel in ("Map", "Radar")},
}
