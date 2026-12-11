// ac_bridge_protocol.h
//
// THE CONTRACT. This single header defines the shared-memory layout that three
// processes agree on:
//   * the x86 bridge DLL injected into acclient.exe  (writer)
//   * the x64 Unreal Engine 5 process               (reader: render + input)
//   * the x64 MCP debug server                       (reader: introspection)
//
// Rules that keep it ABI-identical across the 32-bit/64-bit boundary:
//   * fixed-width integer types only, never pointers or size_t
//   * NATURAL alignment, identical on x86 and x64 (no #pragma pack -- the single
//     8-byte field, frame_index, is placed at a naturally 8-aligned offset, so
//     both ABIs lay every struct out identically). Sizes are static_asserted.
//   * additive, versioned changes only (bump AC_BRIDGE_PROTOCOL_VERSION)
//
// SYNC MODEL: double-buffer + per-buffer seqlock validation.
//   The shared region holds a small control block plus TWO frame buffers. The
//   writer (the bridge's FrameSleep tick, single writer) fills the *back* buffer, then
//   atomically flips control.active_index to point at it. Readers (UE, MCP) copy
//   whichever buffer is active. Because the writer never writes the active
//   buffer, readers are wait-free in the common case (no retry).
//   The per-buffer seqlock (header.seq: odd = write in progress) is a safety net
//   for the rare case where a reader stalls longer than one frame and the writer
//   laps it back onto the same buffer -- then the seq check fails and the reader
//   retries. Use the AcBridge_* helpers below, which carry the required memory
//   barriers; do not hand-roll the sequence/flip dance.
//   A named mutex (AC_BRIDGE_MUTEX_NAME) guards the input/control channel
//   (reader -> client), which is a separate, low-rate path.

#ifndef AC_BRIDGE_PROTOCOL_H
#define AC_BRIDGE_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "ac_spellbook_transport.h"

// v182 appends the retail UI layout extension: the world name and the gameplay windows' saved boxes, and UE's
// requests to move or resize a retail window through its own MoveTo / ResizeTo (#5387).
// v180 appends Original View actor room memberships under the world frame seqlock.
// v179 appends Original View sky particle snapshots under the world frame seqlock.
// v178 appends the retained fixed-function fog to each Original View entity snapshot.
// v176 appends door room registrations to each Original View entity snapshot.
// v174 appends the Original View entity part snapshots and preserves every v173 offset.
// v172 appends original_view_sky[2] after item_lines and preserves every v171 offset.
// Each entry carries the realized sky IDs and cloud UV, paired to its world frame under that frame's seqlock.

// v183 appends the selected object's item type, useability and combat use under the selection seqlock.
#define AC_BRIDGE_PROTOCOL_VERSION 199  /* v199: the player inventory snapshot carries the player's own gender and PK status (AcInventorySnapshotHeader's former _reserved[0..1] are gender and player_killer_status, valid with AC_INVENTORY_SNAPSHOT_GENDER_KNOWN (1 << 7) and AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN (1 << 8); no layout change): STypeInt 113 and an AcPlayerKillerStatus read as retail's ACCWeenieObject::IsPK / IsPKLite read the weenie's _bitfield, for the character sheet header; a v198 reader rejects the new bits. v198: the exact inventory merge request can mark a loose ground source. v197: the writable player-option allowlist covers every option retail's Options > Character page shows (0-48, 50 and 52; 39 stays) and the snapshot publishes option 52 (AC_PLAYER_OPTION_COUNT 53), so the snapshot's supported words change and a v196 reader rejects them; no layout change (#7119). v196: add AC_OBJ_WORLD_PICK_REJECTED to world object flags (no layout change); v195: adds AC_RETAIL_UI_WINDOW_OP_SET_VISIBLE (the window's own SetVisible) and appends AcRetailUiWindowDisplay retail_ui_display (each gameplay window's saved visibility 0x1000008A, live visibility and chat opacities), paired with retail_ui.layout under its seqlock (#5387). v194: AC_JOURNAL_CONTRACT_REPEATABLE marks a Contract whose catalog entry has a repeat-time quest flag (CContract +0x34), so a stage-3 row past its repeat timer reads "Available" rather than "Done" as retail's Contracts tab does (#5403); no layout change. v193: append AcRetailSpellFormulaSeed (#5698), paired with the retail UI layout snapshot. v192: publish effective per-window retail chat filters; v191: adds Cast eligibility facts to AcSelectionFlags with no layout change (#5515). v190: append the retained retail chat history snapshot; v188: expands the writable player-option mask for the combat panel (#5515), with no layout change. v187: Display Timestamps (player option 33) joins the writable player-option mask (#5362); no layout change. v186: appends the selected item's mana (AcSelectionMana selection_mana, after spellbook; every v185 offset unchanged): the last answer to the client's own item-mana query (ClientUISystem::Handle_Item_QueryItemManaResponse), VALID when it succeeded for the selected iid, paired with selection under its seqlock, so a reader shows retail's toolbar mana meter (#5403). v185: appends live spellbook settings and requests (#5535). v184: publishes black-fog contact blanking in AcRadarFlags (no layout change). v183: appends the selected object's use metadata under the selection seqlock (#5453). v182: appends retail UI layout state (the world name, the gameplay windows' saved boxes) and retail window moves (#5387). v181: appends the live Original View landscape distance preference. v180: appends Original View actor room registrations. v179: pairs sky particle rows with each world frame. v178: publishes retained Original View entity fog. v177: records a resident animation startup snapshot in the separate v3 shadow ring. v176: carries door registrations in Original View entity frames. v175: records physics timing in the separate v2 shadow ring.  v174: appends the Original View entity part snapshots. v173: publishes the retail standard object texture choice in AcFrameFlags (no layout change). v172: appends the realized Original View sky background snapshot. v171: an object flag for a vendor (no layout change): AC_OBJ_IS_VENDOR (the weenie's PublicWeenieDesc bitfield has BF_VENDOR, 0x200), set beside the other kind bits, so the world map can remember the vendors the character has seen (ADR 0026). v170: the bridge sets AC_OBJ_IS_ITEM (long defined, never set until now; no layout change): an object whose weenie has an ITEM_TYPE, is not a creature and is neither BF_STUCK nor BF_CORPSE, and is none of a door, portal, lifestone, switch, house hook or the player: what could be picked up. An item is never AC_OBJ_SOLID, so the camera does not meet a non-ethereal item on the ground as a wall, and a reader keys what lies loose to pick up on the flag (#4883). v169: an object flag for what is in flight (no layout change): AC_OBJ_IS_MISSILE (the CPhysicsObj state has MISSILE_PS: a spell's projectile, an arrow, a thrown weapon). From v169 a missile is never AC_OBJ_SOLID, so the camera does not meet it as a wall, and a reader keeps it out of what lies loose to pick up by this flag, where it used to by SOLID (#4742). v168: three object flags for the dungeon map's landmarks (ADR 0058; no layout change): AC_OBJ_IS_PORTAL (the weenie's ITEM_TYPE has TYPE_PORTAL), AC_OBJ_IS_LIFESTONE (its PublicWeenieDesc bitfield has BF_LIFESTONE) and AC_OBJ_IS_SWITCH (a stuck weenie usable from a distance that is none of a door, portal, lifestone, creature, container, book or house hook: the client is never told what a lever or button is, so this is a rule, not a fact). v167: AcInput.ue_fast_portal (the former _logoff_reserved; no layout change): while UE holds it set during a teleport the bridge holds, the bridge ends the client's fixed portal-space timers (gmSmartBoxUI::UseTime states 4-6) at once, so a survey tool's teleport lands in about the client's load time instead of 6-9 s; the ack gate is unchanged (ADR 0012). v166: a particle CREATE event carries the PhysicsScript that created the emitter (AcParticleEvent.script_id, the former _pad; no layout change): the bridge notes the script whose hook ScriptManager::NextHook (0x51BF20) handed out during ScriptManager::UpdateScripts (0x51BFB0) on the same physics object, so a reader can tell a spell's emitters from another effect's that shares an emitter info; 0 for an emitter no script created (an animation hook, a DefaultScript before capture) (#4742 S2). v165: retail's Olthoi garble of a speech or tell (the line the client printed in place of the words the server sent, re/offsets/chat.md "Speaker markers") publishes as an AC_UI_EVENT_SYSTEM_TEXT record of the call's chat type (0x02 speech, 0x03 tell) with AC_UI_SYSTEM_TEXT_SPEAKER, instead of that call's AC_UI_EVENT_CHAT record, and a chat record's sender_name no longer carries retail's trailing '^'/'&' speaker marker (no layout change; #4694). v164: the rest of retail's item examine lines (AcItemLinesTail item_lines, appended after inscription; every v163 offset unchanged): one AcItemLinesRecord per item-detail slot, paired to the detail record like the v117, v157 and v161 tails, carrying what ItemExamineUI reads for its ammunition, missile range, a weapon's elemental damage bonus, salvage count, cloak, Allegiance Rank / heritage / attribute / vital activation requirements and its allowed wielder and activator lines (the weenie's valid locations and ammunition type, the weapon profile's maximum velocity, ints 204, 170, 352, 110, 188 and 257-260, bools 85 and 94 and string 25, each name read through the client's own name helpers), each gated as retail gates it (#4641). v163: the item-use record carries a portal's restrictions and an item's remaining lifespan (AcItemUseRecord's former _reserved[0..1] are portal_bitmask and remaining_lifespan, valid with AC_ITEM_USE_PORTAL and AC_ITEM_USE_LIFESPAN; no layout change): int 111 (PortalBitmask) whenever a portal's appraisal has it, and int 268 (RemainingLifespan) when ints 267 and 98 are present too, the gates retail's ItemExamineUI applies before its "may not use this portal", "cannot be recalled nor linked to", "cannot be summoned" and "This item expires in" / "is in the act of disintegrating" lines; a v162 reader ignores the bits. v162:a part swap (AcPartSwap) is published when the part's APPLIED GfxObj (the slot of its degrade chain that owns the chain's table) differs from the Setup default, and gfx_did names the GfxObj the client draws at close range (datpipe's ClosestDrawnGfxObj, the id the mesh corpus and remastered pieces key by), never the slot of the client's current distance LOD; a part held at a LOD no longer publishes its own LOD mesh as a swap, and the texture-override diff compares against the slot the part's surfaces were copied from (no layout change; #4601). v161: inscribing an item (AcItemInscriptionTail item_inscription and AcInscriptionTransport inscription, appended after book_text; every v160 offset unchanged): one AcItemInscriptionRecord per item-detail slot, paired to the detail record like the v117 and v157 tails, says whether the item takes an inscription, who wrote it (string 8) and whether this player may change it (ItemExamineUI::SetInscriptionEditableState's rule), and UE's inscription goes to the server through CM_Writing::Event_SetInscription, as retail's examine panel sends it; the detail record's text is now the client's Windows-1252 decoded to UTF-8, not ASCII with '?' (#4010). v160: writing in a book (AcBookText book_text, appended after book; every v159 offset unchanged): AC_BOOK_OP_SET_PAGE_TEXT puts the player's text into retail's page field (UIElement_Text::SetText) for retail's own page turn or close to save, a SHOW_PAGE one past the last page adds a page while the book has room, and four refusals say why a write was refused (#3987). v159: the book being read (AcBookExtension book, appended after item_use; every v158 offset unchanged): retail's book window (gmBookUI) published each frame (the book's iid, page limits, title and every page's author and text) and UE's request (show a page, close) applied through the window's own calls, so a player can read books, notes and letters (#3987). v158: the action bar's parts publish independently (no layout change): VALID means the panel, combat mode and presentation read, and COMBAT_VALID and SPELLS_VALID each say whether that part did, so a melee character whose spell bar does not read keeps its combat bar; a part that did not read is zeros; a v157 reader rejects a VALID bar without SPELLS_VALID (#3990). v157: the item-use tail (AcItemUseTail item_use, appended after retail_actions; every v156 offset unchanged): one AcItemUseRecord per item-detail slot, paired to the detail record by iid, player epoch and detail generation under the same seqlock as the v117 examine tail, carrying what retail's item examine panel shows of an item's use (ItemExamineUI ShowUsage, ShowLevelLimitInfo, ShowUsageLimitInfo, the boost, healing kit, capacity and pages, lock, mana stone, keys and uses, and craftsman lines): the use text, level restrictions, destination, use requirements, what a consumable restores, a healing kit's bonuses, a container's capacity, a book's pages, a lock, a mana stone, keys, uses remaining and its maker, each gated as retail gates it (#3832). v156: the appraisal carries the words retail's player and creature examine panels wrote (AcUiAppraisal.examine_count, examine_bytes and examine_text, appended after creature_level with AC_APPRAISAL_HAS_EXAMINE_TEXT; 212 -> 2100 inside the 2112-byte UI-event union, so the stride is unchanged): the bridge publishes the appraisal after the client's own CharExamineUI or CreatureExamineUI fill ran inside CM_Examine::SendNotice_SetAppraiseInfo and packs what it set (the title, heritage, profession, PK status, allegiance and creature type, and each AddLineToMiscInfo row: society, allegiance, armor levels, ratings, birth, age, deaths, titles, ...), so the target frame's Details show a player as retail does (#3804). v155: Original View can hide the original client's own UI (AC_LEGACY_CONTROL_HIDE_CLIENT_UI on AcLegacyViewControl.flags; no layout change): while it is set with a fresh request the bridge clears SceneTool.RenderUIObjects (0x818C0C), the flag SceneTool::EndFrame tests before RenderUI::RenderObjects, so the captured frame is the world without retail's panels (acknowledged by AC_LEGACY_FRAME_CLIENT_UI_HIDDEN on the descriptor), and puts the client's value back when the bit or the request clears, the heartbeat goes stale, or on eject; UE sets it while the cinematic clean feed is on, so a capture shows the original picture clean (#2892). v154: retail input actions (AcRetailActionTransport retail_actions, appended after world_name_art; every v153 offset unchanged): UE queues one of retail's own keymap actions (an input action id and the input map that binds it: SelectionNextMonster on ItemSelectionCommands, MovementRunLock on MovementCommands, ...) in a 16-entry ring, and the bridge hands each, in order, to the callback the client registered for that map through CInputManager::SendActionToListeners, as a key press does, so the client's own handler runs it with retail's semantics (selection cycling, previous selection, autorun, use / examine / pick up / split the selected object; #3698). v153:the world-name art carries the weenie's bitfield (AcWorldNameArt.weenie_bitfield, was _reserved; no layout change): PublicWeenieDesc._bitfield of the object a world-name answer named, so UE refuses a drag off the ground that would start on a stuck object (AC_WEENIE_BITFIELD_STUCK: a portal, a chest) and leaves the press to the camera, as the bridge refuses its drop (#3516). v152: the world-name answer's icon (AcWorldNameArt world_name_art, appended after player_move_to; every v151 offset unchanged): the base icon, underlay and overlay DIDs of the object a world-name answer named, under their own seqlock and stamped with the same request_seq and iid, so a drag of an object straight off the ground shows its own icon (#3490). v151: the player's move-to (AcPlayerMoveTo player_move_to, appended after minigame; every v150 offset unchanged): the move-to in flight (its movement type, the object it seeks, how long since it last made progress) and how the last one ended, and the bridge cancels one that has made no progress for 3 s while the player stood in place through the client's own CPhysicsObj::cancel_moveto, as a movement key does, because retail counts those frames but never gives up and the server's move has no fail distance, so a use blocked by a wall or a closed door ran in place until a key press (#3449). v150: the dialog ring's server yes/no entries also carry the server's skill, attribute and augmentation questions (server_type 2, 3 and 6 beside the barber's 7; no layout or kind change), worded as retail's with " Continue?" after the server's text and answered through Event_ConfirmationResponse under their own type (#3327). v149: the dialog ring also carries the client's own yes/no questions (AC_SERVER_DIALOG_KIND_CLIENT_YES_NO = 3; no layout change): a dialog the client raised through DialogFactory::MakeCallbackDialogInCurrentUI (@die, @house abandon, the PK and NPK altars, a volatile rare, a spell's removal, a mana stone or salvage warning outside Mattekar's own target mode, ...) is published while the client shows it, server_context its dialog context, and UE's answer presses that dialog's own Yes or No (ConfirmationDialog::ListenToElementMessage), so the client's callback runs as on a click (#3326); a v148 reader drops the new kind. v148: the character snapshot carries the player's vitae (AcCharacterSnapshotHeader's former _reserved[0..2] are vitae, vitae_cp_pool and vitae_cp_threshold, valid with AC_CHARACTER_SNAPSHOT_VITAE (1 << 5); no layout change): the vitae multiplier, the vitae XP pool and the pool that returns the next 1%, as retail's vitae indicator and gmVitaeUI read them, so the HUD can show the penalty and the experience still needed (#3311); a v147 reader rejects the flag. v147: the chess board (AcMiniGameExtension minigame, appended after spell_endowment; every v146 offset unchanged): retail's mini-game window (gmMiniGameUI and its GameBoardGrid) published each frame (shown, the game and your team, whose turn, the 64 squares and retail's piece icons, a stalemate offer, check, how the last game ended) and UE's request (move a piece, offer or take back a stalemate, resign, hide the window) applied through the window's own calls, so the client's chess rules and the server stay the authority (#3225). v146: the spell-bar endowment (AcSpellEndowmentExtension spell_endowment, appended after trade; every v145 offset unchanged): retail's spell bar shows a wielded caster's built-in spell (the held item's PublicWeenieDesc._spellID) beside the open tab's favorites, keeps it in gmSpellcastingUI (m_endowmentItemID/m_endowmentSpellID) and remembers per tab whether it is the selection (SpellCastSubMenu.m_endowmentSelected); the bridge publishes it with the spell's metadata and applies UE's SELECT (retail's click on it) and CAST (ItemHolder::UseObject(item, 1, 1), retail's Cast: the spell goes at the selected object and the caster stays wielded) (#3209). v145: the appraisal carries the creature's level (AcUiAppraisal.creature_level, appended after creature_self with AC_APPRAISAL_HAS_LEVEL; 208 -> 212 inside the 2112-byte UI-event union, so the stride is unchanged): PropertyInt::Level from the AppraisalProfile, which retail's examine panel frames for a creature and a player alike (BasicCreatureExamineUI.m_levelValueText). v144: the secure trade session (AcTradeExtension trade, appended after retail_camera; every v143 offset unchanged): retail's ClientTradeSystem published each frame (open, the partner and their name, who opened it, both acceptance flags, both item lists as inventory nodes) and UE's request (open with a player, add an item, accept, take back the acceptance, clear both lists, close) applied through ClientTradeSystem's own calls, so the server stays the authority (#3019). v143: the retail camera override follows the cinematic camera indoors: while the player is in an EnvCell the bridge resolves the pose's cell each frame with the client's CPhysicsObj::AdjustPosition from the player's cell (the request still carries the outdoor landcell under the point), shows the pose there and sets SmartBox.viewer_cell to it, where a v142 bridge refused with REFUSED_INDOOR (no layout change; #2892 P3). v142: the retail camera override (AcRetailCameraOverride retail_camera, appended after barber; every v141 offset unchanged): UE publishes its cinematic camera's pose in AC terms (an outdoor landcell, landblock-local origin, frame quaternion, vertical FOV) every tick it wants the hidden client to frame the same picture, and the bridge swaps that pose into SmartBox::set_viewer's per-frame calls and sets SmartBox.m_fGameFOV to match, so Original View revealed mid-shot shows the same view; it lets go when ENABLED clears, 500 ms after the request stops changing, or on eject, and the client's chase camera eases back (#2892 P3). v141: SPLIT_FROM_WORLD takes the whole stack too: a quantity equal to the source's live count puts the stack into the named pack (ACCWeenieObject::UIAttemptPutInContainer), as retail's ItemHolder::AttemptToPlaceInContainer does when the split quantity is not below the dragged stack's count, and the request succeeds once the source has left the ground or the container and the owned stack total of its class has grown by all of it; a v140 bridge refused it (no layout change; #2942). v140: an inventory node's former _reserved[0] is clothing_priority, the item's PublicWeenieDesc._priority (ACCWeenieObject +0xBC: the coverage layers a piece of armour or clothing takes), valid with AC_INVENTORY_META_CLOTHING_PRIORITY (1 << 11), so a reader refuses armour or clothing on the doll as retail's CPlayerSystem::AutoWearIsLegal does (a layer the worn set already takes) and ranks the outermost worn item as gmPaperDollUI::GetUpperInvObj does (no layout change; #2914). v139: the barber (AcBarberExtension barber, appended after server_dialogs; every v138 offset unchanged): while retail's barber page is open the creation catalog and state publish it (AC_PREWORLD_CREATION_CATALOG_BARBER, AC_PREWORLD_CREATION_STATE_BARBER: its option lists, the appearance choices in the echo and the page's preview figure), and the new block carries the session (open, generation, heritage and gender, the body options offered and on) and UE's edits (choose, shade, body option, Apply, Cancel), applied through retail's own barber calls so Apply's FinishBarber stays retail's (#2903). v138: the server's dialogs (AcServerDialogTransport server_dialogs, appended after client_display; every v137 offset unchanged): its OK popups (Communication_PopUpString, the welcome and tutorial lines) and its yes/no questions (Character_ConfirmationRequest type 7, a barber's offer) in a four-entry ring, and UE's Yes or No back through the client's own ConfirmationResponse, so a player who never sees the hidden client can read and answer them (#2902). v137: the action mailbox forces a retail weather day group (AC_ACTION_OP_SET_WEATHER_DAY_GROUP + AC_ACTION_FLAG_WEATHER_RESTORE; the mailbox's former _reserved[0] is weather_day_group): the bridge pins SkyDesc.present_day_group, which retail recomputes every frame, until restore or eject, so the client's own storm sky and its scripts run for a live check (no layout change; #2871). v136: UE asks for the hidden client's display size (AcClientDisplayRequest client_display, appended after item_cooldowns; every v135 offset unchanged): UE's viewport in physical pixels, from which the bridge forces an in-world client resolution of the same aspect within the frame transports (Device::ForceDisplayResolution), so Original View and the Decal overlay fill the screen instead of letterboxing the player's retail resolution (#2836). v135: item cooldowns on every item tile (#2679): an inventory node's former _reserved[0] is cooldown_id, the item's shared cooldown group (PublicWeenieDesc._cooldown_id, ACCWeenieObject +0x134), valid with AC_INVENTORY_META_COOLDOWN (1 << 10), and the player's active item cooldowns (AcItemCooldowns item_cooldowns, appended after script_type_events; every v134 offset unchanged): up to 32 x {cooldown_id, duration, remaining} from the enchantment registry's cooldown list (enchant id 0x18000 | cooldown_id), so a reader shows one cooldown on every tile of the group, as retail's UIElement_UIItem::UpdateCooldownDisplay does. v134: the play-script-type ring (AcScriptTypeEvents script_type_events, appended after nameplates[2]; every v133 offset unchanged): 128 x {object_id, PScriptType, speed, client_ms} from SmartBox::HandlePlayScriptType (the v129 detour) after the client handled each GameMessageScript, a QUEUED return (the object not yet known; its replay comes later) skipped, so a reader can see a landed spell's TargetEffect on any creature and its level from the speed (estimated effects, #2345 S2). v133: AC_SPELL_FAVORITE_OP_PLACE_IN_TAB (5) on the v112 favorite request places a spell on ANY tab at an explicit position without opening it (SpellCastSubMenu::AddFavorite on that tab), and the request's first reserved word is source_tab_plus_one: when nonzero the bridge first removes the spell from that source tab in the same EndScene, refusing before the remove when the target cannot take it, so a move between Split spell-bar windows is one request (every offset unchanged; #2590). v132: item shortcut slot 0 is retail's first shortcut (key 1), an ordinary slot that publishes an ITEM (or UNSUPPORTED_SPELL) and takes edits like slots 1-17, not the inventory alias v52 assumed; a v131 reader rejects an ITEM in slot 0 (no layout change; #2585). v131: Vivid Targeting Indicator (player option 14) joins the writable player-option allowlist, so the snapshot's supported_lo gains bit 14 and a v130 reader would reject it; the allowlist is now one definition (AC_PLAYER_OPTION_SUPPORTED_LO/HI) both sides use (no layout change; #2398). v130: a Social operation the server refused with a WeenieError (a recruit or a swear: the target ignores fellowship requests, the fellowship is full, they declined, ...) ends at once REJECTED with AC_SOCIAL_ERROR_SERVER_REFUSED and the code in AcSocialOperationResult.server_error (was _reserved[0]; every offset unchanged; #2455). v129: your spell hit's combat record carries the damage type its verb names (ACE words the line from the spell's type: "You scorch X" fire, "X freezes you" cold) and, with the killer's line, the creature it landed on (other_iid), from the spell projectile whose Explode script follows the line (SmartBox::HandlePlayScriptType), so an area spell's numbers ride each creature it hit (no layout change; #2409); v128: the nameplate roster (AcNameplateFrame nameplates[2], appended to AcBridgeShared and paired to the world buffer by frame_index like the attachment frames; every v127 offset unchanged): up to 64 radar-showable creatures nearest the player within 150 m with name, distance and the client's own relation (ClientCombatSystem::ObjectIsAttackable, the PublicWeenieDesc player bit), for floating nameplates beyond the radar's 75 m (#2340); v127: the magic snapshot's former reserved word is observed_client_ms, the client clock (Timer::cur_time, the clock AcLighting.game_time publishes every frame) its remaining_seconds were computed at, flagged by AC_MAGIC_OBSERVED_TIME_VALID, so a reader that starts after the snapshot was built counts down from the observation rather than from its own read (no layout change; #2370); v126: AC_UI_EVENT_VITAL_CHANGE (5) with AcUiVitalChange in the UI-event union (48 bytes; stride unchanged): heals, restores and periodic ticks ACE sends only as text, parsed at TextboxString (#2341 S3), and a magic drain record says which vital it came out of (AC_UI_COMBAT_STAMINA / AC_UI_COMBAT_MANA; #2376); v125: each AcMagicSpell carries retail's scarab level (scarab_level, SpellFormula::GetPowerLevelOfPowerComponent, 1-10, 0 unknown), which keys the spell icon's level bubble; AcMagicSpell 300 -> 304, so every channel after the magic snapshot moves (#2334); v124: an emote line (chat type 0x0C) publishes its actor as its system-text speaker: the leading name, with the id retail's emote handler (HearEmote) was handed (no layout change; #2330); v123: SPLIT_FROM_WORLD also takes part of a stack inside the open external container (a chest or a corpse) into an owned pack (no layout change; #2300); v122: take part of a ground stack into an owned pack (AC_INVENTORY_ACTION_SPLIT_FROM_WORLD on the inventory mailbox, and the world-name ack's two reserved words carry the weenie's stack and max stack; no layout change; #2290); v121: six creature attributes appended to AcUiAppraisal (184 -> 208; UI-event stride unchanged; #2212); v120: a room line's speaker_iid is the real sender id (OnSendToRoom's word 5) when retail's link carries 0, so a reader may select it (no layout change; #2261); v119: a spell dropped on another tab's number appends to that tab (AC_SPELL_FAVORITE_OP_APPEND_TO_TAB + AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB on the v112 favorite request/ack; no layout change; #2196); v118: a room line's speaker on its system-text record (AC_UI_SYSTEM_TEXT_SPEAKER + AcUiSystemText speaker fields, 2056 -> 2104 inside the 2112-byte union; AcUiEvent stays 2120; #2226); v117: paired item-examine tail (#2002); v116: spell-tab selection (AC_SPELL_FAVORITE_OP_SELECT_TAB on the v112 favorite request/ack; no layout change; #2227); v115: the world-tooltip name query (AcWorldNameRequest + AcWorldNameAck appended; #2199); v114: a resisted spell's combat record carries retail's line (AC_UI_COMBAT_EVASION | AC_UI_COMBAT_TEXT; no layout change; #2174); v113: housing management boots a player or everyone from the property (AC_HOUSING_ACTION_BOOT_PLAYER/BOOT_ALL, management schema 4; no layout change; #2115); v112: native spell-favorite editing (AcSpellFavoriteRequest + AcSpellFavoriteAck appended; #2191); v111: the marker profile carries retail's owner name (AcHousingProfileSnapshot.owner_name, 2400 -> 2464; #2086); v110: the typed chat command widens to 2048 bytes (AcInput.chat_command and the action mailbox; AcInput 360 -> 2152, mailbox 584 -> 2376) and the combat record carries the hit's attack-condition bits (AcUiCombat.attack_conditions); v109: the UI-ring chat, system and combat text fields widen to 2048 bytes (AcUiEvent 192 -> 2120) and combat types 0x06/0x15/0x16 publish as system text outside the hooked combat handlers; v108: the chat channels, rooms, emotes, help, appraisal, spell words and sent-tell echo as system-text records (no layout change); v107: more of retail's examine lines on the item-detail record + each character stat's helpful/harmful split; v106: the target-mode hover question and its answer in the inventory mailbox/results reserved words; v105: the game's own system text on the UI ring + a screen-text flag and the inventory refusal code on an operation result; v104: item units on the inventory node + the server's refusal code on an operation result; v103: client day fraction in AcSky */
#define AC_BRIDGE_MAGIC            0x42434131u /* 'AC1B' */

// Win32 named-object names (shared across processes).
//
// The shared section lives in the Global\ namespace so it is visible across
// logon sessions (the host-context MCP server runs in a different session than
// the injected client). The bridge creates it Global\ when it can; if the client
// runs under a stripped token without SeCreateGlobalPrivilege, CreateFileMapping
// for Global\ fails and the bridge falls back to the Local\ name. Readers must
// therefore try AC_BRIDGE_SHMEM_NAME (Global) first, then AC_BRIDGE_SHMEM_NAME_LOCAL.
//
// The name is VERSION-NAMESPACED (".v<N>"): a protocol bump changes the section name, so a v(N)
// bridge never reuses a stale v(N-1) section left mapped by an old reader (which would otherwise
// wedge -- a smaller old section fails the larger new-version view, or a v-mismatch corrupts the
// read). A version mismatch now simply means "section not found" (clean) instead of a crash/wedge.
#define AC_STRINGIFY2(x) #x
#define AC_STRINGIFY(x) AC_STRINGIFY2(x)
#define AC_BRIDGE_SHMEM_NAME        ("Global\\AC1Bridge.State.v" AC_STRINGIFY(AC_BRIDGE_PROTOCOL_VERSION))
#define AC_BRIDGE_SHMEM_NAME_LOCAL  ("Local\\AC1Bridge.State.v" AC_STRINGIFY(AC_BRIDGE_PROTOCOL_VERSION))
// Test-only section published by the synthetic harness (tools/harness/synthetic_shmem.py
// derives the same name from the mirrored protocol version). Editor builds accept it
// through AC_BRIDGE_TEST_SECTION; the production bridge never creates or opens it.
#define AC_BRIDGE_SHMEM_NAME_HARNESS ("Local\\AC1Bridge.Harness.v" AC_STRINGIFY(AC_BRIDGE_PROTOCOL_VERSION))
// Input writers coordinate through this named mutex. UE takes it around each
// AcInput publication; an exclusive harness writer holds it for its entire run.
// The namespace must match the shared section that the writer actually opened.
#define AC_BRIDGE_MUTEX_NAME        "Global\\AC1Bridge.InputMutex"
#define AC_BRIDGE_MUTEX_NAME_LOCAL  "Local\\AC1Bridge.InputMutex"

// ADR 0022 uses an independently versioned, bounded pixel section. The main
// mapping carries only its small request/descriptor channel; full frames never
// inflate AcBridgeShared. Both namespaces follow the state-section fallback.
#define AC_LEGACY_FRAME_PROTOCOL_VERSION 1
#define AC_LEGACY_FRAME_MAGIC 0x31464C41u /* 'ALF1' */
#define AC_LEGACY_FRAME_SHMEM_NAME \
    ("Global\\AC1Bridge.LegacyFrame.v" AC_STRINGIFY(AC_LEGACY_FRAME_PROTOCOL_VERSION))
#define AC_LEGACY_FRAME_SHMEM_NAME_LOCAL \
    ("Local\\AC1Bridge.LegacyFrame.v" AC_STRINGIFY(AC_LEGACY_FRAME_PROTOCOL_VERSION))
#define AC_LEGACY_FRAME_SHMEM_NAME_HARNESS \
    ("Local\\AC1Bridge.LegacyFrameHarness.v" AC_STRINGIFY(AC_LEGACY_FRAME_PROTOCOL_VERSION))

// Several clients on one machine (#4238). Each client's bridge owns one INSTANCE, 0 to
// AC_BRIDGE_MAX_INSTANCES - 1. Instance 0 uses the names above unchanged, so one client, the
// dev stack and every reader that knows only those names behave exactly as before; instance
// n > 0 appends ".i<n>" to the state section, the input mutex and the legacy-frame section
// (AcBridge_InstanceName). MattekarHost claims an instance before it starts the client and
// passes it in AC_BRIDGE_INSTANCE_ENV, which the client and the UE game inherit; a bridge with
// no such variable claims the first free one itself (bridge/src/bridge_instance.h). The
// struct layout is the same for every instance.
#define AC_BRIDGE_INSTANCE_ENV "AC_BRIDGE_INSTANCE"
#define AC_BRIDGE_MAX_INSTANCES 16u

// `base` for instance 0, else `base` + ".i<instance>", NUL-terminated in `out`. Returns 0 (and
// writes an empty string when there is room) when `out` is too small or `instance` is out of range.
static inline int AcBridge_InstanceName(char* out, size_t capacity, const char* base,
                                        unsigned instance) {
    if (!out || capacity == 0u) return 0;
    out[0] = '\0';
    if (!base || instance >= AC_BRIDGE_MAX_INSTANCES) return 0;
    const size_t length = strlen(base);
    char suffix[8] = {0};
    size_t suffixLength = 0u;
    if (instance > 0u) {
        suffix[suffixLength++] = '.';
        suffix[suffixLength++] = 'i';
        if (instance >= 10u) suffix[suffixLength++] = (char)('0' + instance / 10u);
        suffix[suffixLength++] = (char)('0' + instance % 10u);
    }
    if (length + suffixLength + 1u > capacity) return 0;
    memcpy(out, base, length);
    memcpy(out + length, suffix, suffixLength);
    out[length + suffixLength] = '\0';
    return 1;
}

// Parses an AC_BRIDGE_INSTANCE_ENV value: a decimal instance below AC_BRIDGE_MAX_INSTANCES with
// no sign, space or leading zero (other than "0" itself). Returns 0 for anything else.
static inline int AcBridge_ParseInstance(const char* text, unsigned* outInstance) {
    if (!text || !outInstance || text[0] < '0' || text[0] > '9') return 0;
    if (text[0] == '0' && text[1] != '\0') return 0;
    unsigned value = 0u;
    for (const char* cursor = text; *cursor; ++cursor) {
        if (*cursor < '0' || *cursor > '9') return 0;
        value = value * 10u + (unsigned)(*cursor - '0');
        if (value >= AC_BRIDGE_MAX_INSTANCES) return 0;
    }
    *outInstance = value;
    return 1;
}

#define AC_LEGACY_FRAME_MAX_W 1920u
#define AC_LEGACY_FRAME_MAX_H 1080u
#define AC_LEGACY_FRAME_MAX_BYTES (AC_LEGACY_FRAME_MAX_W * AC_LEGACY_FRAME_MAX_H * 4u)
#define AC_LEGACY_FRAME_SLOT_COUNT 3u
#define AC_LEGACY_FRAME_PREWARM_READS 15u

// Fixed capacity. Sized for a busy landblock view (city / event spawn). If a
// frame would exceed this, the writer sets AC_FRAME_TRUNCATED and MUST still
// include the local player object (see AcFrameHeader.flags).
#define AC_BRIDGE_MAX_OBJECTS 8192u

// Fixed capacity for per-object texture-map overrides (see AcTextureOverride).
// Most objects have zero; customized props/NPCs (shop signs, dyed clothing) have
// a few each. If a frame would exceed this, the writer sets
// AC_FRAME_OVERRIDES_TRUNCATED -- the base model still renders, just un-retextured.
#define AC_BRIDGE_MAX_OVERRIDES 8192u

// Fixed capacity for per-object part (mesh) swaps (see AcPartSwap). Most objects
// have zero; each clothed humanoid carries ~17 (chargen body variants + armor).
// If a frame would exceed this, the writer sets AC_FRAME_PART_SWAPS_TRUNCATED --
// affected characters render with default body parts instead of armor.
#define AC_BRIDGE_MAX_PART_SWAPS 8192u

// Fixed capacity for per-part palette-shift references and the distinct composed
// palettes they point at (see AcPalShift / AcPalette). Humanoids carry one shift
// shared across their ~17 skin parts, so counts stay small; MAX_PALETTES bounds the
// per-frame color copy the bridge performs.
#define AC_BRIDGE_MAX_PAL_SHIFTS 2048u
// v64: raised 64->256. A populated town composes ~one distinct palette per character
// (Holtburg: ~118 composed objects); at 64 the table overflowed and every object past
// the cap lost its pal_shifts, rendering uncolored (e.g. the Royal Guard silver). 256
// gives ~2x headroom. Cost: +192*8200B per frame buffer (~1.5MB x2). Producer scratch
// (g_palScratch/g_palPtrs) and both readers size off this constant.
#define AC_BRIDGE_MAX_PALETTES   256u
#define AC_PALETTE_MAX_COLORS    2048u

// Native radar semantic mirror (ADR 0013 R1). The client-owned list normally
// contains dozens of entries; 512 leaves substantial headroom for event spawns.
// The writer publishes only contacts inside retail's strict visual-range test
// and reports the full client-list count separately for diagnostics.
#define AC_BRIDGE_MAX_RADAR_CONTACTS 512u
#define AC_RADAR_NAME_MAX            64u

// Client-authored action-bar snapshot (ADR 0013 A1). The retail spell lists are
// scrollable and have no recovered hard maximum; 256 is a transport capacity,
// never a game rule. Source/copy counts plus AC_ACTION_BAR_TRUNCATED make loss
// explicit. Entries are grouped by tab in client-authored list order.
#define AC_ACTION_BAR_TAB_COUNT        8u
#define AC_ACTION_BAR_MAX_SPELLS     256u
#define AC_ACTION_BAR_SPELL_NAME_MAX  64u
#define AC_ACTION_BAR_SPELL_DESC_MAX 192u

// Fixed capacity for the captured Decal/Virindi 2D overlay (ADR 0008 B1). The bridge
// redirects Decal's overlay pass onto a transparent render target, reads it back here
// each frame, and UE composites it (scaled) over its own render. Sized for a client run
// at up to 1920x1080 -- the client resolution is a launch knob (ADR 0008 scaling); a
// capture larger than this is clamped/skipped writer-side. A8R8G8B8 (BGRA), 4 bytes/px.
#define AC_OVERLAY_MAX_W     1920u
#define AC_OVERLAY_MAX_H     1080u
#define AC_OVERLAY_MAX_BYTES (AC_OVERLAY_MAX_W * AC_OVERLAY_MAX_H * 4u)

// Fixed capacity for D3DService world-anchored markers (ADR 0008 B2). Plugins (radar/nav)
// mark objects/coords with arrows/shapes/icons/text; the bridge intercepts the D3DService COM
// API and publishes the live set here. Sized for a busy radar (dozens of on-screen enemies).
#define AC_BRIDGE_MAX_MARKERS 256u
#define AC_MARKER_TEXT_MAX    64u   // per-marker text (2D/3D text markers), UTF-8, NUL-truncated

// 3D vector in AC world space (right-handed, Z up). Units are AC meters.
typedef struct AcVec3 {
    float x, y, z;
} AcVec3;

// Orientation quaternion (w, x, y, z), normalized.
typedef struct AcQuat {
    float w, x, y, z;
} AcQuat;

// Per-object flags (bitfield).
enum AcObjectFlags {
    AC_OBJ_NONE        = 0,
    AC_OBJ_IS_PLAYER   = 1u << 0, // the local player object
    AC_OBJ_IS_CREATURE = 1u << 1,
    AC_OBJ_IS_ITEM     = 1u << 2, // (set from v170) the weenie has an ITEM_TYPE, is not a creature, is
                                  // neither BF_STUCK nor BF_CORPSE, and is none of door, portal, lifestone,
                                  // switch, house hook or the player: what could be picked up (an arrow in
                                  // flight too: see IS_MISSILE).
                                  // Never SOLID (ac_solid_fixture.h AcIsItem)
    AC_OBJ_IS_DOOR     = 1u << 3, // weenie ObjectDescriptionFlag DOOR (0x1000) -- the same bit
                                  // the client's InqCollisionProfile feeds SetDoor (object_walk.cpp)
    AC_OBJ_VISIBLE     = 1u << 4, // currently in a loaded/visible cell
    AC_OBJ_SOLID       = 1u << 5, // static world fixture the camera should collide with: walls,
                                  // Lifestones, scenery. Set when the CPhysicsObj is NOT a mover
                                  // (no EDGE_SLIDE_PS) and not ETHEREAL -- so creatures, NPCs and
                                  // the player (all movers) are excluded even if placed statically.
                                  // Never a missile (v169, AC_OBJ_IS_MISSILE): a spell's projectile or
                                  // an arrow has no EDGE_SLIDE and is not ethereal in flight, and the
                                  // camera must not meet it as a wall (#4742).
    AC_OBJ_NODRAW      = 1u << 6, // the client is NOT drawing this object: PhysicsState NODRAW_PS
                                  // (0x20) or HIDDEN_PS (0x4000) is set, OR (v92) every live
                                  // CPhysicsPart is parked at draw_state NODRAW_DS by an animation
                                  // hook. A war-spell projectile (Frost Bolt) gets NODRAW on
                                  // collision and lingers in the object table ~1s until the server
                                  // delete (live-verified 2026-07-07, ac_projectile_probe.py); a used
                                  // monument door keeps its object state and fades its only part
                                  // to NODRAW_DS (live-verified 2026-09-15, issue #1416). Readers
                                  // must hide EVERY mirrored actor kind -- static-mesh fixtures
                                  // included -- while this bit is set, and re-show on clear.
      AC_OBJ_LIGHTS_ACTIVE = 1u << 7, // CPartArray.lights is non-null: the setup's authored light list
                                     // is registered in the client cell. SetLightHook toggles this
                                     // list at runtime, so readers must not infer state from setup_id.
    AC_OBJ_STATIC_PLACEMENT = 1u << 8, // authoritative client physics classification: a placed
                                      // non-EDGE_SLIDE, non-door, non-creature, non-player object whose complete transform
                                      // has remained bit-stable for the writer's settling window.
                                      // Unlike SOLID this includes ethereal fixtures such as portals.
                                      // Readers may keep static-mesh primitives Static for shadow caching.
    AC_OBJ_HOUSE_HOOK = 1u << 9,       // decoded supported-client IsHook field predicate
    AC_OBJ_HOUSE_HOOK_EMPTY = 1u << 10,// hook physics is ETHEREAL; only empty hooks obey the
                                      // house hook-visibility setting
    AC_OBJ_HOUSE_HOOK_OWNED = 1u << 11,// hook PublicWeenieDesc house owner is the local player
    AC_OBJ_IS_PORTAL   = 1u << 12, // (v168) weenie ITEM_TYPE has TYPE_PORTAL (0x10000)
    AC_OBJ_IS_LIFESTONE = 1u << 13,// (v168) weenie PublicWeenieDesc bitfield has BF_LIFESTONE (0x4000)
    AC_OBJ_IS_SWITCH   = 1u << 14, // (v168) a lever, button or the like, by rule (the client has no flag for
                                   // one): BF_STUCK, USEABLE_REMOTE in the low word of _useability, and none of
                                   // door, portal, lifestone, creature, container (ITEM_TYPE 0x200), BF_BOOK or a house hook
    AC_OBJ_IS_MISSILE  = 1u << 15, // (v169) the CPhysicsObj state has MISSILE_PS (0x40): in flight, or spent and
                                   // not yet removed. A spell's projectile, an arrow, a thrown weapon. Never
                                   // SOLID, and never something lying loose to pick up.
    AC_OBJ_IS_VENDOR   = 1u << 16, // (v171) weenie PublicWeenieDesc bitfield has BF_VENDOR (0x200): someone who
                                    // trades (the world map's seen vendors). Set beside the other kind bits.
    AC_OBJ_WORLD_PICK_REJECTED = 1u << 17 // (v196) no weenie, or its PublicWeenieDesc UI-hidden bit is set.
                                         // Reject the winning world pick after scoring; it can still draw.
  };

// Per-frame flags (AcFrameHeader.flags).
enum AcFrameFlags {
    AC_FRAME_NONE                = 0,
    AC_FRAME_TRUNCATED           = 1u << 0, // object_count was clamped to MAX_OBJECTS
    AC_FRAME_IN_WORLD            = 1u << 1, // a character is logged in / in the world
    AC_FRAME_OVERRIDES_TRUNCATED = 1u << 2, // override_count was clamped to MAX_OVERRIDES
    AC_FRAME_PART_SWAPS_TRUNCATED = 1u << 3, // part_swap_count was clamped to MAX_PART_SWAPS
    AC_FRAME_PALETTES_TRUNCATED   = 1u << 4, // pal_shift/palette counts were clamped
    AC_FRAME_STANDARD_OBJECT_TEXTURES = 1u << 5, // retail selects the second ImgTex image when available
};

// Flags for AcObject.playback_flags. This channel describes the animation node the
// client's CSequence is ACTUALLY evaluating. It is deliberately separate from
// anim_state, which remains semantic CMotionInterp intent for input/UI diagnostics.
enum AcPlaybackFlags {
    AC_PLAYBACK_VALID  = 1u << 0, // playback_anim_id/frame/range passed writer validation
    AC_PLAYBACK_CYCLIC = 1u << 1, // current node is CSequence.first_cyclic_anim
};

// Material identity validity. MaterialType is item-level gameplay metadata, not a
// render-slot classification. Readers may use it only when the corresponding
// valid bit is set; zero/unknown must fall through to authored asset metadata.
enum AcMaterialFlags {
    AC_MATERIAL_NONE  = 0,
    AC_MATERIAL_VALID = 1u << 0,
};

// Source provenance for a composed part swap. SOURCE_VALID means source_item_id
// was uniquely attributed from the equipped-placement coverage contract.
enum AcPartSourceFlags {
    AC_PART_SOURCE_NONE           = 0,
    AC_PART_SOURCE_ITEM_VALID     = 1u << 0,
    AC_PART_SOURCE_MATERIAL_VALID = 1u << 1,
};

// One renderable world object, mirrored from CPhysicsObj / CWeenieObject.
// 31 x 4 bytes = 124 bytes, align 4 (identical on x86/x64).
typedef struct AcObject {
    uint32_t object_id;   // AC 32-bit GUID (key in CObjectMaint's LongHash)
    uint32_t flags;       // AcObjectFlags
    uint32_t setup_id;    // GfxObj / Setup data id into client_portal.dat (model)
    uint32_t cell_id;     // landblock+cell id (Position.objcell_id)
    AcVec3   origin;      // Position.frame.origin: relative to the cell's landblock (AC frames are; an EnvCell's
                          // own position is in the same space), not to the cell's own origin
    AcQuat   rotation;    // Position.frame quaternion
    AcVec3   velocity;    // for interpolation between frames (0 if unknown)
    uint32_t anim_state;  // current motion/animation id (0 if unknown)
    float    scale;       // object scale multiplier (1.0 default)
    float    anim_speed;  // interpreted motion forward speed = animation play-rate multiplier
                          // AND direction: ~1.0 walk, ~2.0 run, NEGATIVE = moving backward,
                          // 0 = idle/unknown. Diagnostic intent only; raw playback drives UE poses.
    uint32_t action_seq;  // Deprecated semantic replay counter. Writers publish zero; ABI slot retained.
    uint32_t placement_id; // the object's CURRENT placement frame id (Placement enum: 0=Default,
                           // 1/2=RightHand wield, 3=LeftHand, 101=Resting, 102+=hooks...), read
                           // from CSequence.placement_frame_id (CPartArray+0x8+0x40). The client
                           // poses a setup's parts with THIS placement frame relative to the
                           // object frame, so the reader must render the mesh variant baked for
                           // this id (ground loot rests (101); the same weapon wielded uses its
                           // wield frame). 0 when unread/absent.
    uint32_t aux_cmds;     // (v14) interpreted turn/sidestep commands, packed
                           // (sidestep_command & 0xFFFF) << 16 | (turn_command & 0xFFFF), from
                           // CMotionInterp.interpreted_state (+84 / +92; same struct the
                           // anim_state fields come from). The client normalizes left to the
                           // RIGHT command at negative speed (MotionInterp::adjust_motion), so
                           // these are expected to read SideStepRight (0xF) / TurnRight (0xD)
                           // when active. 0 when inactive/unread. Raw diagnostic channel: the
                           // reader keys clips off the SPEEDS below and only sanity-checks this.
    float    side_speed;   // (v14) interpreted_state.sidestep_speed (+88): play-rate factor +
                           // direction for the in-place SideStepRight cycle (negative = left).
                           // 0 = not strafing: the WRITER enforces this by zeroing the value
                           // while sidestep_command is inactive -- the client's raw speed field
                           // is a persistent magnitude that idles at 1.0 and keeps its last
                           // value after release (live-verified 2026-07-03). Only meaningful
                           // in-place; while moving forward the client treats turn/strafe as
                           // velocity-adding Modifiers with NO clip change
                           // (docs/cookless-animation-audit.md).
    float    turn_speed;   // (v14) interpreted_state.turn_speed (+96): same for the in-place
                           // TurnRight cycle (negative = turn left). 0 = not turning (same
                           // writer-side gate on turn_command as side_speed).
    uint32_t playback_anim_id; // (v39) raw Animation DID (0x03......) on CSequence.curr_anim.
                               // Unlike anim_state, this observes the exact rendered node after
                               // MotionTable links, substitutions, and client-only sequences.
    float    playback_frame;   // (v39) CSequence.frame_number in raw Animation frame units.
                               // Fractional progression is preserved for interpolation of original raw keys.
                               // Retail frame validation floors the cursor; presentation retains its fraction.
    float    playback_framerate; // (v39) AnimSequenceNode.framerate, frames/second. The frame cursor
                                  // above drives pose sampling; zero/nonzero distinguishes a held
                                  // activation endpoint from an actively moving On/Off transition.
    int32_t  playback_low_frame;  // (v39) node's inclusive authored low frame.
    int32_t  playback_high_frame; // (v39) node's inclusive authored high frame.
    uint32_t playback_seq;        // (v39) observed per-object node generation. Changes on observed
                                  // node replacement or a detected non-cyclic endpoint reset. Snapshot
                                  // gaps can hide same-allocation restarts; not an authoritative event count.
    uint32_t playback_flags;      // (v39) AcPlaybackFlags; zero means hold the last available pose.
    uint32_t item_material_type;  // (v48) whole-item MaterialType; never a per-slot inference
    uint32_t material_flags;      // (v48) AcMaterialFlags
    uint32_t weenie_class_id;     // (v96) client template identity; zero means unavailable
} AcObject;

// One per-object texture-map override, mirrored from the client's runtime
// CPhysicsPart::SetTextureMap(old_tex, new_tex) calls (driven by the server's
// ObjDesc). The client customizes a shared base model per-instance by swapping
// SurfaceTexture (0x05......) ids -- e.g. a generic shop-sign board becomes
// "Fispur's Foodstuffs", or a base tunic gets a dyed/clothing variant. The base
// setup_id stays the same; only the surface textures differ.
//
// The reader (UE) applies this by finding the material whose AC Surface's
// OrigTextureId == old_tex and rebinding it to the texture decoded from new_tex
// (SurfaceTexture -> Textures[0] -> Texture). object_id keys back to AcObject.
// 3 x 4 bytes = 12 bytes, align 4 (identical on x86/x64).
typedef struct AcTextureOverride {
    uint32_t object_id; // AcObject.object_id this override applies to
    uint32_t old_tex;   // base SurfaceTexture id being replaced (0x05......)
    uint32_t new_tex;   // SurfaceTexture id to use instead (0x05......)
} AcTextureOverride;

// One per-object body-part mesh swap, mirrored from the applied ObjDesc
// AnimPartChanges (equipped armor/clothing + chargen body variants). AC worn
// equipment is an in-place part swap on the shared humanoid rig: part slot
// `part_index` of the object's Setup is driven by GfxObj `gfx_did` instead of
// the Setup's default part (see docs/adr/0005-skeletal-armor-composition.md).
//
// The bridge emits one entry per part whose APPLIED GfxObj differs from the CSetup
// default, plus a provenance-only entry (gfx_did = the default) when a uniquely
// attributed equipped item affects a default-GfxObj slot. The applied GfxObj is the
// slot of the part's degrade array (CPhysicsObj.part_array -> parts[i]+32 gfxobj[])
// that owns the array's degrade table; it is compared with CSetup+60 parts[i]
// (bridge/src/part_identity.h; re/offsets/objdesc-character-customization.md).
// gfx_did is the GfxObj the client draws for that part at close range (its first
// degrade band reaching beyond 0, as datpipe's ClosestDrawnGfxObj bakes it), or the
// applied GfxObj when that band is empty (the null-part placeholder 0x010001EC).
// v162: never the slot of the client's current distance LOD, which published a
// part's own LOD mesh as a swap (#4601). The reader (UE) renders slot part_index
// with the mesh piece imported for gfx_did (leader-pose follower per ADR 0005).
// v48 appends conservative source-item provenance so texture/palette-only clothing
// retains MaterialType. Ambiguous coverage publishes flags=0 instead of guessing.
// 6 x 4 bytes = 24 bytes, align 4.
typedef struct AcPartSwap {
    uint32_t object_id;           // AcObject.object_id this swap applies to
    uint32_t part_index;          // body part slot index within the object's Setup
    uint32_t gfx_did;             // GfxObj id (0x01......) drawn for that slot at close range (v162)
    uint32_t source_item_id;      // uniquely attributed equipped item, else 0
    uint32_t source_material_type;// source item's whole-item MaterialType, else 0
    uint32_t source_flags;        // AcPartSourceFlags
} AcPartSwap;

// One per-part palette-shift reference: part slot `part_index` of `object_id` renders
// with the composed palette `palettes[palette_index]` instead of its dat base palette.
// Mirrors the applied ObjDesc SubPalettes (skin/hair/dye recolors): the client clones
// the base Palette per character and overwrites subranges (CPhysicsPart+216 shiftPal;
// re/offsets/objdesc-character-customization.md). Parts with NO entry use the base
// palette (knowable offline from the gfx's surfaces). 12 bytes.
typedef struct AcPalShift {
    uint32_t object_id;     // AcObject.object_id
    uint32_t part_index;    // body part slot index within the object's Setup
    uint32_t palette_index; // index into AcBridgeFrame.palettes[]
} AcPalShift;

// One distinct composed palette this frame (deduped by the client's shiftPal pointer):
// the full ARGB color list AFTER SubPalette application, read from Palette+64 (count
// at +56, base DID at +40 -- live-confirmed 2026-07-02). The reader uses it directly
// as the color LUT for palette-indexed textures. 8 + 4*2048 = 8200 bytes.
typedef struct AcPalette {
    uint32_t base_did;   // the base Palette DID (0x04......) this shift derives from
    uint32_t num_colors; // valid entries in colors[] (skin base ramp = 2048)
    uint32_t colors[AC_PALETTE_MAX_COLORS]; // ARGB (A high byte)
} AcPalette;

// Camera, read from SmartBox.viewer (the client's authoritative viewpoint). 40 bytes.
typedef struct AcCamera {
    AcVec3   origin;      // viewer.frame.origin -- relative to THIS camera's landblock (cell_id)
    AcQuat   rotation;    // viewer.frame quaternion (w,x,y,z); camera forward = local +Y, up = +Z
    float    fov_degrees; // vertical FOV
    uint32_t mode;        // 0 = no valid camera (pre-login / unread); 1 = valid
    uint32_t cell_id;     // viewer landblock+cell; origin is landblock-local to THIS, so the
                          // overhead camera (often a different landblock than the player) places
                          // correctly instead of popping across landblock boundaries.
} AcCamera;

// AcLighting.flags bits.
enum AcLightingFlags {
    AC_LIGHTING_NONE              = 0,
    AC_LIGHTING_STATE_VALID       = 1u << 0, // LightParms + Timer fields read and validated
    AC_LIGHTING_FOG_VALID         = 1u << 1, // fog_color/fog_range populated (future phase)
    AC_LIGHTING_AMBIENT_VALID     = 1u << 2, // SmartBox authored ambient fields read successfully
    AC_LIGHTING_RECOMPOSE_PENDING = 1u << 3, // LightParms.m_bSunlightValid == 0: renderer must recompose
};

// Live client world-lighting state, read every frame from the inline LightParms
// global (Render::world_lights, RVA 0x4682B0), Timer::cur_time (RVA 0x4379a8) and
// SmartBox game_ambient_* (+204/+208) -- layouts live-verified, see
// re/offsets/globals.md "World lighting globals". Drives the UE day/night rig.
// 48 bytes; game_time first so its 8-byte alignment is satisfied at offset 80.
typedef struct AcLighting {
    double   game_time;     // Timer::cur_time (client master clock, seconds)
    AcVec3   sun_direction; // LightParms.sunlight, AC world space; NOT unit length
                            // (the client scales it) -- readers must normalize
    uint32_t sun_color;     // LightParms.sunlight_color as ARGB (A=0xFF; floats
                            // clamped 0..1 and packed writer-side)
    uint32_t ambient_color; // LightParms.ambient_color as ARGB: the final flat world-ambient
                            // term already composed by acclient. Valid with STATE_VALID.
    uint32_t flags;         // AcLightingFlags
    float    ambient_level; // SmartBox.game_ambient_level (0..1)
    uint32_t fog_color;     // reserved: 0 until the fog phase (flags bit1)
    float    fog_range;     // reserved: 0 until the fog phase
    uint32_t ambient_source_color; // SmartBox.game_ambient_color ARGB before level/sun scaling;
                                   // valid with AC_LIGHTING_AMBIENT_VALID
} AcLighting;

// Per-buffer frame header. Laid out so frame_index (the only 8-byte field) sits
// at offset 16 -> naturally 8-aligned on both ABIs, and lighting.game_time lands
// at offset 80 (also 8-aligned). Total 128 bytes.
typedef struct AcFrameHeader {
    uint32_t seq;              // seqlock counter (odd = write in progress)
    uint32_t object_count;     // valid entries in objects[]
    uint32_t player_object_id; // id of the local player (0 if none)
    uint32_t flags;            // AcFrameFlags
    uint64_t frame_index;      // monotonically increasing client frame number
    AcCamera camera;           // 40 bytes (offset 24..63)
    uint32_t override_count;   // valid entries in overrides[] (offset 64)
    uint32_t part_swap_count;  // valid entries in part_swaps[] (offset 68; was _reserved pad)
    uint32_t pal_shift_count;  // valid entries in pal_shifts[] (offset 72)
    uint32_t palette_count;    // valid entries in palettes[] (offset 76)
    AcLighting lighting;       // 48 bytes (offset 80..127; game_time 8-aligned)
} AcFrameHeader;

// Retail radar frame flags.
enum AcRadarFlags {
    AC_RADAR_NONE                = 0,
    AC_RADAR_VALID               = 1u << 0, // client semantic source validated this frame
    AC_RADAR_TRUNCATED           = 1u << 1, // visible contacts exceeded MAX_RADAR_CONTACTS
    AC_RADAR_COORDINATES_VALID   = 1u << 2, // client InqPlayerCoords succeeded this frame
    AC_RADAR_COORDINATES_ENABLED = 1u << 3, // retail CoordinatesOnRadar player option
    AC_RADAR_BLANK_BLIPS         = 1u << 4, // Admin Environs radar blackout
};

enum AcRadarContactFlags {
    AC_RADAR_CONTACT_NONE     = 0,
    AC_RADAR_CONTACT_SELECTED = 1u << 0,
};

// Values are the retail RadarBlipShape enum. Semantic aliases are documented in
// re/offsets/radar.md; readers should render an unknown value as DEFAULT.
enum AcRadarBlipShape {
    AC_RADAR_SHAPE_UNDEF             = 0,
    AC_RADAR_SHAPE_CIRCLE            = 1,
    AC_RADAR_SHAPE_ALLEGIANCE        = 2,
    AC_RADAR_SHAPE_THREAT            = 3,
    AC_RADAR_SHAPE_DEFAULT           = 4,
    AC_RADAR_SHAPE_FELLOWSHIP_LEADER = 5,
    AC_RADAR_SHAPE_FELLOWSHIP        = 6,
    AC_RADAR_SHAPE_THREAT_ALLEGIANCE = 7,
};

// One strict-range-visible client radar contact. Color is the RGBA already
// resolved by gmRadarUI; relative is client player space in AC meters.
typedef struct AcRadarContact {
    uint32_t object_id;
    uint32_t shape;          // AcRadarBlipShape
    uint32_t radar_behavior; // raw PublicWeenieDesc RadarEnum (diagnostic)
    uint32_t flags;          // AcRadarContactFlags
    AcVec3   relative;
    float    color_rgba[4];
    char     name[AC_RADAR_NAME_MAX]; // display name, UTF-8, always NUL-terminated
} AcRadarContact;

// Double-buffered inside AcBridgeFrame, under the parent frame's seqlock.
typedef struct AcRadarFrame {
    uint32_t flags;            // AcRadarFlags
    uint32_t player_object_id;
    uint32_t contact_count;    // valid entries in contacts[] (strict-range visible)
    uint32_t source_count;     // full validated gmRadarUI list count before range filtering
    float    range;            // retail radius in AC meters: 75 outside, 25 inside
    float    heading_degrees;  // live CPhysicsObj heading, not cached UI compass state
    float    coordinate_east_west;   // client CPlayerSystem::InqPlayerCoords X
    float    coordinate_north_south; // client CPlayerSystem::InqPlayerCoords Y
    AcRadarContact contacts[AC_BRIDGE_MAX_RADAR_CONTACTS];
} AcRadarFrame;

// AcWeather.flags bits (ADR 0015). Weather validity is independent of lighting:
// an unknown client RegionDesc/SkyDesc layout must not invalidate day/night.
enum AcWeatherFlags {
    AC_WEATHER_NONE          = 0,
    AC_WEATHER_VALID         = 1u << 0, // selected profile and semantic payload validated
    AC_WEATHER_ENABLED       = 1u << 1, // client EnableWeather gate is on
    AC_WEATHER_STORM_CAPABLE = 1u << 2, // profile permits storms; active kind may be cloudy
};

// Stable semantic kinds emitted by the bridge. Local snow/dust/ash are sampled
// from terrain in UE and deliberately do not masquerade as global sky weather.
enum AcWeatherKind {
    AC_WEATHER_KIND_CLEAR  = 0,
    AC_WEATHER_KIND_CLOUDY = 1,
    AC_WEATHER_KIND_RAIN   = 2,
};

// Client-authored global weather state (ADR 0015, protocol v40). The selected
// SkyDesc present_day_group remains authoritative; fields after it are the
// generated weather_profiles.json semantics for that index. Retail art and sound
// DIDs never cross this per-frame channel. 48 bytes, align 4.
typedef struct AcWeather {
    uint32_t flags;              // AcWeatherFlags
    uint32_t day_group_index;    // selected SkyDesc day-group index
    uint32_t kind;               // AcWeatherKind
    uint32_t weather_epoch;      // increments when day group, gate, or active rain changes
    float    rain_intensity;     // normalized 0..1
    float    cloud_coverage;     // normalized 0..1
    float    wind_x;             // semantic profile-relative wind X
    float    wind_y;             // semantic profile-relative wind Y
    float    fog_near;           // authored representative distance, AC metres
    float    fog_far;            // authored representative distance, AC metres
    uint32_t fog_color;          // ARGB (A high byte)
    uint32_t _reserved;
} AcWeather;

// AcSky.flags bits (protocol v94, issue #1437). Sky validity is independent of
// weather and lighting: an unknown RegionDesc/GameSky layout fails closed to an
// empty (zero) snapshot, never an invalid day/night.
enum AcSkyFlags {
    AC_SKY_NONE  = 0,
    AC_SKY_VALID = 1u << 0, // the live GameSky celestial array was read and validated this frame
    AC_SKY_DAY_FRACTION_VALID = 1u << 1, // v103: day_fraction was read and is in [0, 1)
};

// One realized celestial body from the client's live GameSky array: the sun, a moon,
// the star layer, a sky-colour dome, or a scrolling cloud layer. The bridge publishes
// the DEFAULT-authored non-weather cast (properties bit 0x4 clear, no PhysicsScript)
// keyed by gfx_id; readers draw the bodies they know (the moons Rez'arel 0x01001F67 and
// Alb'arel 0x01001F6A, the star layer 0x010015EF) and ignore the rest. Field offsets are
// the live-verified CelestialPosition layout in re/offsets/weather.md. 16 bytes, align 4.
typedef struct AcCelestialBody {
    uint32_t gfx_id;       // GameSky CelestialPosition gfx_id (client +0x00); render key
    float    heading;      // heading-ish angle in degrees (client +0x08)
    float    arc_angle;    // sky-arc position in degrees (client +0x0C 'rotation'); the body's placement
    float    transparent;  // -1 opaque, [0,99) translucent, 100 hidden (client +0x1C)
} AcCelestialBody;

// The client realizes far more sky slots than there are distinct celestial bodies;
// every Dereth day group publishes at most six non-weather rows at once (by day the
// dome, stars, cloud layer and sun; at night the dome, stars, both moons and cloud
// layer). 8 covers that with headroom without bloating every frame.
#define AC_BRIDGE_MAX_CELESTIAL_BODIES 8u

// Client-authored celestial snapshot (protocol v94, issue #1437). Read from the
// same live GameSky array the weather rain gate samples, filtered to the
// non-weather celestial bodies, after GameSky::UseTime realizes the frame. The
// arc_angle advances every frame, so consumers animate off it directly; sky_epoch
// increments only when the visible set of gfx_ids changes (a body rises or sets),
// so a reader can spawn/retire disc actors cheaply. 144 bytes, align 4.
typedef struct AcSky {
    uint32_t flags;         // AcSkyFlags
    uint32_t body_count;    // populated entries in bodies[]
    uint32_t sky_epoch;     // increments when the visible gfx_id set changes (rise/set)
    float    day_fraction;  // v103 (was _reserved, same offset 12): GameTime.present_time_of_day,
                            // the [0, 1) day fraction GameSky::UseTime realizes the sky from;
                            // valid with AC_SKY_DAY_FRACTION_VALID, else 0 (issue #1832)
    AcCelestialBody bodies[AC_BRIDGE_MAX_CELESTIAL_BODIES];
} AcSky;

// v172: Original View background state, paired with the world snapshot.
typedef struct AcOriginalViewSky {
    uint64_t frame_index;
    uint32_t dome_gfx_id;        // realized dome, zero when unavailable or the sky pass uses fog
    uint32_t cloud_gfx_id;       // realized scrolling cloud, zero if unavailable
    float    cloud_u;            // mesh buffer's current transform in DAT UV axes
    float    cloud_v;
} AcOriginalViewSky;

// Particle presentation follows executed client operations, not requests to play
// a script. The census is paired with the world snapshot; owner row i describes
// objects[i]. An absent owner or incomplete census never proves retirement.
#define AC_BRIDGE_MAX_PARTICLE_EVENTS 512u
#define AC_BRIDGE_MAX_PARTICLE_EMITTERS 2048u

enum AcParticlePoseFlags {
    AC_PARTICLE_POSE_ROOT_VALID = 1u << 0,
    AC_PARTICLE_POSE_PART_VALID = 1u << 1,
    AC_PARTICLE_POSE_CELL_PRESENT = 1u << 2, // actual owner cell pointer, not a cached cell ID
    AC_PARTICLE_POSE_LAST_KNOWN = 1u << 3
};

typedef struct AcParticlePose {
    uint32_t flags;
    uint32_t object_id;
    uint32_t setup_id;
    uint32_t cell_id;
    AcVec3 origin;          // cell-local AC metres, not UE coordinates
    AcQuat rotation;
    float scale;
    AcVec3 part_origin;     // live parent part, BEFORE the raw hook frame
    AcQuat part_rotation;
} AcParticlePose;

enum AcParticleRenderPolicyFlags {
    AC_PARTICLE_RENDER_POLICY_VALID = 1u << 0,
    AC_PARTICLE_RENDER_FORCE_HIGHEST = 1u << 1
};

typedef struct AcParticleRenderPolicy {
    uint32_t flags;
    int32_t fixed_level;    // -1 = automatic; nonnegative clamps to last authored row
    float distance_offset_m;
    float effective_bias;
    float shared_distance_squared_m2;
} AcParticleRenderPolicy;

enum AcParticleEmitterStateFlags {
    AC_PARTICLE_EMITTER_VALID = 1u << 0,
    AC_PARTICLE_EMITTER_STOPPED = 1u << 1,
    AC_PARTICLE_EMITTER_PERSISTENT = 1u << 2, // both authored limits zero, even after Stop
    AC_PARTICLE_EMITTER_DEGRADED_OUT = 1u << 3, // last applied native update decision
    AC_PARTICLE_EMITTER_ELIGIBILITY_VALID = 1u << 4,
    AC_PARTICLE_EMITTER_ELIGIBLE = 1u << 5 // current child eligibility, NOT last applied
};

typedef struct AcParticleEmitterState {
    uint32_t owner_serial;
    uint32_t instance_serial; // changes on successful replacement, even if the ID/pointer repeats
    uint32_t emitter_id;
    uint32_t info_id;
    uint32_t part_index;      // 0xFFFFFFFF selects owner root
    uint32_t flags;
    int32_t admitted_count;   // retail counter includes hidden geometry-less admissions
    int32_t total_emitted;
    uint32_t occupied_count; // actual non-null native part slots, not admitted_count
    uint32_t max_particles;
    double creation_time;    // Timer::cur_time seconds
    double last_update_time; // physics current-time seconds
    double last_emit_time;   // physics current-time seconds
    AcVec3 last_emit_origin;
    float max_emit_distance_m;
    AcQuat hook_rotation;
    AcVec3 hook_origin;
    AcParticlePose pose;
} AcParticleEmitterState;

enum AcParticleOwnerStateFlags {
    AC_PARTICLE_OWNER_CENSUS_COMPLETE = 1u << 0,
    AC_PARTICLE_OWNER_CENSUS_FAULT = 1u << 1,
    AC_PARTICLE_OWNER_CENSUS_TRUNCATED = 1u << 2
};

typedef struct AcParticleOwnerState {
    uint32_t object_id;       // must match the AcObject at the same snapshot index
    uint32_t owner_serial;    // nonzero incarnation, scoped by particle-frame epoch
    uint32_t first_emitter;
    uint32_t emitter_count;
    uint32_t flags;
} AcParticleOwnerState;

enum AcParticleFrameFlags {
    AC_PARTICLE_FRAME_READY = 1u << 0,
    AC_PARTICLE_FRAME_TRUNCATED = 1u << 1,
    AC_PARTICLE_FRAME_CLOCK_VALID = 1u << 2
};

typedef struct AcParticleFrame {
    uint32_t epoch;
    uint32_t flags;
    uint32_t event_sequence;  // exclusive completed-operation cutoff, paired with this census
    uint32_t emitter_count;
    double timer_time;
    double physics_time;
    AcParticleRenderPolicy render_policy;
    // Capture loss paired with this census, not a newer independently read ring.
    uint32_t dropped;
    uint32_t faults;
    uint32_t registry_overflow;
    uint32_t thread_mismatch;
    uint32_t _pad;
    AcParticleOwnerState owners[AC_BRIDGE_MAX_OBJECTS];
    AcParticleEmitterState emitters[AC_BRIDGE_MAX_PARTICLE_EMITTERS];
} AcParticleFrame;

enum AcParticleOperation {
    AC_PARTICLE_CREATE = 1,
    AC_PARTICLE_CREATE_BLOCKING = 2,
    AC_PARTICLE_STOP = 3,
    AC_PARTICLE_DESTROY = 4,
    AC_PARTICLE_MANAGER_RESET = 5,
    AC_PARTICLE_OWNER_RETIRE = 6
};

enum AcParticleEventFlags {
    AC_PARTICLE_EVENT_HOOK_VALID = 1u << 0,
    AC_PARTICLE_EVENT_CLOCK_VALID = 1u << 1
};

typedef struct AcParticleEvent {
    uint32_t sequence;        // zero-based, wraps; slot = sequence % ring capacity
    uint32_t operation;
    uint32_t owner_serial;
    uint32_t instance_serial;
    uint32_t emitter_id;      // requested ID; Create with zero requests native allocation
    uint32_t result;          // original return; successful Create returns allocated ID
    uint32_t info_id;
    uint32_t part_index;
    uint32_t flags;
    uint32_t script_id;       // v166, CREATE/CREATE_BLOCKING: the PhysicsScript (0x33) whose hook created it; 0 none/unknown
    double timer_time;
    double physics_time;
    AcQuat hook_rotation;
    AcVec3 hook_origin;
    AcParticlePose pose;      // copied at entry, before original code may destroy the owner
} AcParticleEvent;

enum AcParticleEventsFlags {
    AC_PARTICLE_EVENTS_READY = 1u << 0
};

typedef struct AcParticleEvents {
    uint32_t guard;           // single writer seqlock; odd = modifying header or slots
    uint32_t epoch;           // nonzero bridge incarnation; zero invalidates old contents
    uint32_t flags;
    uint32_t next_sequence;   // exclusive published sequence; reader consumes [cursor,next)
    uint32_t dropped;         // cumulative local capture loss; shared laps are reader-detected
    uint32_t faults;          // cumulative failed capture/identity reads
    uint32_t registry_overflow;
    uint32_t thread_mismatch;
    AcParticleEvent events[AC_BRIDGE_MAX_PARTICLE_EVENTS];
} AcParticleEvents;

// Native occupied-slot geometry, not a replay recipe. No cached viewer distance,
// degrade level/mode, or already-faced draw frame crosses this boundary.
#define AC_BRIDGE_MAX_PARTICLE_VISUALS 32768u
#define AC_BRIDGE_MAX_PARTICLE_SLOTS 4096u

enum AcParticleVisualStateFlags {
    AC_PARTICLE_VISUAL_NODRAW = 1u << 0 // native part draw_state bit 0
};

typedef struct AcParticleVisualState {
    uint32_t slot_index; // native slot, NOT a lifetime ID; do not interpolate reuse
    uint32_t flags;
    uint32_t cell_id;    // this part's Position cell, not the owner's current cell
    uint32_t base_gfx_id;
    AcVec3 origin;      // cell-local AC metres
    AcQuat rotation;    // unfaced simulation quaternion; UE applies facing once
    AcVec3 scale;
    float material_alpha; // native Diffuse.a; excludes surface/image alpha
    AcVec3 root_sort_center;
} AcParticleVisualState;

#define AC_ORIGINAL_VIEW_MAX_SKY_PARTICLES 64
typedef struct AcOriginalViewSkyParticle {
    AcParticleVisualState part;
    AcVec3 child_origin;
    uint32_t child_cell_id;
} AcOriginalViewSkyParticle;

typedef struct AcOriginalViewSkyParticleFrame {
    uint64_t frame_index;
    uint32_t count;
    uint32_t _reserved;
    AcOriginalViewSkyParticle parts[AC_ORIGINAL_VIEW_MAX_SKY_PARTICLES];
} AcOriginalViewSkyParticleFrame;

enum AcParticleVisualRangeFlags {
    AC_PARTICLE_VISUAL_RANGE_COMPLETE = 1u << 0,
    AC_PARTICLE_VISUAL_RANGE_FAULT = 1u << 1,
    AC_PARTICLE_VISUAL_RANGE_TRUNCATED = 1u << 2,
    AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT = 1u << 3
};

typedef struct AcParticleVisualRange {
    uint32_t first;
    uint32_t count;
    uint32_t flags;
    uint32_t child_cell_id;
    AcVec3 child_origin; // actual child cached Position, for UE shared-far distance
} AcParticleVisualRange;

enum AcParticleVisualFrameFlags {
    AC_PARTICLE_VISUAL_FRAME_READY = 1u << 0,
    AC_PARTICLE_VISUAL_FRAME_FAULT = 1u << 1,
    AC_PARTICLE_VISUAL_FRAME_TRUNCATED = 1u << 2
};

typedef struct AcParticleVisualFrame {
    uint32_t epoch;
    uint32_t flags;
    uint32_t event_sequence; // same exclusive cutoff as this frame's particles census
    uint32_t emitter_count;  // ranges[i] belongs to particles.emitters[i]
    uint32_t state_count;
    uint32_t _pad;
    AcParticleVisualRange ranges[AC_BRIDGE_MAX_PARTICLE_EMITTERS];
    AcParticleVisualState states[AC_BRIDGE_MAX_PARTICLE_VISUALS];
} AcParticleVisualFrame;

// Retail cell residency and IsInView result for uncaptured static particle owners.
// This is not per-particle distance or renderer occlusion. Complete absence means
// no native parent cell; a fault/truncation must not replace the last good census.
#define AC_BRIDGE_MAX_PARTICLE_CELLS 8192u
enum AcParticleCellFlags {
    AC_PARTICLE_CELL_ELIGIBLE = 1u << 0
};
typedef struct AcParticleCellState {
    uint32_t cell_id;
    uint32_t flags; // presence is implied by this row, eligibility is independent
} AcParticleCellState;
enum AcParticleCellFrameFlags {
    AC_PARTICLE_CELLS_READY = 1u << 0,
    AC_PARTICLE_CELLS_COMPLETE = 1u << 1,
    AC_PARTICLE_CELLS_FAULT = 1u << 2,
    AC_PARTICLE_CELLS_TRUNCATED = 1u << 3
};
typedef struct AcParticleCellFrame {
    uint32_t epoch;
    uint32_t flags;
    uint32_t count;
    uint32_t _pad;
    AcParticleCellState cells[AC_BRIDGE_MAX_PARTICLE_CELLS];
} AcParticleCellFrame;

// One double-buffer slot: header + object array + semantic side tables. The side
// tables are double-buffered alongside the objects so a reader always sees a
// consistent world/radar snapshot
// under the same seqlock.
typedef struct AcBridgeFrame {
    AcFrameHeader     header;
    AcObject          objects[AC_BRIDGE_MAX_OBJECTS];
    AcTextureOverride overrides[AC_BRIDGE_MAX_OVERRIDES];
    AcPartSwap        part_swaps[AC_BRIDGE_MAX_PART_SWAPS];
    AcPalShift        pal_shifts[AC_BRIDGE_MAX_PAL_SHIFTS];
    AcPalette         palettes[AC_BRIDGE_MAX_PALETTES];
    AcRadarFrame      radar;
    AcWeather         weather; // v40, appended so every v39 frame-field offset is unchanged
    AcParticleFrame   particles; // v85: paired identities, live census, clocks and world render policy
    AcParticleVisualFrame particle_visuals; // v86: current occupied slots, same seqlock/census
    AcParticleCellFrame particle_cells; // v87: native cell eligibility, same world seqlock
    AcSky             sky; // v94: client-authored celestial bodies (sun/moons, #1437), appended
} AcBridgeFrame;

// Modern input intent -- the reader->client channel (UE writes, bridge applies). The
// bridge translates this into the client's own movement API each frame
// (ACCmdInterp::SetMotion @ 0x58C140 on the 2015 build -- see re/offsets/client-functions.md),
// so it is keymap-independent and works while the client is backgrounded.
//
// SYNC: writers must hold AC_BRIDGE_MUTEX_NAME (or its Local counterpart) while
// publishing. `buttons` is a single 32-bit aligned word, so the bridge reads the
// held state atomically with no lock. `seq` is a heartbeat the active writer bumps
// on every write; the bridge treats input as stale (and releases all motion) if
// `seq` stops advancing, so a writer crash can't leave the character running.
enum AcInputButtons {
    AC_IN_NONE         = 0,
    AC_IN_FORWARD      = 1u << 0,
    AC_IN_BACKWARD     = 1u << 1,
    AC_IN_TURN_LEFT    = 1u << 2,
    AC_IN_TURN_RIGHT   = 1u << 3,
    AC_IN_STRAFE_LEFT  = 1u << 4,
    AC_IN_STRAFE_RIGHT = 1u << 5,
    AC_IN_RUN          = 1u << 6, // modifier: run instead of walk for forward/back
    AC_IN_JUMP         = 1u << 7,
    AC_IN_ATTACK       = 1u << 8, // held combat-bar height button (v21; retail semantics in
                                  // v35). Press calls SetRequestedAttackHeight in the client's
                                  // already-settled MELEE/MISSILE mode; release calls
                                  // EndAttackRequest(height, -1.0f), so the CLIENT chooses
                                  // max(live charge, desired slider) and owns repeat behavior.
    AC_IN_COMBAT_TOGGLE = 1u << 9, // edge (fires on press): toggle combat/peace stance
                                   // (ClientCombatSystem::ToggleCombatMode) -- draw/sheathe.
    AC_IN_SIT           = 1u << 10, // edge (toggles on press): sit down / stand up (v24). The
                                    // bridge edge-detects the press and calls the client's own
                                    // ACCmdInterp::SetMotion -- enter with the sit stance
                                    // (0x41000013), leave by issuing the Ready stance
                                    // (0x41000003), NEVER a sit-OFF (which does not stand).
                                    // Written as a held-state bit like the other action bits,
                                    // but the bridge treats it as an edge/toggle (acts on the
                                    // press). Any locomotion cancels the sit and the character
                                    // never auto-re-sits after moving (re/offsets/later-actions.md,
                                    // live-verified).
};

// Per-input flags (AcInput.flags).
enum AcInputFlags {
    AC_INPUT_FLAGS_NONE = 0,
    AC_INPUT_ENABLED    = 1u << 0, // UE is actively driving input; if clear the bridge
                                   // leaves the original client in control.
    AC_INPUT_MOUSELOOK  = 1u << 1, // WoW-style right-mouse look: UE owns the camera and
                                   // drives the character heading via desired_heading
                                   // (the bridge calls CPhysicsObj::set_heading). While
                                   // set, UE remaps A/D from turn to strafe.
};

// One-shot object-command verbs (AcInput.use_verb, v19). All ride the same
// use_object_iid/use_seq channel; the verb selects which client path fires.
enum AcUseVerb {
    AC_USE_VERB_USE     = 0, // select + use (retail LMB double-click): SetSelectedObject
                             // then ItemHolder::UseObject; iid must be nonzero
    AC_USE_VERB_SELECT  = 1, // select only (retail LMB single click): SetSelectedObject;
                             // iid 0 is VALID here and means deselect (click empty world)
    AC_USE_VERB_EXAMINE = 2, // select + identify (retail examine): SetSelectedObject then
                             // ClientUISystem::ExamineObject (appraise request to the
                             // server); iid must be nonzero
};

// Melee attack height (AcInput.attack_height, v21). Values match the client's own
// ATTACK_HEIGHT enum so the bridge passes them straight through to the combat system.
enum AcAttackHeight {
    AC_ATK_HEIGHT_UNDEF  = 0, // treated as MEDIUM by the bridge
    AC_ATK_HEIGHT_HIGH   = 1,
    AC_ATK_HEIGHT_MEDIUM = 2,
    AC_ATK_HEIGHT_LOW    = 3,
};

// Live-verified player-usable one-shot animation emotes (v25). These are KEY
// motion ids from the initialized emote table, not the internal mapped values.
// Holdable 0x43...... state commands and all unknown ids are deliberately absent.
enum AcAnimationEmote {
    AC_ANIMATION_EMOTE_CHEER = 0x1300004Cu,
    AC_ANIMATION_EMOTE_LAUGH = 0x13000080u,
    AC_ANIMATION_EMOTE_NOD   = 0x13000083u,
};

static inline int AcBridge_IsValidAnimationEmote(uint32_t motion) {
    return motion == AC_ANIMATION_EMOTE_NOD || motion == AC_ANIMATION_EMOTE_CHEER
        || motion == AC_ANIMATION_EMOTE_LAUGH;
}

// Typed chat command cap in bytes, incl the NUL (v110; was 256): one cap for AcInput.chat_command and
// the action mailbox, equal to the received-line cap (AC_UI_CHAT_TEXT_MAX). Retail's own entry has
// no limit; ACE relays any length (#2096).
#define AC_CHAT_COMMAND_MAX 2048u

// Reader -> client input snapshot. All fields are 4-byte aligned, so
// alignof == 4; x86 == x64). SIZE is deliberately a multiple of 8: AcBridgeShared is
// 8-aligned (AcLighting carries a double), so sizeof(AcBridgeShared) is rounded up to a
// multiple of 8 -- keeping AcInput a multiple of 8 keeps the flat member-size sum equal to
// that padded sizeof, so the AcBridgeShared static_assert stays exact without a pad fudge.
typedef struct AcInput {
    uint32_t seq;             // bumped on every UE write (liveness heartbeat)
    uint32_t flags;           // AcInputFlags
    uint32_t buttons;         // AcInputButtons held-state bitfield (read atomically)
    float    turn_rate;       // reserved: analog turn rate (rad/s); 0 => use TURN_* buttons
    float    desired_heading; // character heading in DEGREES (AC convention), applied via
                              // CPhysicsObj::set_heading when AC_INPUT_MOUSELOOK is set
    // One-shot object command (USE v18; SELECT/EXAMINE verbs v19). UE picks the target
    // (cursor ray vs its mirrored actors), writes the iid + verb, then bumps use_seq
    // (AcBridge_RequestObjectCommand). The bridge edge-detects use_seq and calls the
    // client's own path on the main thread (ACCWeenieObject::SetSelectedObject /
    // ItemHolder::UseObject / ClientUISystem::ExamineObject --
    // re/offsets/object-selection-use.md); the server does the rest (move-to, door
    // motion, appraisal response). use_seq is a counter, NOT a heartbeat: it advances
    // only when a new command is issued. The bridge latches the value seen at attach so
    // a stale pre-existing count never fires a phantom command. Rapid re-issues coalesce
    // to the newest verb+iid (each observed seq CHANGE fires once).
    uint32_t use_object_iid;  // target object id for the command
    uint32_t use_seq;         // one-shot command counter (edge-detected by the bridge)
    uint32_t use_verb;        // AcUseVerb (v19); 0 (USE) matches the v18 behavior
    // Held-state fields (read directly like `buttons`, not seq-gated -- a torn read just
    // affects one attack frame, which is benign). attack_height applies when AC_IN_ATTACK
    // fires. attack_power is retained from v21 for additive ABI history but is ignored in
    // v35: release always passes the client's retail -1.0f sentinel.
    uint32_t attack_height;   // AcAttackHeight (v21); 0 (UNDEF) is treated as MEDIUM
    float    attack_power;    // deprecated v21 explicit power; ignored from v35 onward
    // One-shot animation emote (v25). The writer stores a whitelisted AcAnimationEmote
    // KEY motion id, then bumps animation_emote_seq. The bridge latches the counter on
    // attach/login and calls SetMotion(id, 1) once per observed change. This channel is
    // independent of the heartbeat and held/release tracking: one-shots self-drain.
    uint32_t animation_emote;
    uint32_t animation_emote_seq;
    // One-shot magic spell cast (v26, atomically paired in v34). The writer publishes
    // spell_id + cast_seq as one aligned 64-bit request so the bridge cannot observe a
    // sequence from one request with the payload from another.
    // The bridge latches the counter on attach/login and dispatches EXACTLY ONCE per
    // observed change, on its main-thread (EndScene) path, by calling the client's own
    // ClientMagicSystem::CastSpell (RVA 0x168DE0) -- the same routine the spellbook UI
    // funnels into (re/offsets/magic-cast.md, live-verified 2026-07-11). CastSpell resolves
    // the target itself (self-targeted bit -> local player; untargeted -> the untargeted
    // leaf; else -> the currently selected object) and increments the UI busy counter via
    // FreeHandsAndCastSpell; the server's UseDone (message 0x1C7) decrements it, so the
    // channel needs NO manual busy balancing and MUST NEVER drive the raw targeted/
    // untargeted packet leaves (which skip the increment and underflow m_cBusy) nor touch
    // m_cBusy itself. spell_id 0 is rejected writer- AND bridge-side (a cleared/zeroed
    // channel never casts); a nonzero id is passed straight through and the CLIENT
    // validates whether the spell actually exists (an unknown id silently no-ops, no send).
    //
    // STANCE: the client does NOT gate the send on combat mode, but the SERVER accepts a
    // cast only from a settled MAGIC stance. combatMode flips synchronously on
    // SetCombatMode and is NOT proof the server considers the stance ready; there is no
    // automatic settle rule here. A caller wanting the cast ACCEPTED (not just emitted)
    // must itself put the character in the MAGIC stance and allow it to settle first.
    uint32_t spell_id;
    uint32_t cast_seq;
    // One-shot favorite-spell selection (v34). The writer atomically publishes a
    // nonzero spell id + select_spell_seq. The bridge consumes the edge on EndScene,
    // validates that the id belongs to the active retail favorite tab, and calls
    // SpellCastSubMenu::SetSelected (RVA 0x0C66F0). Selection is therefore client-owned:
    // the next action-bar snapshot publishes the authoritative selected_spell_id.
    uint32_t selected_spell_id;
    uint32_t select_spell_seq;
    // Correlated favorite select+cast (v34). The bridge calls SetSelected only after
    // active-tab membership validation and calls CastSpell only when that exact native
    // selection succeeds. This is the double-click/quickslot lane; it cannot degrade
    // into an unvalidated cast when the UE snapshot is stale.
    uint32_t favorite_cast_spell_id;
    uint32_t favorite_cast_seq;
    // Load-handshake readiness (v27, ADR 0012). After a teleport the bridge withholds
    // the client's load-complete ack (0xA1); UE publishes the landblock it has finished
    // streaming here, then bumps ue_ready_seq. The bridge releases the withheld ack once
    // ue_ready_landblock matches the current teleport destination (AcTeleport.dest_landblock)
    // AND ue_ready_seq has advanced since the hold began (a stale landblock that merely
    // matches never releases a fresh hold); a wall-clock fail-safe releases it regardless.
    // Same fields-before-seq TSO contract as the other one-shot channels.
    uint32_t ue_ready_landblock;
    uint32_t ue_ready_seq;
    // One-shot native chat command (v30). The writer copies a non-empty UTF-8 command,
    // including any leading slash verb, then bumps chat_command_seq. The bridge latches
    // the counter at attach and converts the command to UTF-16 before calling the
    // client's OnChatCommand on the render/game thread. Oversize, unterminated, and
    // invalid UTF-8 payloads are rejected bridge-side. v110: AC_CHAT_COMMAND_MAX bytes (was 256),
    // the same cap as a received chat line (AC_UI_CHAT_TEXT_MAX).
    char     chat_command[AC_CHAT_COMMAND_MAX];
    uint32_t chat_command_seq;
    uint32_t _chat_reserved;
    // One-shot desired attack-power slider intent (v35). The aligned float+sequence pair is
    // published atomically. The bridge validates finite [0,1], stores it in the client's own
    // ClientCombatSystem::uiRequestedPower field on the main thread, then emits the retail
    // DesiredAttackPowerChanged notice. The next AcCombatBar snapshot is authoritative.
    float    desired_attack_power;
    uint32_t desired_attack_power_seq;
    // One-shot session logoff (v54). There is no payload -- the request IS the edge, so the
    // writer only bumps logoff_seq. The bridge latches the counter at attach/login and, once
    // per observed change, mirrors the client's own idle-timeout call site exactly:
    // CPlayerSystem::LogOffCharacter(playerSystem, /*immediate=*/false) (RVA 0x1642C0). That
    // routine prints "Logging off...\n" and sets the client's loggingOff byte
    // (CPlayerSystem + 0x220); CPlayerSystem::UseTime (RVA 0x163EB0) sees the flag on the next
    // client tick and runs the retail finalize back to CHARACTER SELECT with the UDP session
    // intact. immediate=true would take the ExecuteLogOff shortcut instead and is deliberately
    // never used here -- deferred is what the retail UI and the idle timer both do.
    //
    // The bridge dispatches only with a valid in-world ACCmdInterp instance, and skips a call
    // whose loggingOff byte is already set, so a repeated chord cannot stack "Logging off..."
    // notices. Nothing about this channel is confirmed client-side: UE owns any confirm UX.
    uint32_t logoff_seq;
    // Fast portal (v167; the former _logoff_reserved, no layout change). A LEVEL, not a one-shot: UE holds it
    // nonzero while a survey tool's teleport is in flight (UAcTeleportGate::RequestFastHold, the Dungeon
    // Atlas). While it is set, a fresh heartbeat holds and the bridge holds a teleport (AC_TP_ACTIVE), the
    // bridge ends the client's fixed portal-space timers at once (gmSmartBoxUI::UseTime states 4-6: the
    // 2-5 s tunnel wait, the 1 s collapse and the 1 s reveal); the client's own wait for the teleport
    // position (state 3) and the ack gate are unchanged (re/offsets/client-functions.md).
    uint32_t ue_fast_portal;
} AcInput;

// Per-debug-control flags (AcDebugControl.flags).
enum AcDebugFlags {
    AC_DBG_NONE           = 0,
    AC_DBG_LIGHT_OVERRIDE = 1u << 0, // drive the client's lighting from the fields below
                                     // (the bridge calls LScape::SetDayLight, the client's
                                     // own day-group apply path -- relights terrain,
                                     // buildings and objects); clear = the bridge zeroes
                                     // the day-group timers so the client immediately
                                     // reapplies its own authoritative lighting.
};

// Reader -> client debug/control channel (UE developer menu writes, bridge applies).
// Same sync model as AcInput: single UE-side writer, `seq` is a heartbeat bumped on
// every write, and the bridge treats the block as stale (reverting all overrides) if
// `seq` stops advancing -- so a UE crash can't leave synthetic lighting stuck on.
// Lighting-first; reserved room grows this into fog / time-of-day later.
//
// Lighting fields mirror the client's inline LightParms global (Render::world_lights,
// RVA 0x4682B0; re/offsets/globals.md "World lighting globals") and use the CLIENT's
// conventions so the bridge can store them verbatim:
//   sun_direction  points TOWARD the sun, AC world space, NOT unit length -- its
//                  length is the sun intensity factor (live mid-day ~0.635)
//   sun_color      linear RGB, 0..1 floats
//   ambient_color  linear RGB, 0..1 floats
// 24 x 4 bytes = 96 bytes, align 4 (x86 == x64).
typedef struct AcDebugControl {
    uint32_t seq;           // bumped on every UE write (liveness heartbeat)
    uint32_t flags;         // AcDebugFlags
    AcVec3   sun_direction; // to-sun vector; length = intensity (client convention)
    AcVec3   sun_color;     // linear RGB 0..1
    AcVec3   ambient_color; // linear RGB 0..1
    uint32_t _reserved[13]; // future: fog color/range, time-of-day, ...
} AcDebugControl;

// AcOverlay.flags bits.
enum AcOverlayFlags {
    AC_OVERLAY_NONE         = 0,
    AC_OVERLAY_PRESENT      = 1u << 0, // a valid overlay frame is published in pixels[]
    AC_OVERLAY_PREMULTIPLIED = 1u << 1, // pixels[] color is PREMULTIPLIED by alpha (v16):
                                        // the capture forces separate-alpha "over" blending
                                        // so alpha is true coverage and color = C*A. The
                                        // reader un-premultiplies for straight-alpha Slate.
                                        // Clear => legacy color-key path (color is straight).
};

// The captured Decal/Virindi 2D overlay (writer: bridge; reader: UE), ADR 0008 B1.
// SINGLE-buffered with its OWN seqlock (seq odd = write in progress) -- kept separate
// from the world double-buffer because it is large and updates independently. The
// writer publishes `width` x `height` at `pitch` bytes/row, top-down, `format`
// (A8R8G8B8 = D3DFMT 21, BGRA byte order). The reader copies height*pitch bytes ONLY
// when `seq` changed since its last read (dirty check), then re-checks `seq` to detect
// a lap (rare -> retry). In world the bridge forces the client resolution to fit
// AC_OVERLAY_MAX_* (v136, AcClientDisplayRequest); the writer must still skip
// publishing a larger frame (pre-world, or a client that refused the size).
// 32-byte header + pixel buffer.
typedef struct AcOverlay {
    uint32_t seq;      // seqlock (odd = write in progress); also the reader's dirty tick
    uint32_t width;    // captured width in pixels (0 = nothing captured yet)
    uint32_t height;   // captured height in pixels
    uint32_t pitch;    // row stride in bytes (>= width*4)
    uint32_t format;   // source D3DFORMAT (21 = A8R8G8B8 / BGRA)
    uint32_t flags;    // AcOverlayFlags
    uint32_t _reserved[2];
    uint8_t  pixels[AC_OVERLAY_MAX_BYTES]; // top-down rows, `pitch` bytes each
} AcOverlay;

// ADR 0022 Original View control and descriptor. UE is the single control
// writer; the bridge is the single descriptor writer. The producer accepts a
// request only while heartbeat_ms is fresh and CONSUMER_READY remains set.
enum AcLegacyViewControlFlags {
    AC_LEGACY_CONTROL_NONE           = 0,
    AC_LEGACY_CONTROL_CONSUMER_READY = 1u << 0,
    AC_LEGACY_CONTROL_REQUESTED      = 1u << 1,
    // v155: draw the client's frame without its own UI (SceneTool.RenderUIObjects cleared) while
    // REQUESTED; the cinematic clean feed sets it for capture.
    AC_LEGACY_CONTROL_HIDE_CLIENT_UI = 1u << 2,
};

enum AcLegacyFrameFlags {
    AC_LEGACY_FRAME_NONE           = 0,
    AC_LEGACY_FRAME_PRODUCER_READY = 1u << 0,
    AC_LEGACY_FRAME_PRESENT        = 1u << 1,
    AC_LEGACY_FRAME_PREWARMING     = 1u << 2,
    AC_LEGACY_FRAME_RESETTING      = 1u << 3,
    AC_LEGACY_FRAME_FAILED         = 1u << 4,
    // v155: the bridge holds SceneTool.RenderUIObjects at 0 for this request, so the frames it
    // publishes carry no client UI (set only while AC_LEGACY_CONTROL_HIDE_CLIENT_UI asks for it).
    AC_LEGACY_FRAME_CLIENT_UI_HIDDEN = 1u << 5,
};

enum AcLegacyFrameColorSpace {
    AC_LEGACY_COLOR_UNKNOWN = 0,
    AC_LEGACY_COLOR_SRGB    = 1,
};

enum AcLegacyFrameFailure {
    AC_LEGACY_FAILURE_NONE               = 0,
    AC_LEGACY_FAILURE_MAPPING_UNAVAILABLE = 1,
    AC_LEGACY_FAILURE_UNSUPPORTED_SIZE    = 2,
    AC_LEGACY_FAILURE_UNSUPPORTED_FORMAT  = 3,
    AC_LEGACY_FAILURE_READBACK            = 4,
    AC_LEGACY_FAILURE_CONSUMER_STALE      = 5,
};

typedef struct AcLegacyViewControl {
    uint32_t seq;          // seqlock; UE heartbeat publication
    uint32_t flags;        // AcLegacyViewControlFlags
    uint32_t request_seq;  // nonzero transaction identity; changes on every entry
    uint32_t heartbeat_ms; // GetTickCount() clock, valid while CONSUMER_READY
} AcLegacyViewControl;

// Descriptor for the newest complete pixel slot. The matching slot header in
// AcLegacyFrameShared repeats every identity/range-driving field and has its own
// seqlock, so a lapped or stale slot fails closed.
typedef struct AcLegacyFrameDescriptor {
    uint32_t seq;              // seqlock; bridge publication
    uint32_t frame_version;    // AC_LEGACY_FRAME_PROTOCOL_VERSION
    uint32_t flags;            // AcLegacyFrameFlags
    uint32_t request_seq;      // request that owns PRESENT (0 while dormant)
    uint32_t bridge_epoch;     // process/reload epoch
    uint32_t frame_sequence;   // monotonic within bridge_epoch
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t format;           // D3DFORMAT (21 A8R8G8B8, 22 X8R8G8B8)
    uint32_t color_space;      // AcLegacyFrameColorSpace
    uint32_t slot_index;       // [0, AC_LEGACY_FRAME_SLOT_COUNT)
    uint32_t capture_tick_ms;  // producer GetTickCount() after readback
    uint32_t failure;          // AcLegacyFrameFailure
    uint32_t prewarm_count;    // successful reads toward PREWARM_READS
    uint32_t dropped_frames;   // failed/lapped producer attempts in this epoch
} AcLegacyFrameDescriptor;

typedef struct AcLegacyView {
    AcLegacyViewControl control;
    AcLegacyFrameDescriptor descriptor;
} AcLegacyView;

// ADR 0022 P2 ordered Original View input. UE is the single event producer and
// result consumer; the bridge is the single event consumer and result producer.
// Publication counters are monotonic uint32 sequence numbers. A producer must
// refuse a write when its unsigned distance from the opposite read counter is
// at least the fixed capacity; discrete events are never overwritten.
#define AC_LEGACY_INPUT_CAPACITY 64u
#define AC_LEGACY_INPUT_IME_CAPACITY 32u
#define AC_LEGACY_INPUT_IME_COMPSTR 0x0008u
#define AC_LEGACY_INPUT_IME_RESULTSTR 0x0800u

enum AcLegacyInputType {
    AC_LEGACY_INPUT_NONE         = 0,
    AC_LEGACY_INPUT_WINDOW       = 1, // raw Win32 message/wParam/lParam
    AC_LEGACY_INPUT_MOUSE_LOOK   = 2, // client CameraManager delta stream
    AC_LEGACY_INPUT_RELEASE_ALL  = 3, // idempotent old-generation release
};

enum AcLegacyInputEventFlags {
    AC_LEGACY_INPUT_EVENT_NONE            = 0,
    AC_LEGACY_INPUT_EVENT_RESERVED_TOGGLE = 1u << 1,
    AC_LEGACY_INPUT_EVENT_REPEAT          = 1u << 2,
    AC_LEGACY_INPUT_EVENT_SYNTHETIC       = 1u << 3,
    AC_LEGACY_INPUT_EVENT_HARD_RELEASE    = 1u << 4,
};

enum AcLegacyInputResultStatus {
    AC_LEGACY_INPUT_RESULT_NONE         = 0,
    AC_LEGACY_INPUT_RESULT_CONSUMED     = 1,
    AC_LEGACY_INPUT_RESULT_NOT_CONSUMED = 2,
    AC_LEGACY_INPUT_RESULT_TOGGLE       = 3,
    AC_LEGACY_INPUT_RESULT_RELEASED     = 4,
    AC_LEGACY_INPUT_RESULT_FAILED       = 5,
};

enum AcLegacyInputResultFlags {
    AC_LEGACY_INPUT_RESULT_FLAG_NONE              = 0,
    AC_LEGACY_INPUT_RESULT_FLAG_CLIENT_REACHED    = 1u << 0,
    AC_LEGACY_INPUT_RESULT_FLAG_KEY_HIT           = 1u << 1,
    AC_LEGACY_INPUT_RESULT_FLAG_KEY_HIT_CONSUMED  = 1u << 2,
    AC_LEGACY_INPUT_RESULT_FLAG_TEXT_MODE         = 1u << 3,
    AC_LEGACY_INPUT_RESULT_FLAG_ACTION_SEEN       = 1u << 4,
    AC_LEGACY_INPUT_RESULT_FLAG_PLUGIN_CONSUMED   = 1u << 5,
    AC_LEGACY_INPUT_RESULT_FLAG_FAIL_OPEN         = 1u << 6,
    AC_LEGACY_INPUT_RESULT_FLAG_IME_UNAVAILABLE   = 1u << 7,
};

enum AcLegacyInputStatusFlags {
    AC_LEGACY_INPUT_STATUS_NONE       = 0,
    AC_LEGACY_INPUT_STATUS_READY      = 1u << 0,
    AC_LEGACY_INPUT_STATUS_TEXT_MODE  = 1u << 1,
};

enum AcLegacyInputFailure {
    AC_LEGACY_INPUT_FAILURE_NONE             = 0,
    AC_LEGACY_INPUT_FAILURE_HOOK_UNAVAILABLE = 1,
    AC_LEGACY_INPUT_FAILURE_WINDOW_MISSING   = 2,
    AC_LEGACY_INPUT_FAILURE_EVENT_OVERFLOW   = 3,
    AC_LEGACY_INPUT_FAILURE_RESULT_OVERFLOW  = 4,
};

typedef struct AcLegacyInputEvent {
    uint32_t sequence;
    uint32_t bridge_epoch;
    uint32_t mode_generation;
    uint32_t type;            // AcLegacyInputType
    uint32_t message;         // Win32 message for WINDOW
    uint32_t wparam;
    uint32_t lparam;
    uint32_t flags;           // AcLegacyInputEventFlags
    int32_t  client_x;
    int32_t  client_y;
    int32_t  delta_x;
    int32_t  delta_y;
    uint32_t source_tick_ms;  // UE GetTickCount() clock
    uint32_t ime_flags;       // AC_LEGACY_INPUT_IME_COMPSTR or _RESULTSTR
    uint32_t ime_count;       // UTF-16 code units in ime_text
    uint32_t _ime_reserved;   // must be zero
    uint16_t ime_text[AC_LEGACY_INPUT_IME_CAPACITY];
} AcLegacyInputEvent;

typedef struct AcLegacyInputResult {
    uint32_t sequence;        // matching event sequence
    uint32_t bridge_epoch;
    uint32_t mode_generation;
    uint32_t status;          // AcLegacyInputResultStatus
    uint32_t flags;           // AcLegacyInputResultFlags
    uint32_t client_tick_ms;  // bridge GetTickCount() after dispatch
    uint32_t cursor_did;      // latest client-authored cursor DID
    uint32_t _reserved;
} AcLegacyInputResult;

typedef struct AcLegacyInput {
    uint32_t event_write_seq;  // UE publishes after filling events[seq]
    uint32_t event_read_seq;   // bridge publishes after consuming
    uint32_t result_write_seq; // bridge publishes after filling results[seq]
    uint32_t result_read_seq;  // UE publishes after consuming
    uint32_t status_flags;     // AcLegacyInputStatusFlags, bridge-owned
    uint32_t failure;          // AcLegacyInputFailure, bridge-owned
    uint32_t cursor_did;       // latest committed client cursor DID
    uint32_t cursor_seq;       // increments when cursor_did changes
    AcLegacyInputEvent events[AC_LEGACY_INPUT_CAPACITY];
    AcLegacyInputResult results[AC_LEGACY_INPUT_CAPACITY];
} AcLegacyInput;

// Client-authored cursor intent (ADR 0023). The bridge publishes this record only
// after UIElementManager::SetCursor has completed. `seq` is a seqlock word; readers
// accept only matching even values from the current bridge epoch.
enum AcCursorRole {
    AC_CURSOR_ROLE_UNKNOWN            = 0,
    AC_CURSOR_ROLE_ARROW              = 1,
    AC_CURSOR_ROLE_ACTION             = 2,
    AC_CURSOR_ROLE_TEXT               = 3,
    AC_CURSOR_ROLE_DRAG               = 4,
    AC_CURSOR_ROLE_RESIZE_HORIZONTAL  = 5,
    AC_CURSOR_ROLE_RESIZE_VERTICAL    = 6,
    AC_CURSOR_ROLE_RESIZE_NWSE        = 7,
    AC_CURSOR_ROLE_RESIZE_NESW        = 8,
    AC_CURSOR_ROLE_TARGET_NONE        = 9,
    AC_CURSOR_ROLE_TARGET_COMPATIBLE  = 10,
    AC_CURSOR_ROLE_TARGET_UNAVAILABLE = 11,
    AC_CURSOR_ROLE_HIDDEN             = 12,
};

enum AcCursorMode {
    AC_CURSOR_MODE_UNKNOWN = 0,
    AC_CURSOR_MODE_DEFAULT = 1,
    AC_CURSOR_MODE_SPELL   = 2,
    AC_CURSOR_MODE_COMBAT  = 3,
    AC_CURSOR_MODE_BUSY    = 4,
};

enum AcCursorFlags {
    AC_CURSOR_FLAG_NONE              = 0,
    AC_CURSOR_FLAG_VISIBLE           = 1u << 0,
    AC_CURSOR_FLAG_BUSY              = 1u << 1,
    AC_CURSOR_FLAG_VALID             = 1u << 2,
    AC_CURSOR_FLAG_POST_DISPATCH     = 1u << 3,
    AC_CURSOR_FLAG_HOOK_READY        = 1u << 5,
};

enum AcCursorClassification {
    AC_CURSOR_CLASS_UNKNOWN           = 0,
    AC_CURSOR_CLASS_KNOWN             = 1,
    AC_CURSOR_CLASS_AUTHORED_FALLBACK = 2,
};

typedef struct AcCursorState {
    uint32_t seq;                    // seqlock; bridge writes even -> odd -> even
    uint32_t bridge_epoch;
    uint32_t commit_seq;             // monotonic semantic/fence commit sequence
    uint32_t client_tick_ms;
    uint32_t input_fence;            // newest proven legacy-input sequence
    uint32_t source_did;             // committed client cursor artwork provenance
    int32_t  hotspot_x;
    int32_t  hotspot_y;
    uint32_t role;                   // AcCursorRole
    uint32_t mode;                   // AcCursorMode
    uint32_t flags;                  // AcCursorFlags
    uint32_t classification;         // AcCursorClassification
    uint32_t application_generation; // every completed final SetCursor application
    int32_t  busy_counter;           // authoritative ClientUISystem::m_cBusy
    uint32_t _reserved[2];
} AcCursorState;

#define AC_USE_SEQ_STATUS_SCHEMA 1u

// ADR 0017 P9b1 -- bridge-owned echo for the one-shot object-command mailbox
// (AcInput::use_seq). That mailbox coalesces: rapid re-issues collapse to the newest
// verb+iid, and there has never been an acknowledgement, so a background appraisal
// issued in the same bridge frame as a world SELECT silently destroys one of the two.
// P9b2's arbiter needs confirmation that a specific command was actually consumed.
//
// Deliberately NOT a field in AcInput: that channel is UE-authored, and putting a
// bridge-authored value inside it would give one struct two writers. FAcBridgeReader
// is the only reader of this record; FAcBridgeInputWriter continues to own AcInput and
// must never touch this.
//
// Written by the bridge from the same main-thread point that consumes use_seq, right
// after the command is applied, so the echo can never claim application before it
// happened. Counter and epoch must be read as a coherent pair -- a torn read is exactly
// the false confirmation this exists to prevent -- hence the seqlock rather than two
// independent atomics. Reset at bridge attach, where use_seq itself is already latched
// so a stale pre-existing count cannot fire a phantom command.
//
// Semantics for consumers:
//   applied_seq == submitted -> the command was applied (success)
//   applied_seq >  submitted -> coalesced or skipped; treat as NOT delivered
// using the same wrap-aware unsigned modular comparison as the operation mailbox,
// never a raw < or >.
typedef struct AcUseSeqStatus {
    uint32_t seq;              // seqlock; even == stable, odd == write in progress
    uint32_t schema;           // AC_USE_SEQ_STATUS_SCHEMA
    uint32_t byte_size;        // sizeof(AcUseSeqStatus)
    uint32_t bridge_epoch;     // epoch this echo belongs to; 0 is the reset sentinel
    uint32_t use_seq_applied;  // the AcInput::use_seq value actually consumed
    uint32_t _reserved[3];
} AcUseSeqStatus;

// --------------------------------------------------------------------------
// ADR 0025 (P2) -- Mattekar audio ownership. Protocol v61.
//
// The bridge suppresses client DirectSound playback and publishes the client's
// own sound DECISIONS as events; Unreal renders every sound the player hears.
// Three tail-appended blocks: an append-only sound-event ring (bridge -> UE),
// a UE-written AcAudioRequest, and a bridge-written AcAudioControl. Request and
// control are SEPARATELY seqlocked (single writer each) so the ADR 0022 mode
// transaction reads a coherent readiness pair -- a single seqlock with two
// independent writers could publish an even sequence mid-update. See
// docs/adr/0025-mattekar-audio-ownership.md and re/offsets/sound.md.
//
// The ring follows the AcScriptEvents sync contract: single writer on the
// client's render thread, event slot stored FIRST and published by incrementing
// seq with release; a reader lagging more than the ring depth resynchronizes to
// seq - MAX and accepts the loss.
//
// AC_BRIDGE_MAX_SOUND_EVENTS is the capture-ring depth: the bridge drains it into
// this shared ring every publish tick (~10 ms, the render-thread ~100 Hz cadence),
// so its real budget is "events admitted between two drains" plus a reader-lag
// tolerance of that many events. 256 is VALIDATED for the widest DRIVEN envelope (measured
// live under REPLAY, sound.md sec 9): peak <= 3 events / 10 ms drain window across 60+ spawned
// creatures + combat + landblock churn + spell combat + sustained wasp combat, dropped/backstop/
// nested = 0. Under suppression (P2's operating mode) the 16-voice ring never denies, so the
// published rate is the client's ADMITTED trigger rate -- but the client's own GetAttenuation/
// probability drops most requests BEFORE the funnel (observed 410 entry calls -> 12 dispatches),
// so even that is far below the request rate. 256/window is ~85x the observed peak. NOT a full
// close: a pathological hidden-UI flood was not automatable and the producer-to-consumer late
// bound was not separately measured, so 256 is kept with large margin but a raise remains a
// deliberate v62 ABI bump with its own review (not a silent widening) -- the escape hatch for a
// future P3 real-driven-UI flood that a live drive could not reach.
#define AC_BRIDGE_MAX_SOUND_EVENTS 256u

enum AcSoundEventFlags {
    AC_SOUND_NONE        = 0,
    AC_SOUND_FROM_CENTER = 1u << 0, // 2D: no emitter, played at the listener
    AC_SOUND_AMBIENT     = 1u << 1, // client ambient path; mode-scoped, ADR sec 10
    AC_SOUND_INTERFACE   = 1u << 2, // MediaMachine; mode-scoped, ADR sec 10
    AC_SOUND_TYPED       = 1u << 3, // entered by sound type; sound_id is still the
                                    // client's resolved Wave DID
    AC_SOUND_BACKSTOP    = 1u << 4, // dispatch with no live context
    AC_SOUND_INDOOR      = 1u << 5, // the indoor scalar the client applied
    AC_SOUND_3D          = 1u << 6, // SoundBuf::m_3D was set: SetPan was SKIPPED and
                                    // client_pan does not describe this voice (ADR sec 7)
    AC_SOUND_NESTED      = 1u << 7, // context stack depth > 1 at dispatch: an
                                    // unenumerated nesting; anomaly, not normal
};

typedef struct AcSoundEvent {
    uint64_t frame_index;    // matches the frame header's uint64_t; the value current
                             // when the CONTEXT was pushed, on the client render thread
    uint32_t object_id;      // CPhysicsObj id; 0 = no emitter
    uint32_t sound_id;       // Wave DID (0x0A......) from SoundBuf::m_gid; 0 only on backstop
    uint32_t sound_type;     // retail SoundType; 0 if a DID was passed
    float    volume;         // explicit caller volume before attenuation; 0 when that entry
                             // overload has no volume argument (not an admitted-voice mute)
    float    priority;       // caller priority, as the trigger asked for it
    float    ring_priority;  // priority the funnel actually STORED in the slot
                             // (SoundBufRef::data_.priority_) -- NOT `priority`
    uint32_t ring_slot;      // (cursor - 1) & 0xf; degenerate under suppression
    int32_t  client_pan;     // DirectSound units: hundredths of a dB, [-1500,+1500],
                             // as passed to SetPan. Meaningless when AC_SOUND_3D.
    int32_t  client_gain;    // DirectSound units: hundredths of a dB, >= -5000
    uint32_t flags;          // AcSoundEventFlags
    uint32_t correlation;    // context id; ties an event to its entry
} AcSoundEvent;              // 56 bytes, frame_index 8-aligned at offset 0

typedef struct AcSoundEvents {
    uint32_t epoch;          // bumped on every bridge install. 32-bit, naturally
                             // aligned -> indivisible store on x86. Value 0 is the
                             // RESERVED "reset in progress / invalid" sentinel; a valid
                             // published epoch is always nonzero.
                             //
                             // RELOAD ORDERING (3 steps, because the shared region
                             // survives a reload while bridge statics reset, so a stale
                             // nonzero epoch from the previous bridge is sitting here):
                             //   1. store epoch = 0 (sentinel) with release -- this
                             //      invalidates the stale epoch BEFORE anything else is
                             //      touched, so no reader can pair the old epoch with a
                             //      reset seq;
                             //   2. reset seq + the counters;
                             //   3. store the new nonzero epoch with release.
                             // A reader acquires epoch; if it is 0 it re-baselines and
                             // retries (never trusts seq/events under epoch 0); if it is
                             // nonzero it reads what it needs and RE-READS epoch, and a
                             // change (or a 0) between the two means retry. This closes
                             // both the "new epoch + not-yet-reset seq" hazard AND the
                             // symmetric "old epoch + already-reset seq" hazard (the
                             // 2-step reset-first-then-publish ordering left the latter
                             // open: seq could reset while the stale old epoch still
                             // read unchanged). The epoch generation counter SKIPS 0 on
                             // wrap (as the existing bridge epoch does), so the sentinel
                             // is never a live value.
    uint32_t seq;            // total events ever written; event i lives at events[i % MAX]
    uint32_t dropped;        // cumulative events lost to a full capture ring
    uint32_t backstop_count; // cumulative AC_SOUND_BACKSTOP; non-zero = defect
    uint32_t nested_count;   // cumulative AC_SOUND_NESTED; non-zero = anomaly
    uint32_t _pad;           // explicit pad: events[] is 8-aligned (AcSoundEvent carries a
                             // uint64), so the 20-byte header is padded to 24 (offset pinned below)
    AcSoundEvent events[AC_BRIDGE_MAX_SOUND_EVENTS];
} AcSoundEvents;

enum AcAudioMode {
    AC_AUDIO_MODE_REPLAY   = 0, // client suppressed; UE renders everything
    AC_AUDIO_MODE_EMITTING = 1, // P5F only: client emits directly
};

// AcAudioControl.acked_mode value published when the bridge rejects an unsupported
// or stale request. A
// NON-sticky capability rejection: it consumes the mode_gen WITHOUT setting
// AC_AUDIO_FAULT, so it cannot poison the generation (a later legitimate REPLAY in
// the same generation still succeeds). Distinct from the two real modes above.
#define AC_AUDIO_MODE_REJECTED 0xFFFFFFFFu

// Written by UE only. Tail-appended like every other channel incl. the
// UE-authored legacy_input; the ADR's "input region" is a logical statement (UE
// sole writer, own seqlock), satisfied by this block.
typedef struct AcAudioRequest {
    uint32_t write_seq;      // seqlock, UE is the sole writer
    uint32_t mode_gen;       // the ADR 0022 mode generation needing ownership
    uint32_t desired_mode;   // AcAudioMode: replay, or P5F direct emission
    uint32_t _reserved;
} AcAudioRequest;

enum AcAudioControlFlags {
    AC_AUDIO_HOOKS_INSTALLED = 1u << 0, // all context hooks + the dispatch
    AC_AUDIO_SUPPRESSED      = 1u << 1, // the dispatch is being dropped
    AC_AUDIO_RING_DRAINED    = 1u << 2, // complete scan acknowledged by the client
                                        // render thread, for this generation
    AC_AUDIO_GATES_NEUTRAL   = 1u << 3, // the four preference gates cannot suppress a
                                        // play. Asserts the EFFECT, not the technique.
    AC_AUDIO_EGRESS_CLEAN    = 1u << 4, // sentinel resident and silent
    AC_AUDIO_EMITTING        = 1u << 5, // P5F: client emission is authorized
    AC_AUDIO_FAULT           = 1u << 6, // see fault_code. Scoped to `generation`: never
                                        // self-clears WITHIN a generation; a new
                                        // generation starts clean.
};

// AcAudioControl.fault_code values (meaningful only while AC_AUDIO_FAULT is set).
// A capability/stale rejection is NOT a fault (see AC_AUDIO_MODE_REJECTED) and never
// sets one of these.
enum AcAudioFaultCode {
    AC_AUDIO_FAULT_NONE        = 0,
    AC_AUDIO_FAULT_DRAIN_STALL = 1, // EndScene stalled while a REPLAY drain was pending;
                                    // the watchdog silenced the retained voices and
                                    // withheld RING_DRAINED. Recovery needs a new generation.
    AC_AUDIO_FAULT_INSTALL     = 2, // the audio hooks failed to install (fail-closed): no
                                    // suppression, no readiness; the rest of the bridge is live.
};

// Per-mode readiness sets (ADR "Mode entry requires ..."). P5F implements both.
#define AC_AUDIO_READY_REPLAY \
    (AC_AUDIO_HOOKS_INSTALLED | AC_AUDIO_SUPPRESSED | AC_AUDIO_RING_DRAINED | AC_AUDIO_GATES_NEUTRAL)
#define AC_AUDIO_READY_EMITTING \
    (AC_AUDIO_HOOKS_INSTALLED | AC_AUDIO_GATES_NEUTRAL | AC_AUDIO_EMITTING)

// Written by the bridge only. Two INTERNAL writers -- the render tick (normal) and
// the stall watchdog (only while the render thread is stalled) -- are serialized by
// a bridge-side lock; FAULT is sticky within a generation, so a stale render write
// can never clear it. See ADR sec "Suppression readiness is a handshake".
typedef struct AcAudioControl {
    uint32_t write_seq;      // seqlock, the bridge is the sole writer
    uint32_t epoch;          // matches AcSoundEvents.epoch; same 32-bit width
    uint32_t generation;     // bridge ownership counter. Bumped once per fresh REPLAY
                             // drain attempt and published -- together with SUPPRESSED
                             // and suppress_cutover_seq -- in ONE atomic (seqlocked)
                             // snapshot at the ARM point, so a bumped generation is never
                             // visible paired with the previous arm's stale token (v62).
    uint32_t acked_mode_gen; // echoes AcAudioRequest.mode_gen once this request's full
                             // readiness set holds. This is the CERTIFIED handoff echo
                             // (the ADR 0022 mode transaction gate) -- it is NOT set at
                             // arm. A reader must require acked_mode_gen == its request's
                             // mode_gen (plus acked_mode/epoch/flags/fault) for readiness.
    uint32_t acked_mode;     // the AcAudioMode established, or AC_AUDIO_MODE_REJECTED
    uint32_t flags;          // AcAudioControlFlags
    uint32_t fault_code;
    uint32_t suppress_cutover_seq; // v62 (ADR 0025 P3; was _reserved, same offset 28).
                             // The AcSoundEvents.seq captured on the render thread at the
                             // instant suppression is ARMED (before the drain), published
                             // atomically with generation + AC_AUDIO_SUPPRESSED and
                             // DECOUPLED from AC_AUDIO_RING_DRAINED. It is the half-open
                             // audible/silent boundary: events with ring ordinal
                             // < suppress_cutover_seq were client-voiced (UE discards
                             // them); ordinal >= suppress_cutover_seq are UE's to render.
                             // VALID even when 0 (the ring seq starts at 0 = "no sound
                             // published before suppression"). Because it decouples from
                             // RING_DRAINED, UE can render its owned events -- Remastered
                             // keeps playing -- while a stalled drain withholds only the
                             // certified handoff. 0 also when no REPLAY is active (reset /
                             // reload / fresh generation / a fault-or-reject leaving no
                             // REPLAY); PRESERVED when a non-sticky reject leaves an
                             // already-armed REPLAY in force. See docs/adr/0025 and the
                             // "REPLAY cutover" plan section.
} AcAudioControl;

// ADR 0026 P3: client-authored player-map state. This is deliberately independent
// of AcBridgeFrame: a torn optional read cannot invalidate world presentation, and
// readers can distinguish a transient channel miss from a confirmed out-of-world
// frame. Retail gmMapUI semantics establish marker validity through IsOutside;
// streaming landblocks, EnvCell origins, and radar preferences are never substitutes.
#define AC_MAP_PLAYER_SCHEMA 1u

enum AcMapPlayerFlags {
    AC_MAP_PLAYER_SNAPSHOT_VALID = 1u << 0,
    AC_MAP_PLAYER_MARKER_VALID = 1u << 1,
    AC_MAP_PLAYER_COORDINATE_QUERY_VALID = 1u << 2,
};

typedef struct AcMapPlayerSnapshot {
    uint32_t seq;             // seqlock; bridge is the sole writer
    uint32_t schema;          // AC_MAP_PLAYER_SCHEMA
    uint32_t byte_size;       // sizeof(AcMapPlayerSnapshot)
    uint32_t flags;           // AcMapPlayerFlags
    uint32_t bridge_epoch;    // process-unique bridge identity
    uint32_t player_epoch;    // increments on player absence/change -> presence
    uint32_t player_iid;      // local player object id
    uint32_t _reserved;
    uint64_t observed_frame;  // AcBridgeFrame::header.frame_index sampled with this state
    double coordinate_east_west;
    double coordinate_north_south;
} AcMapPlayerSnapshot;

// --------------------------------------------------------------------------
// ADR 0024 -- automated cursor-conformance certification journal.
//
// A SEPARATE, independently versioned, runner-created mapping. It is NEVER part
// of AcBridgeShared: certification is diagnostic-only and must not widen the
// production world/input contract. No producer may select a cursor, mutate a
// lease, or advance any production decision from this journal.
//
// The runner mints one random, non-secret token per run and passes it to each
// process at startup. The mapping name carries the token's hash, so only a
// process given the raw token can derive the name -- a peer cannot enable or
// join certification through shared memory. A version, magic, size, or token
// mismatch, or a stale controller heartbeat/scenario generation, fails closed;
// it never falls back to another version.
//
// The mapping is one runner-written seqlock control record plus a fixed
// directory of single-writer bounded rings. Version 1 has four producer slots:
// controller, UE, active bridge, and one bridge-reload spare (the declared
// reload retires the active bridge ring and activates the spare; a second
// reinjection has no ring until a later version adds capacity).
// Version 2 (ADR 0024 R2): the ring header's former _reserved[0] now carries the
// producer-processed-COMPLETE ack (`processed_phase`). Repurposing a live field is a SEMANTIC
// change, so the version + mapping prefix bump makes an old and new build fail closed on a
// mixed run (different mapping name AND a rejected version) rather than an old controller
// silently ignoring the ack and keeping the weaker write_seq-stability flush heuristic.
// Version 3 (ADR 0024 C1d-A): the journal gains a trailing `costs[]` array (one
// AcCursorCertCostStats per producer) that carries per-frame journal-cost telemetry for the
// enabled-vs-disabled cost budget (ADR sec.6). The layout grows, so an old producer must not
// join a v3 mapping (its writes would land at the wrong offsets and it would never touch the
// cost region), and a v2 controller must not read a v3 producer's cost stats it does not
// understand -- the version + mapping-prefix bump makes any mixed run fail closed.
#define AC_CURSOR_CERT_PROTOCOL_VERSION 3
#define AC_CURSOR_CERT_MAGIC 0x54524343u /* 'CCRT' */
// The runner builds the full name as this prefix followed by the lowercase hex
// token hash, e.g. "Local\\Mattekar.CursorCert.v3.1a2b3c4d".
#define AC_CURSOR_CERT_SHMEM_PREFIX \
    ("Local\\Mattekar.CursorCert.v" AC_STRINGIFY(AC_CURSOR_CERT_PROTOCOL_VERSION) ".")
#define AC_CURSOR_CERT_RING_CAPACITY 512
// The runner passes the raw run token to each process through this environment
// variable at launch (the injected bridge reads the acclient environment fixed at
// startup; UE reads its own). A process without it cannot derive the mapping name
// and never joins certification. The raw token is never written to the mapping.
#define AC_CURSOR_CERT_TOKEN_ENV "AC_CURSOR_CERT_TOKEN"
// Optional C3 package-controller inbox. UE consults it only after the token above
// joined the runner-owned journal; an ordinary product process never polls files.
#define AC_CURSOR_CERT_CONTROL_DIR_ENV "AC_CURSOR_CERT_CONTROL_DIR"

// FNV-1a 32-bit hash of the run token. The mapping name carries the lowercase-hex
// hash, so a process must hold the raw token to derive the name; the hash (not the
// token) is what the control record records. Mirrored in tools/harness/cursor_cert.py.
static inline uint32_t AcCursorCert_TokenHash(const char* token)
{
    uint32_t hash = 2166136261u;
    if (token != NULL)
    {
        for (; *token != '\0'; ++token)
        {
            hash ^= (uint32_t)(uint8_t)*token;
            hash *= 16777619u;
        }
    }
    return hash;
}

// The authority boundary an event observes. The evaluator proves one ordered
// chain per scenario generation; a defect fails at its earliest boundary in
// this order (CLIENT < BRIDGE < UE < WIN32 < OWNERSHIP < INPUT).
enum AcCursorCertBoundary {
    AC_CURSOR_CERT_BOUNDARY_NONE      = 0,
    AC_CURSOR_CERT_BOUNDARY_CLIENT    = 1, // client final SetCursor application + mode/busy
    AC_CURSOR_CERT_BOUNDARY_BRIDGE    = 2, // v59 cursor_state publication
    AC_CURSOR_CERT_BOUNDARY_UE        = 3, // resolver/presenter resolution
    AC_CURSOR_CERT_BOUNDARY_WIN32     = 4, // Win32 handle install / WM_SETCURSOR / GetCursorInfo
    AC_CURSOR_CERT_BOUNDARY_OWNERSHIP = 5, // focus / Slate hit path / capture / viewport / window rect
    AC_CURSOR_CERT_BOUNDARY_INPUT     = 6, // declared synthetic action or observed native event
    AC_CURSOR_CERT_BOUNDARY_COUNT     = 7,
};

enum AcCursorCertProducer {
    AC_CURSOR_CERT_PRODUCER_CONTROLLER   = 0,
    AC_CURSOR_CERT_PRODUCER_UE           = 1,
    AC_CURSOR_CERT_PRODUCER_BRIDGE       = 2,
    AC_CURSOR_CERT_PRODUCER_BRIDGE_SPARE = 3,
    AC_CURSOR_CERT_PRODUCER_COUNT        = 4,
};

// The assertion phase the controller has armed. The observation interval opens
// at ARM (fixture prepared, before the declared action), spans ACTION (the
// declared stimulus and its causal envelope), and closes only after DWELL (the
// scenario-specific stability dwell) elapses.
enum AcCursorCertPhase {
    AC_CURSOR_CERT_PHASE_IDLE     = 0,
    AC_CURSOR_CERT_PHASE_ARM      = 1,
    AC_CURSOR_CERT_PHASE_ACTION   = 2,
    AC_CURSOR_CERT_PHASE_DWELL    = 3,
    AC_CURSOR_CERT_PHASE_COMPLETE = 4,
};

enum AcCursorCertEventFlags {
    AC_CURSOR_CERT_EVENT_NONE              = 0,
    AC_CURSOR_CERT_EVENT_POST_DISPATCH     = 1u << 0,  // commit carries a nonzero proven input fence
    AC_CURSOR_CERT_EVENT_BUSY_COUNTER_ONLY = 1u << 1,  // busy/mode transition sample; DID/role retained
    AC_CURSOR_CERT_EVENT_SYNTHETIC         = 1u << 2,  // declared runner-synthesized input (dwExtraInfo marked)
    AC_CURSOR_CERT_EVENT_NATIVE            = 1u << 3,  // undeclared native mouse/focus/activation/foreground
    AC_CURSOR_CERT_EVENT_CAUSAL_DESCENDANT = 1u << 4,  // recenter/capture/modal-loop child of the declared action
    AC_CURSOR_CERT_EVENT_COALESCED         = 1u << 5,  // repeat_count > 1 consecutive-identical decisions
    AC_CURSOR_CERT_EVENT_VISIBLE           = 1u << 6,  // resolved/presented cursor is visible
    AC_CURSOR_CERT_EVENT_HIDDEN_HIT        = 1u << 7,  // ownership: a hidden widget appeared in the hit path
    AC_CURSOR_CERT_EVENT_NONCLIENT         = 1u << 8,  // ownership: pointer/capture in the non-client (title bar) area
    AC_CURSOR_CERT_EVENT_CAPTURED          = 1u << 9,  // ownership: the game viewport holds mouse capture
    // WIN32 evidence-validity bits. A record-tier producer cannot always read the
    // real installed artwork (GetIconInfo can fail; GetCursorInfo is RDP-suppressible),
    // so a WIN32 event states which of its observations are trustworthy. A CUSTOM
    // event without FINGERPRINT_VALID is unpopulated evidence (status 2), not a pass.
    AC_CURSOR_CERT_EVENT_WIN32_FINGERPRINT_VALID = 1u << 10, // fingerprint/hotspot came from a real GetIconInfo+GetDIBits
    AC_CURSOR_CERT_EVENT_WIN32_SHOWING_VALID     = 1u << 11, // the VISIBLE bit reflects a successful GetCursorInfo
    // A WIN32 NONE frame carrying this bit is a RESOLVER-verified hidden sentinel: the resolver
    // decided hidden, but the OS cursor's actual visibility is NOT asserted (SetShowMouseCursor can
    // leave a stale/visible HCURSOR). It keeps the resolver-intent hide from being read as
    // OS-verified-hidden evidence -- a future OS-verified probe (C1c) would OMIT this bit. (C1b-3)
    AC_CURSOR_CERT_EVENT_WIN32_RESOLVER_HIDDEN   = 1u << 12,
    // Cert-only mirror observation, not a new production cursor publication.
    // C1d-B uses it to sample client picker state without satisfying existing
    // bridge-publication/liveness guards in other scenarios.
    AC_CURSOR_CERT_EVENT_FIXTURE_OBSERVATION     = 1u << 13,
    // UE-authored markers around the declared ADR 0021 production calls. They
    // provide the causal clock for shell acquisition/restoration without letting
    // the controller publish cursor state.
    AC_CURSOR_CERT_EVENT_SETTINGS_SHELL_OPEN     = 1u << 14,
    AC_CURSOR_CERT_EVENT_SETTINGS_SHELL_CLOSE    = 1u << 15,
    AC_CURSOR_CERT_EVENT_SETTINGS_SHELL_ACCEPTED = 1u << 16,
    // Production ADR 0021 cursor-size transaction markers. PREVIEW/APPLY/CANCEL
    // identify the exact typed settings call and CURSOR_SIZE_ACCEPTED is emitted
    // only after the model + runtime cursor scale agree. The requested/accepted
    // bucket is carried in scale_percent on this INPUT-boundary record.
    AC_CURSOR_CERT_EVENT_SETTINGS_CURSOR_SIZE_PREVIEW  = 1u << 17,
    AC_CURSOR_CERT_EVENT_SETTINGS_CURSOR_SIZE_APPLY    = 1u << 18,
    AC_CURSOR_CERT_EVENT_SETTINGS_CURSOR_SIZE_CANCEL   = 1u << 19,
    AC_CURSOR_CERT_EVENT_SETTINGS_CURSOR_SIZE_ACCEPTED = 1u << 20,
    // Production Original View request markers used by the scale-isolation row.
    AC_CURSOR_CERT_EVENT_ORIGINAL_VIEW_ENTER_REQUEST   = 1u << 21,
    AC_CURSOR_CERT_EVENT_ORIGINAL_VIEW_EXIT_REQUEST    = 1u << 22,
    AC_CURSOR_CERT_EVENT_ORIGINAL_VIEW_REQUEST_ACCEPTED = 1u << 23,
    // Production combat-toggle markers for the stopped-pointer semantic rows.
    // COMBAT/SPELL names the fixture-selected terminal stance; ACCEPTED is emitted
    // only after the production input writer accepted the pulse. The per-action
    // nonce is carried in native_message, matching the other declared action clocks.
	AC_CURSOR_CERT_EVENT_SEMANTIC_COMBAT_REQUEST       = 1u << 24,
	AC_CURSOR_CERT_EVENT_SEMANTIC_SPELL_REQUEST        = 1u << 25,
	AC_CURSOR_CERT_EVENT_SEMANTIC_REQUEST_ACCEPTED     = 1u << 26,
	// Controller-owned preview-window movement markers for the dual-DPI row.
	// The target platform DPI bucket is carried in dpi, the target monitor work
	// rectangle in rect_*, and the shared request nonce in native_message.
	AC_CURSOR_CERT_EVENT_DPI_MONITOR_MOVE_REQUEST      = 1u << 27,
	AC_CURSOR_CERT_EVENT_DPI_MONITOR_MOVE_ACCEPTED     = 1u << 28,
};

// Ownership sub-flags carried in AcCursorCertEvent::ownership_flags (its reserved-for-ownership
// slot). Additive; a reader ignores bits it does not know. (ADR 0024 C1b-3.)
enum AcCursorCertOwnershipFlags {
    AC_CURSOR_CERT_OWNERSHIP_NONE           = 0,
    // Original View was active at sample time (records the Original vs Remastered mode the ADR
    // sec.1 Ownership boundary requires). Its absence == Remastered.
    AC_CURSOR_CERT_OWNERSHIP_ORIGINAL_VIEW  = 1u << 0,
    // The sample is a COHERENT in-viewport foreground observation: every Slate/Win32 query
    // succeeded, the foreground window IS the viewport top-level, the pointer's top-level window IS
    // the viewport top-level, and the pointer is inside the client rect. Its ABSENCE is unverified
    // evidence -> status 2. (The window-coherence signals, not the diagnostic hit path, decide it.)
    AC_CURSOR_CERT_OWNERSHIP_SAMPLE_VALID   = 1u << 1,
    // Original View has SETTLED to the fully-Original mode (NOT the WaitingForFreshFrame
    // transition). ORIGINAL_VIEW above is "active incl. transition" (production/C1b-3 semantics,
    // driven by bOriginalViewActive); this narrower cert-only bit (driven by a separate
    // bOriginalViewSettled) is what the C1c-3 OV-exclusive grade + hit-path classifier key on.
    AC_CURSOR_CERT_OWNERSHIP_ORIGINAL_VIEW_SETTLED = 1u << 2,
    // C1d-B/C2 observational fixture signals. These bits never affect cursor resolution.
    // Each drag family has its own bit so one production operation cannot satisfy another
    // family's row merely because every operation resolves the same DRAG role. The world
    // hover bit records the read-only client picker fixture.
    AC_CURSOR_CERT_OWNERSHIP_INVENTORY_DRAG_ACTIVE = 1u << 3,
    AC_CURSOR_CERT_OWNERSHIP_WORLD_HOVER_TARGET     = 1u << 4,
    AC_CURSOR_CERT_OWNERSHIP_EXTERNAL_DRAG_ACTIVE   = 1u << 5,
    AC_CURSOR_CERT_OWNERSHIP_SHORTCUT_DRAG_ACTIVE   = 1u << 6,
    // C2 lifecycle-state sample. STATE_VALID is the version marker: consumers may
    // trust absence of the other lifecycle bits only when it is present.
    AC_CURSOR_CERT_OWNERSHIP_LIFECYCLE_STATE_VALID        = 1u << 7,
    AC_CURSOR_CERT_OWNERSHIP_VIEWPORT_ATTACHED            = 1u << 8,
    AC_CURSOR_CERT_OWNERSHIP_POINTER_INSIDE               = 1u << 9,
    AC_CURSOR_CERT_OWNERSHIP_APPLICATION_ACTIVE           = 1u << 10,
    AC_CURSOR_CERT_OWNERSHIP_CUSTOM_INSTALLED             = 1u << 11,
    AC_CURSOR_CERT_OWNERSHIP_STANDARD_SHAPES_OVERRIDDEN   = 1u << 12,
    AC_CURSOR_CERT_OWNERSHIP_WINDOWS_CLASS_OVERRIDDEN     = 1u << 13,
    AC_CURSOR_CERT_OWNERSHIP_SOFTWARE_CURSOR_CAPTURED     = 1u << 14,
    AC_CURSOR_CERT_OWNERSHIP_CONTROLLER_VISIBILITY_CAPTURED = 1u << 15,
    // The ADR 0021 system-menu shell owns both its Arrow role and visible lease.
    // Observational only: this bit never influences arbitration.
    AC_CURSOR_CERT_OWNERSHIP_SETTINGS_SHELL_ACTIVE         = 1u << 16,
    // The active item drag's own operation role lease is the winning role lease (#1953: it
    // masks every hover role beneath it). Observational only: never influences arbitration.
    AC_CURSOR_CERT_OWNERSHIP_DRAG_CURSOR_LEASE             = 1u << 17,
};

// The kind of cursor a WIN32-boundary event observed installed. Carried in the
// event's cursor_type field for WIN32 events (UE-boundary events instead carry
// the EMouseCursor::Type there). A single non-terminal WINDOWS/NONE frame
// between two CUSTOM installs is the "one-frame Windows fallback" defect.
enum AcCursorCertWin32Kind {
    AC_CURSOR_CERT_WIN32_KIND_NONE    = 0, // no cursor shown (hidden)
    AC_CURSOR_CERT_WIN32_KIND_WINDOWS = 1, // OS/default arrow or a Windows class cursor
    AC_CURSOR_CERT_WIN32_KIND_CUSTOM  = 2, // a Mattekar-installed hardware cursor handle
};

// One fixed-size, monotonically ordered diagnostic event. Every field is
// fixed-width and naturally aligned so the record is byte-identical on the
// x86 bridge and the x64 UE/runner. Not every field applies to every boundary;
// unused fields are zero. High-rate consecutive-identical platform decisions
// are coalesced into one event with repeat_count and first/last timestamps,
// but coalescing never crosses a change in handle identity, showing state,
// hotspot, cursor type, owner window, phase, or scenario generation.
typedef struct AcCursorCertEvent {
    uint32_t boundary;               // AcCursorCertBoundary
    uint32_t event_flags;            // AcCursorCertEventFlags
    uint32_t scenario_id;
    uint32_t scenario_generation;
    uint32_t sequence;               // per-producer monotonic order
    uint32_t producer;               // AcCursorCertProducer self-stamp
    uint32_t phase;                  // AcCursorCertPhase at emit
    uint32_t repeat_count;           // coalesced consecutive-identical count (>= 1)
    uint64_t timestamp_ns;           // high-resolution monotonic emit time
    uint64_t first_ts_ns;            // first observation in a coalesced run
    uint64_t last_ts_ns;             // last observation in a coalesced run
    uint32_t bridge_epoch;
    uint32_t commit_seq;             // v59 cursor commit sequence
    uint32_t application_generation; // completed final SetCursor application count
    uint32_t input_fence;            // proven legacy-input sequence (0 for client-authored)
    uint32_t source_did;
    uint32_t mode;                   // AcCursorMode
    uint32_t role;                   // AcCursorRole
    uint32_t cursor_flags;           // AcCursorFlags subset observed at this boundary
    int32_t  busy_counter;           // authoritative ClientUISystem::m_cBusy
    uint32_t classification;         // AcCursorClassification
    uint32_t scale_percent;          // Mattekar accessibility bucket (UE/Win32)
    uint32_t dpi;                    // platform DPI bucket (UE/Win32)
    uint32_t cursor_type;            // EMouseCursor::Type (UE) or Win32 type id (WIN32)
    uint32_t ownership_flags;        // reserved ownership sub-flags (additive)
    uint64_t handle_id;              // resolved/installed hardware cursor handle identity
    uint64_t fingerprint;            // WIN32 GetIconInfo stable bitmap+mask hash
    uint64_t owner_window;           // foreground / GCLP_HCURSOR owning window handle
    uint64_t pointer_window;         // window under the pointer
    int32_t  hotspot_x;                // cursor hotspot (UE/WIN32) or pointer screen X (OWNERSHIP)
    int32_t  hotspot_y;                // cursor hotspot (UE/WIN32) or pointer screen Y (OWNERSHIP)
    int32_t  rect_left;              // top-level window rectangle (ownership)
    int32_t  rect_top;
    int32_t  rect_right;
    int32_t  rect_bottom;
    uint32_t slate_hit_path;         // hashed deepest-widget hit path id
    uint32_t capture_owner;          // hashed mouse-capture owner id
    uint32_t viewport_generation;    // game viewport lifetime generation
    uint32_t native_message;         // WM_* for a synthetic or native input event
    uint32_t _reserved[2];
} AcCursorCertEvent;

// Ring status flags. Additive; a reader must ignore bits it does not know.
enum AcCursorCertRingStatus {
    AC_CURSOR_CERT_RING_STATUS_NONE   = 0,
    // A producer has claimed this ring and is its single writer. This is the ONLY
    // way to tell a claimed ring from an untouched one: a freshly claimed ring has
    // write_seq 0 like an empty one, and epoch zero is the ABI's legitimate value
    // for the controller and UE lifetime rings, so neither field can carry the
    // answer. The runner needs it to know whether a producer owns a ring's
    // generation stamp, and the disabled-path proof needs it to state that no
    // producer joined at all.
    AC_CURSOR_CERT_RING_STATUS_JOINED = 1u << 0,
    // Sticky for the mapping lifetime once a producer has claimed this ring. On
    // detach JOINED clears but WAS_JOINED remains, so teardown evidence can prove
    // that a real producer lifetime ended rather than accepting a never-joined ring.
    AC_CURSOR_CERT_RING_STATUS_WAS_JOINED = 1u << 1,
};

// One single-writer bounded ring. The producer publishes an event by filling
// events[write_seq % capacity] and then advancing write_seq. Overflow within a
// single scenario generation is a failure, never lossy sampling.
typedef struct AcCursorCertRing {
    uint32_t producer;      // AcCursorCertProducer identity of the single writer
    uint32_t bridge_epoch;  // epoch this producer ring is bound to (0 = controller/UE lifetime)
    uint32_t write_seq;     // producer publishes after filling events[(write_seq)%capacity]
    uint32_t overflow;      // nonzero once the writer outran capacity within one generation
    uint32_t generation;    // scenario generation the writer is currently stamping
    uint32_t status;        // AcCursorCertRingStatus
    // The AcCursorCertPhase this producer has PROCESSED (read the control record and flushed its
    // terminal coalescing run for) within the ring's current `generation`. Scoped to that
    // generation and reset to IDLE on a generation rollover. The controller waits for every
    // joined ring to reach PHASE_COMPLETE here before snapshotting, which is the airtight form
    // of the terminal-flush settle: it distinguishes a producer that has genuinely processed
    // COMPLETE (its terminal DWELL run is published) from one that simply has not ticked yet --
    // the write_seq-stability heuristic cannot, so a producer stall spanning COMPLETE could
    // otherwise false-pass on a stale settled terminal. (ADR 0024 R2.)
    uint32_t processed_phase;
    uint32_t _reserved[1];
    AcCursorCertEvent events[AC_CURSOR_CERT_RING_CAPACITY];
} AcCursorCertRing;

// Per-producer per-frame journal-cost telemetry (ADR 0024 sec.6, C1d-A). Each producer's
// single writer records, once per frame, the aggregate nanoseconds it spent in its journal path
// that frame, and folds it into these accumulators. The distribution is bucketed against fixed
// boundaries chosen around the ADR budget (p95 <= 0.10 ms with no >= 1 ms outlier); the
// controller applies the pass/fail policy so the budget can move without a producer rebuild.
//
// This is a SEPARATE journal section, deliberately NOT part of the ring header: the reader's
// snapshot rule retries whenever a ring header moves, and a per-frame-incrementing counter in
// the header would make it retry forever while any producer ticks. Its own seqlock (`seq`,
// even->odd->even) lets the x64 controller read the x86 bridge's 64-bit accumulators without a
// torn read. Reset per scenario generation (stamped in `generation`) so at COMPLETE the stats
// cover only the graded generation's frames, never warmup.
#define AC_CURSOR_CERT_COST_BUCKET_COUNT 8u

// Bucket index for a per-frame cost in nanoseconds. Upper bounds (exclusive) for buckets 0..6
// are 10us, 25us, 50us, 100us, 250us, 500us, 1ms; bucket 7 is the >= 1ms outlier bucket. The
// 100us boundary (bucket 3|4 split) is the p95 budget line; bucket 7 is the no-1ms-outlier line.
// Mirrored in tools/harness/cursor_cert.py.
static inline uint32_t AcCursorCert_CostBucket(uint64_t ns) {
    if (ns < 10000ull)   return 0u;
    if (ns < 25000ull)   return 1u;
    if (ns < 50000ull)   return 2u;
    if (ns < 100000ull)  return 3u;
    if (ns < 250000ull)  return 4u;
    if (ns < 500000ull)  return 5u;
    if (ns < 1000000ull) return 6u;
    return 7u;
}

typedef struct AcCursorCertCostStats {
    uint32_t seq;         // seqlock: writer bumps even->odd->even around each update/reset
    uint32_t generation;  // scenario generation these accumulators cover (reset stamps it)
    uint64_t frames;      // per-frame cost samples folded in `generation`
    uint64_t sum_ns;      // sum of per-frame journal cost (mean = sum_ns / frames)
    uint64_t max_ns;      // worst single-frame journal cost seen this generation
    uint32_t buckets[AC_CURSOR_CERT_COST_BUCKET_COUNT]; // per-frame cost distribution
    // The AcCursorCertPhase at which the producer SEALED cost for `generation`: once it folds a
    // frame while the controller is at COMPLETE it stamps COMPLETE here and stops accumulating,
    // so the measured window is bounded to [generation start .. COMPLETE] and cheap post-COMPLETE
    // idle frames cannot dilute the graded p95. 0 = not sealed. The controller waits for this
    // before reading, which also guarantees the final frame was folded. Reset per generation.
    // (ADR 0024 C1d-A, cross-review round 2 finding 3.)
    uint32_t sealed_phase;
    uint32_t _reserved[1];
} AcCursorCertCostStats;

// The runner-written seqlock control record. Readers accept only a matching
// even seq from the current magic/version with a fresh controller heartbeat.
typedef struct AcCursorCertControl {
    uint32_t magic;                // AC_CURSOR_CERT_MAGIC
    uint32_t version;              // AC_CURSOR_CERT_PROTOCOL_VERSION
    uint32_t seq;                  // seqlock; runner writes even -> odd -> even
    uint32_t token_hash;           // non-secret hash of the per-run token
    uint32_t scenario_id;          // active scenario id
    uint32_t scenario_generation;  // active scenario generation
    uint32_t phase;                // AcCursorCertPhase
    uint32_t deadline_ms;          // bounded assertion deadline (monotonic budget)
    uint32_t controller_heartbeat; // increments; a stale value fails closed
    uint32_t active_bridge_epoch;  // epoch owning the live bridge ring
    uint32_t spare_active;         // 0/1: the reload spare is the live bridge ring
    uint32_t producer_count;       // == AC_CURSOR_CERT_PRODUCER_COUNT
    uint32_t ring_capacity;        // == AC_CURSOR_CERT_RING_CAPACITY
    uint32_t event_size;           // == sizeof(AcCursorCertEvent)
    uint32_t _reserved[2];
} AcCursorCertControl;

// The full certification mapping. One instance created by the runner and opened
// read-only by every joined producer/reader.
typedef struct AcCursorCertJournal {
    AcCursorCertControl control;
    AcCursorCertRing rings[AC_CURSOR_CERT_PRODUCER_COUNT];
    // Per-frame journal-cost telemetry, one slot per producer (ADR 0024 C1d-A, protocol v3).
    // Appended after the rings so the ring layout -- and the reader's ring-header-stability
    // rule -- is unchanged; only the total mapping size grows.
    AcCursorCertCostStats costs[AC_CURSOR_CERT_PRODUCER_COUNT];
} AcCursorCertJournal;

typedef struct AcLegacyFrameControl {
    uint32_t magic;
    uint32_t version;
    uint32_t writer_pid;
    uint32_t bridge_epoch;
    uint32_t slot_count;
    uint32_t max_width;
    uint32_t max_height;
    uint32_t max_bytes;
} AcLegacyFrameControl;

typedef struct AcLegacyFrameSlot {
    uint32_t seq;            // seqlock; bridge writes even -> odd -> even
    uint32_t request_seq;
    uint32_t bridge_epoch;
    uint32_t frame_sequence;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t format;
    uint8_t pixels[AC_LEGACY_FRAME_MAX_BYTES];
} AcLegacyFrameSlot;

typedef struct AcLegacyFrameShared {
    AcLegacyFrameControl control;
    AcLegacyFrameSlot slots[AC_LEGACY_FRAME_SLOT_COUNT];
} AcLegacyFrameShared;

// D3DService marker (ADR 0008 B2). One world-anchored marker a Decal plugin created via the
// D3DService COM API; the bridge intercepts that API and mirrors each live marker here. A marker
// is ANCHORED to an object (by AC guid) or to lat/lng/alt coords, optionally ORIENTED toward
// another object/coords (or the camera/player), and drawn as a shape / icon / text / pointer.
// Positions resolve reader-side via the object mirror (guid -> UE actor) + coordinate map.
// All fields 4-byte aligned (x86 == x64). 152 bytes.
enum AcMarkerFlags {
    AC_MK_NONE    = 0,
    AC_MK_VISIBLE = 1u << 0, // the plugin's current visible state (markers toggle on/off)
    AC_MK_TILT    = 1u << 1, // OrientTo* fTilt (allow pitch toward the target, not yaw-only)
    AC_MK_TEXT_3D = 1u << 2, // text marker is Set3DText (world-space) vs Set2DText (billboard)
};
enum AcMarkerAnchor { AC_MK_ANCHOR_NONE = 0, AC_MK_ANCHOR_OBJECT = 1, AC_MK_ANCHOR_COORDS = 2 };
enum AcMarkerOrient { AC_MK_ORIENT_NONE = 0, AC_MK_ORIENT_CAMERA = 1, AC_MK_ORIENT_PLAYER = 2,
                      AC_MK_ORIENT_OBJECT = 3, AC_MK_ORIENT_COORDS = 4 };
enum AcMarkerVisual { AC_MK_VIS_NONE = 0, AC_MK_VIS_SHAPE = 1, AC_MK_VIS_ICON = 2,
                      AC_MK_VIS_TEXT = 3, AC_MK_VIS_POINTER = 4 };
// eShape values (D3DService typelib): matches AcMarker.shape when visual_kind == VIS_SHAPE.
enum AcMarkerShape { AC_SHAPE_HARROW = 0, AC_SHAPE_VARROW = 1, AC_SHAPE_RING = 2,
                     AC_SHAPE_CYLINDER = 3, AC_SHAPE_SPHERE = 4, AC_SHAPE_CUBE = 5,
                     AC_SHAPE_TILTED_CUBE = 6 };

typedef struct AcMarker {
    uint32_t id;            // stable handle (the ID3DObj* low bits) -- reader tracks by this
    uint32_t flags;         // AcMarkerFlags
    uint32_t anchor_kind;   // AcMarkerAnchor
    uint32_t anchor_guid;   // AC object id (ANCHOR_OBJECT)
    AcVec3   anchor_coords; // lat, lng, alt (ANCHOR_COORDS)
    float    anchor_frac;   // fractHeight up the anchor object's height
    AcVec3   anchor_offset; // dx, dy, dz world offset
    uint32_t orient_kind;   // AcMarkerOrient
    uint32_t orient_guid;   // AC object id (ORIENT_OBJECT)
    AcVec3   orient_coords; // lat, lng, alt (ORIENT_COORDS)
    float    orient_frac;   // fractHeight of the orient target
    uint32_t visual_kind;   // AcMarkerVisual
    uint32_t shape;         // AcMarkerShape (VIS_SHAPE) or icon id (VIS_ICON)
    uint32_t color;         // ARGB
    uint32_t color2;        // ARGB (secondary; e.g. text bg / gradient)
    float    scale;         // uniform scale (SetScale)
    char     text[AC_MARKER_TEXT_MAX]; // VIS_TEXT payload (UTF-8, NUL-truncated)
} AcMarker;

// Marker list channel (writer: bridge; reader: UE), ADR 0008 B2. SINGLE-buffered with its own
// seqlock like AcOverlay (bursty, low-rate). The writer publishes the full live set each change;
// the reader copies `count` markers when `seq` changes, then re-checks `seq` for a lap. 16-byte
// header + array.
typedef struct AcMarkers {
    uint32_t seq;        // seqlock (odd = write in progress); also the reader's dirty tick
    uint32_t count;      // number of live markers in markers[]
    uint32_t _reserved[2];
    AcMarker markers[AC_BRIDGE_MAX_MARKERS];
} AcMarkers;

// Scripted-effect play events (v20): the client fires transient particle effects --
// spell cast flashes, projectile trails, impact bursts, torch flickers -- by playing a
// PhysicsScript (0x33 DID) on an object via CPhysicsObj::play_script_internal (RVA
// 0x1117A0; live-verified 2026-07-06, both public overloads funnel through it). The
// bridge hooks it and appends one event per play; UE resolves the script's CreateParticle
// hooks from the datpipe manifest (script_particles.json) and spawns bounded emitters on
// the mirrored actor.
//
// SYNC: append-only ring with a monotonic cursor, single writer (the client's game/render
// thread). The writer stores the event slot FIRST, then publishes it by incrementing
// `seq` (release). A reader keeps its own last-seen seq and consumes events
// [last, seq); if it lags more than AC_BRIDGE_MAX_SCRIPT_EVENTS it resynchronizes to
// seq - MAX (oldest still-valid slot) and accepts the loss -- these are fire-and-forget
// VFX, not state.
#define AC_BRIDGE_MAX_SCRIPT_EVENTS 256u

typedef struct AcScriptEvent {
    uint32_t object_id;  // CPhysicsObj id (0 = not a world-table object; readers drop it)
    uint32_t script_id;  // PhysicsScript DID (0x33......)
} AcScriptEvent;

typedef struct AcScriptEvents {
    uint32_t seq;        // total events ever written; event i lives at events[i % MAX]
    uint32_t _reserved[3];
    AcScriptEvent events[AC_BRIDGE_MAX_SCRIPT_EVENTS];
} AcScriptEvents;

// Player inventory channel (v22): the local player's wielded + contained items,
// read from the client's own CObjectInventory (ACCWeenieObject.objInventory) --
// see re/offsets/inventory-wield.md. This is what makes inventory items ADDRESSABLE
// from the reader side: pack/wielded items are weenie-table-only (they are NOT in
// the physics object table the frame mirrors), but ItemHolder::UseObject resolves
// them by iid, so a reader that knows an item's iid can wield/stow it through the
// existing USE verb (using an inventory weapon wields it; using a wielded one
// stows it -- retail double-click parity).
#define AC_BRIDGE_MAX_INVENTORY 256u

enum AcInventoryFlags {
    AC_INV_NONE      = 0,
    AC_INV_VALID     = 1u << 0, // the player's inventory was read this frame; a
                                // cleared bit means "unknown" (pre-login / fault),
                                // NOT "empty" -- readers must not act on it
    AC_INV_TRUNCATED = 1u << 1, // item count was clamped to MAX_INVENTORY
};

// One inventory item. 16 bytes, align 4 (x86 == x64).
typedef struct AcInventoryItem {
    uint32_t iid;           // item instance id (the USE-verb target)
    uint32_t wield_loc;     // INVENTORY_LOC mask the item is currently wielded at
                            // (from the client's InventoryPlacement list); 0 = not
                            // wielded (in a pack)
    uint32_t item_type;     // ITEM_TYPE mask from the item's weenie (pwd.m_itemType):
                            // 0x1 = melee weapon, 0x100 = missile weapon, 0x8000 =
                            // caster, 0x200 = container...; 0 if the weenie was not
                            // resolvable this frame
    uint32_t container_iid; // owning container: the player iid for top-level pack
                            // items and side packs themselves, a pack's iid for its
                            // contents, 0 for wielded items
} AcInventoryItem;

// Inventory list channel (writer: bridge; reader: UE / harness). SINGLE-buffered
// with its own seqlock like AcMarkers (low-rate; the bridge republishes ONLY when
// the gathered set changes, so `seq` doubles as the reader's dirty tick).
// 16-byte header + array.
typedef struct AcInventory {
    uint32_t seq;        // seqlock (odd = write in progress); bumps only on change
    uint32_t count;      // valid entries in items[]
    uint32_t player_iid; // the player the list belongs to (0 = no player)
    uint32_t flags;      // AcInventoryFlags
    AcInventoryItem items[AC_BRIDGE_MAX_INVENTORY];
} AcInventory;

// Player vitals channel (v23): the local player's three vitals -- health, stamina,
// mana -- each as a (current, buffed maximum) pair, read from the client's own
// quality system (see re/offsets/player-vitals.md). The CURRENT value is the live
// SecondaryAttribute._current_level (drops on damage/drain, rises on heal/recovery);
// the MAX is the client's buffed maximum (its own InqAttribute2nd result), i.e. the
// denominator its native vital bars fill against. This is a PRESENTATION mirror: the
// 32-bit client stays authoritative for the numbers -- the reader (UE) only displays
// them and never writes vitals back.
enum AcVitalsFlags {
    AC_VITALS_NONE  = 0,
    AC_VITALS_VALID = 1u << 0, // the player's vitals were read this frame. A CLEARED bit
                               // means "unknown" (pre-world / char-select / transient
                               // fault) -- it does NOT mean the vitals are zero, so a
                               // reader must present nothing (or a blank HUD) rather than
                               // 0/0 bars while this bit is clear.
};

// One vital as a (current, buffed maximum) pair, in AC vital points.
// 2 x 4 bytes = 8 bytes, align 4 (identical on x86/x64).
typedef struct AcVitalPair {
    uint32_t current; // live current value (SecondaryAttribute._current_level)
    uint32_t max;     // buffed maximum (client InqAttribute2nd); the HUD denominator.
                      // >= current in normal play; a reader must clamp the fill fraction
                      // to [0,1] and guard max == 0 (treat as no valid bar).
} AcVitalPair;

// Vitals channel (writer: bridge; reader: UE / harness). SINGLE-buffered with its own
// seqlock like AcInventory/AcMarkers. The bridge republishes ONLY when a value or the
// valid/player state CHANGES, so `seq` doubles as the reader's dirty tick (an unchanged
// seq means "nothing to re-read"). All fields are 4-byte scalars (align 4; x86 == x64).
// 16-byte header + 3 x 8-byte pairs = 40 bytes.
typedef struct AcVitals {
    uint32_t    seq;        // seqlock (odd = write in progress); bumps only on change
    uint32_t    flags;      // AcVitalsFlags
    uint32_t    player_iid; // the player the vitals belong to (0 = no player)
    uint32_t    _reserved;  // pad to 8-multiple; reserved for future vitals fields
    AcVitalPair health;
    AcVitalPair stamina;
    AcVitalPair mana;
} AcVitals;

// Portal-space / load-handshake state (v27, ADR 0012), client(bridge) -> reader (UE).
// After the server teleports the player, the client emits a load-complete ack (game
// action 0xA1) as soon as ITS local cells resolve -- which is far sooner than UE finishes
// streaming the destination. The bridge intercepts that ack and WITHHOLDS it until UE
// reports it has streamed the destination landblock (AcInput.ue_ready_*), or a wall-clock
// fail-safe fires. While withheld, AC_TP_ACTIVE is set: the server keeps the player in the
// hidden "pink bubble" (movement/combat suppressed) and UE shows the portal-space hold.
// SINGLE-buffered with its own seqlock like AcVitals; the bridge bumps seq only on change.
enum AcTeleportFlags {
    AC_TP_NONE   = 0,
    AC_TP_ACTIVE = 1u << 0, // a transition is in progress (the ack is currently withheld)
    // The CLIENT has left portal space (SmartBox.creature_mode fell): acclient's own portal-space visual
    // is off screen and its exit warp is playing. This is the edge UE must run its exit transition on.
    // NOT the same moment as AC_TP_ACTIVE clearing (the ack replay), which is measurably ~1 s LATER: the
    // client emits its 0xA1 ack about a second AFTER its portal space ends, and the replay trails that.
    // Live trace of a Portal Recall (2026-07-16), ms from teleport start:
    //   +16 CM_ON | +32 UE_HOLD | +1506 ue_ready | +5734 CM_OFF | +6735 client 0xA1 | +6750 REPLAY.
    // So the client's portal space is ~5.7 s of its OWN local work and UE was ready 4.2 s before it ended
    // -- the ack gate was never the constraint here. Revealing on the replay put UE a full second late.
    // A layout-compatible new BIT in the existing flags word, deliberately NOT a protocol bump: a stale
    // bridge simply never sets it. UE runs its fixed timed exit after a bounded destination-ready grace
    // if no fresh native intent arrives while AC_TP_ACTIVE confirms that the bridge owns a live hold.
    AC_TP_CLIENT_EXITED = 1u << 1,
    // CORRECTION (2026-07-17): AC_TP_CLIENT_EXITED's comment above says CM_OFF is when "its exit warp is
    // playing". It is when that warp is HALF OVER. A frame-by-frame video A/B, then two probes, measured
    // acclient's exit as ONE continuous FOV arc through a central singularity, with CM_OFF as its
    // MIDPOINT: a 991 ms collapse INSIDE portal space, the cut at CM_OFF, then a 992 ms world reveal.
    // The edge itself is exact and stays -- it is the correct place for the CUT -- but it must not be
    // used as the START of a transition, which is what put our whole arc a phase late.
    //
    // client_warp below carries the arc itself, so the exit no longer needs to be timed at all.
    // Set while acclient is driving its exit FOV override (SmartBox.m_bUseViewDistance != 0): the
    // RISING edge is the collapse start (the signal ADR 0012 P2 lacked, which is why it settled for
    // CM_OFF), and the falling edge is the honest end of the transition. Layout-compatible, like the bit
    // above: a stale bridge never sets it and UE falls back to its own fixed measured arc.
    AC_TP_CLIENT_WARP = 1u << 2,
    // SmartBox.creature_mode is readable for the current session. CLIENT_PORTAL distinguishes an
    // inbound teleport/login arc (already inside portal space) from logout's otherwise-identical idle
    // warp (still in world space). Both bits are additive; v53 readers must require MODE_VALID before
    // interpreting the level.
    AC_TP_CLIENT_MODE_VALID = 1u << 3,
    AC_TP_CLIENT_PORTAL = 1u << 4,
};

// 8 x 4 bytes = 32 bytes, align 4 (identical on x86/x64).
typedef struct AcTeleport {
    uint32_t seq;            // seqlock (odd = write in progress); also the reader's dirty tick
    uint32_t flags;          // AcTeleportFlags
    uint32_t teleport_seq;   // monotonic; +1 each time a new hold begins. UE edge-detects
                             // this to start a fresh transition (NOT the coordinate jump).
    uint32_t dest_landblock; // destination landblock (high 16 bits of the cell id) UE must
                             // stream before it is "ready"; 0 until known.
    uint32_t dest_cell_id;   // full destination Position.objcell_id (cell index >= 0x100 =>
                             // indoor EnvCell / dungeon; < 0x100 => outdoor).
    uint32_t held_ms;        // how long the ack has been withheld so far (diagnostic).
    // acclient's OWN exit distortion, normalised: 0 = undistorted, 1 = the central singularity.
    // Valid only while AC_TP_CLIENT_WARP is set; 0 otherwise. Read from SmartBox.m_fViewDistFOV (+0xC4),
    // which live-measures IDENTICAL to the projection cotangent acclient binds (not correlated with it --
    // equal, sample for sample), normalised against cot_normal = 1/tan((m_fGameFOV/(aspect-0.1))*0.5).
    // This single value spans BOTH halves of the arc (collapse and world reveal), so a reader that simply
    // follows it is in sync by construction -- no durations, no curve fitting, and immune to the
    // framerate/load variance that makes any fixed duration wrong.
    // Taken from _reserved, so sizeof/layout are UNCHANGED and this is NOT a protocol bump.
    float    client_warp;
    uint32_t _reserved[1];
} AcTeleport;

// Selected-object channel (v28, ADR 0013 Phase 7 UI): the reader-facing mirror of the
// client's current target selection -- the selected object's iid, its name, and the last-known
// health fraction the client pushed for it (Handle_Combat__QueryHealthResponse, RVA 0x16B2A0;
// see re/offsets/ui-semantic-events.md). This is what the native target/selection HUD binds to.
// PRESENTATION mirror: the client stays authoritative; the reader only displays it, never writes
// selection back through this channel (the existing SELECT input verb does that). SINGLE-buffered
// with its own seqlock like AcVitals; the bridge bumps seq only on change.
#define AC_SELECTION_NAME_MAX 64u  // inline UTF-8 name, NUL-terminated (like AcMarker.text)

enum AcSelectionFlags {
    AC_SEL_NONE         = 0,
    AC_SEL_VALID        = 1u << 0, // the selection channel has been populated at least once this
                                   // session. A CLEARED bit means "unknown" (pre-world / fault) --
                                   // it does NOT mean "nothing selected"; a reader shows nothing.
    AC_SEL_HAS_TARGET   = 1u << 1, // selected_iid != 0 (something is selected). Clear WITH VALID
                                   // set is a known, deliberate empty selection (retail deselect).
    AC_SEL_HEALTH_VALID = 1u << 2, // health_fraction carries a real pushed value for selected_iid;
                                   // clear = health not yet received for this target (show no bar).
    // v191 facts about the resolved weenie (selection_use.valid), paired under this seqlock.
    AC_SEL_CAST_STACKED = 1u << 3,
    AC_SEL_CAST_PLAYER_OR_ATTACKABLE = 1u << 4,
    AC_SEL_CAST_PET = 1u << 5,
};

// 16-byte header + 64-byte name = 80 bytes, align 4 (x86 == x64).
typedef struct AcSelection {
    uint32_t seq;             // seqlock (odd = write in progress); bumps only on change
    uint32_t flags;          // AcSelectionFlags
    uint32_t selected_iid;   // currently selected object iid (0 = none)
    float    health_fraction;// last QueryHealthResponse fraction for selected_iid, clamped [0,1];
                             // meaningful only when AC_SEL_HEALTH_VALID is set
    char     name[AC_SELECTION_NAME_MAX]; // selected object's name, UTF-8, NUL-terminated (empty
                             // if unresolved). Display only -- NEVER a parse source.
} AcSelection;

// v183 selection metadata. The AcSelection seqlock covers this appended payload.
typedef struct AcSelectionUse {
    uint32_t valid;       // selected iid resolved to a weenie
    uint32_t item_type;   // ITEM_TYPE mask
    uint32_t useability;  // PublicWeenieDesc::_useability
    uint32_t combat_use;  // PublicWeenieDesc::_combatUse
} AcSelectionUse;

// v186 selected item's mana (#5403). The client's own toolbar asks the server for the mana of a
// selected item the player owns (CM_Item::Event_QueryItemMana) and the answer (game event 0x0264)
// reaches ClientUISystem::Handle_Item_QueryItemManaResponse; the bridge keeps the last answer. The
// AcSelection seqlock covers this appended payload, as it does selection_use.
enum AcSelectionManaFlags {
    AC_SEL_MANA_VALID = 1u << 0, // the last QueryItemManaResponse for item_iid succeeded and
                                 // mana_fraction is its fraction; a failed answer or a new
                                 // selection clears it
};

typedef struct AcSelectionMana {
    uint32_t flags;         // AcSelectionManaFlags
    uint32_t item_iid;      // the item the answer was for (the selected iid when VALID, else 0)
    float    mana_fraction; // the answer's fraction, clamped [0,1]; meaningful only when VALID
    uint32_t reserved;
} AcSelectionMana;

// Semantic UI-event ring (v28+, ADR 0013 Phase 7 UI): game-event records mirrored from the
// client's notification handlers (re/offsets/ui-semantic-events.md). Physical combat uses typed
// HandleAttacker/DefenderNotificationEvent records. ACE emits spell-projectile damage only as a
// canonical F7E0 Magic message, so that narrow grammar is decoded at Handle_TextboxString.
// Retail's otherwise-omitted lethal row arrives as tagged verbatim prose from the verified
// HandleVictimNotificationEvent path; it is carried but never parsed for semantics. The appraisal receive
// (CM_Examine::SendNotice_SetAppraiseInfo @ 0x2B05B0) populate it. Structured speech receive
// leaves populate chat events (v30).
//
// SYNC: append-only ring with a monotonic cursor, single writer (the client's game thread),
// exactly like AcScriptEvents -- store the slot FIRST, then publish by incrementing `seq`
// (release). A reader keeps its own last-seen seq and consumes events [last, seq); if it lags
// more than AC_BRIDGE_MAX_UI_EVENTS it resynchronizes to seq - MAX (oldest still-valid slot) and
// accepts the loss.
#define AC_BRIDGE_MAX_UI_EVENTS 256u
#define AC_UI_NAME_MAX          40u  // inline UTF-8 name in a combat record, NUL-terminated
#define AC_UI_COMBAT_TEXT_MAX 2048u  // optional verbatim retail prose: victim/death, or a resist (v109: was 120)
#define AC_UI_CHAT_NAME_MAX     40u
#define AC_UI_CHAT_TEXT_MAX   2048u  // v109: was 128
#define AC_UI_SYSTEM_TEXT_MAX 2048u  // v105: UTF-8, NUL-terminated, cut on a code-point boundary (v109: was 176)

enum AcUiEventType {
    AC_UI_EVENT_NONE      = 0,
    AC_UI_EVENT_COMBAT    = 1, // attacker/defender/evasion notification -> AcUiCombat
    AC_UI_EVENT_APPRAISAL = 2, // SetAppraiseInfo receive -> structured AcUiAppraisal
    AC_UI_EVENT_CHAT      = 3, // structured speech/direct-speech receive -> AcUiChat
    AC_UI_EVENT_SYSTEM_TEXT = 4, // v105: a line the client itself shows (AddTextToScroll) -> AcUiSystemText
    AC_UI_EVENT_VITAL_CHANGE = 5, // v126: a heal, restore or periodic tick ACE reports only as text -> AcUiVitalChange
};

enum AcUiChatFlags {
    AC_UI_CHAT_NONE   = 0,
    AC_UI_CHAT_DIRECT = 1u << 0,
    AC_UI_CHAT_SECRET = 1u << 1,
};

typedef struct AcUiChat {
    uint32_t sender_iid;
    uint32_t target_iid;
    uint32_t chat_type;
    uint32_t secret_flags;
    char     sender_name[AC_UI_CHAT_NAME_MAX];
    char     text[AC_UI_CHAT_TEXT_MAX];  // v109: UTF-8 (the server's Windows-1252 converted), NUL-terminated,
                                         // cut before a character that would not fit whole; name likewise
} AcUiChat;

// v105: ClientSystem::AddTextToScroll (RVA 0x1649F0), the one sink every line the client shows passes
// through, in the game's own composed words (re/offsets/chat.md). v105 published the system chat types
// (ACE names: 0 Broadcast, 5 System, 7 Magic, 0x0D Advancement, 0x14 WorldBroadcast, 0x17 Recall, 0x18 Craft,
// 0x19 Salvaging, and 0x1A, the transient type retail also shows centre-screen). v108 adds 4 OutgoingTell,
// 8-0x0B the channels and social channels, 0x0C Emote, 0x0E Abuse, 0x0F Help, 0x10 Appraisal,
// 0x11 Spellcasting, 0x12 Allegiance, 0x13 Fellowship, and the rooms 0x1B General, 0x1C Trade, 0x1D LFG,
// 0x1E Roleplay, 0x1F AdminTell, 0x20 Society and 0x21 the allegiance room; a room line's speaker link
// markup is stripped to the shown name. Speech and tells (their own AC_UI_EVENT_CHAT record, including every
// line the client prints inside that speech call) are left out, and a Magic line the combat parser already
// turned into a combat record is not repeated. v109 adds the combat types 0x06 Combat, 0x15 CombatEnemy and
// 0x16 CombatSelf, except that no line of any type the client prints inside a hooked combat notification
// handler (attacker, defender, both evasions, victim/killer) is published: that call's AC_UI_EVENT_COMBAT
// record already carries it. Display text only: never parse it back into semantics. #4694: the exception is
// retail's Olthoi garble -- when the line a speech or tell call prints is "<name> <random words>" in place of
// the words the server sent (re/offsets/chat.md "Speaker markers"), that line publishes here in the call's
// type (0x02 speech, 0x03 tell, or whatever type the call carried) with AC_UI_SYSTEM_TEXT_SPEAKER, instead of
// the call's AC_UI_EVENT_CHAT record. A chat record's sender_name never carries retail's trailing '^'/'&' marker.
// ev.flags carries AcUiSystemTextFlags.
enum AcUiSystemTextFlags {
    AC_UI_SYSTEM_TEXT_NONE   = 0,
    // chat_type 0x1A (Transient): retail also shows the line centre-screen (gmSpewBoxUI).
    AC_UI_SYSTEM_TEXT_SCREEN = 1u << 0,
    // v118: the line names a speaker in retail's link markup (a room line); the speaker_* fields hold it
    // (v120: with the real sender id). v124: also an emote line (0x0C): its actor, the line's leading name.
    // Never set together with AC_UI_SYSTEM_TEXT_SCREEN.
    AC_UI_SYSTEM_TEXT_SPEAKER = 1u << 1,
};

typedef struct AcUiSystemText {
    uint32_t chat_type;  // retail's chat type, as the client passed it
    uint32_t _reserved;
    char     text[AC_UI_SYSTEM_TEXT_MAX];
    // v118, valid only under AC_UI_SYSTEM_TEXT_SPEAKER: the first complete "<Tell:IIDString:<iid>:<name>>"
    // tag. speaker_iid is the tag's iid; v120: when the tag carries 0 (live, every room line does) and the line
    // was printed inside the client's room receive (OnSendToRoom) for that same sender name, it is the real
    // sender id the client was handed, so a nonzero speaker_iid names a selectable object. 0 still means
    // unknown (the hook is off, or the names differ). speaker_offset/speaker_length are the shown name's UTF-8 byte
    // span in text (markup already stripped); speaker_name is the tag's payload name, UTF-8, NUL-terminated --
    // #2349: or, when that payload is an unformatted template (holds a '%', as retail's Audit channel lines
    // carry "%s"), the shown name; a link whose shown name is a template too names no speaker. Never a template.
    // v124: an emote line carries no link; its speaker is the actor retail's emote handler (HearEmote) was handed,
    // when the line starts with that name: offset 0, the name's length, the actor's id (nonzero) and name.
    uint32_t speaker_iid;
    uint16_t speaker_offset;
    uint16_t speaker_length;
    char     speaker_name[AC_UI_CHAT_NAME_MAX];
} AcUiSystemText;

enum AcUiCombatFlags {
    AC_UI_COMBAT_NONE     = 0,
    AC_UI_COMBAT_OUTGOING = 1u << 0, // YOU hit the other party (attacker notification). Clear =
                                     // the other party hit YOU (defender notification).
    AC_UI_COMBAT_CRITICAL = 1u << 1, // critical hit.
    AC_UI_COMBAT_EVASION  = 1u << 2, // the attack was evaded: no damage; damage_type / amount /
                                     // health_fraction / hit_part are absent (zeroed).
    AC_UI_COMBAT_TEXT     = 1u << 3, // `text` is the client's verbatim victim prose; the
                                     // structured damage fields are absent. v109: OUTGOING is
                                     // set for the killer's line only, clear for the victim's.
                                     // With EVASION it is a resisted spell's line ("You resist
                                     // the spell cast by X"; v114, #2174).
    // v126 (#2376): the amount came out of stamina / mana, not health -- a magic drain line ("With
    // Stamina Bolt I you drain 12 points of stamina from X.", "X casts Mana Bolt I and drains 8 points
    // of your mana."). Neither set: health. Never both; only on a magic-parse record.
    AC_UI_COMBAT_STAMINA  = 1u << 4,
    AC_UI_COMBAT_MANA     = 1u << 5,
};

// Attack-condition bits of a hit (v110, #2097): the low bits of the __int64 conditions argument of
// HandleAttackerNotificationEvent 0x16C160 / HandleDefenderNotificationEvent 0x16D670 (ACE's
// AttackConditions). Retail prints the words inside the same hit line (re/offsets/chat.md).
enum AcUiCombatConditions {
    AC_UI_COMBAT_CONDITION_NONE                  = 0,
    AC_UI_COMBAT_CONDITION_CRITICAL_PROTECTION   = 1u << 0, // the defender's augmentation avoided a crit
    AC_UI_COMBAT_CONDITION_RECKLESSNESS          = 1u << 1,
    AC_UI_COMBAT_CONDITION_SNEAK_ATTACK          = 1u << 2,
    AC_UI_COMBAT_CONDITION_OVERPOWER             = 1u << 3,
};
#define AC_UI_COMBAT_CONDITION_MASK 0xFu

// Combat notification record. `name` is the OTHER party's name (the target when OUTGOING, the
// attacker otherwise): the client hands the handler a PStringBase<char>* read at (*arg)+0x14
// (re/offsets/ui-semantic-events.md); here it is already the resolved bytes. For COMBAT_TEXT, text
// is the retail-composed sentence unpacked from HandleVictimNotificationEvent (or, with EVASION, a
// resisted spell's Magic line) and the structured fields/name are absent. 24 + 40 + 2048 = 2112 bytes (v109; 184 before).
typedef struct AcUiCombat {
    uint32_t other_iid;       // OTHER party's iid if resolvable; 0 -- the notification handlers
                              // pass a NAME, not an iid (P0). A reader needing the iid pairs this
                              // with AcSelection for the current target. v129 (#2409): set on your
                              // spell hit (Magic line) and on the killer's line (COMBAT_TEXT |
                              // OUTGOING) when the spell projectile that struck named it; 0 for a
                              // melee kill or a line whose projectile never came.
    uint32_t damage_type;     // DAMAGE_TYPE mask (0 for evasion / unknown). v129: a Magic line's
                              // is the type its verb names (0 for an untyped "hit" or a drain).
    int32_t  amount;          // hp removed by this hit (magnitude); 0 for evasion
    float    health_fraction; // php: fraction of the OTHER party's MAX health this hit removed,
                              // clamped [0,1]; 0 for evasion
    int32_t  hit_part;        // struck body-part index (defender notification only); -1 if absent
    uint32_t attack_conditions; // v110: AcUiCombatConditions bits of the hit (the handler's own
                                // conditions argument); 0 = none (and from a pre-v110 writer)
    char     name[AC_UI_NAME_MAX]; // other party's name, UTF-8, NUL-terminated. Display only.
    char     text[AC_UI_COMBAT_TEXT_MAX]; // verbatim retail prose with AC_UI_COMBAT_TEXT
} AcUiCombat;

// v126 (#2341 S3): which vital an AcUiVitalChange moved.
enum AcUiVital {
    AC_UI_VITAL_HEALTH  = 1,
    AC_UI_VITAL_STAMINA = 2,
    AC_UI_VITAL_MANA    = 3,
};

// v126: ev.flags of an AC_UI_EVENT_VITAL_CHANGE record.
enum AcUiVitalChangeFlags {
    AC_UI_VITAL_CHANGE_NONE     = 0,
    AC_UI_VITAL_CHANGE_OUTGOING = 1u << 0, // YOU changed the other party's vital (name is theirs). Clear =
                                           // your own vital changed (name is the healer/caster, or empty).
    AC_UI_VITAL_CHANGE_RESTORE  = 1u << 1, // the vital went up (a heal). Clear = it went down.
    AC_UI_VITAL_CHANGE_PERIODIC = 1u << 2, // a periodic tick (a DoT or a HoT), not a one-off change.
    AC_UI_VITAL_CHANGE_CRITICAL = 1u << 3, // a healing kit's critical heal ("You expertly heal ...").
};

// v126 (#2341 S3, ADR 0013 amendment): a vital change ACE delivers to the client only as text -- spell
// restores and self drains, healing kits, food and potions, vital transfers, and periodic healing and
// damage ticks both ways. ACE sends no typed event for any of them, so the bridge parses ACE's canonical
// sentences at the already-hooked TextboxString receive (bridge/src/vital_text.h; the grammar of record is
// re/offsets/ui-semantic-events.md "Text-only combat channels"). A line the magic combat parse takes stays a
// combat record; a parsed line still publishes as system text, so Chat is unchanged. Not a combat record:
// a heal is never mistaken for a hit. 4 + 4 + 40 = 48 bytes, inside the 2112-byte union.
typedef struct AcUiVitalChange {
    uint32_t vital;   // AcUiVital
    int32_t  amount;  // magnitude, >= 0 (the direction is AC_UI_VITAL_CHANGE_RESTORE)
    char     name[AC_UI_NAME_MAX]; // the other party, UTF-8, NUL-terminated: the target when OUTGOING; else
                                   // the healer or caster when the line names one, empty for your own heal,
                                   // an item or a periodic tick. Display only.
} AcUiVitalChange;

// Presence bits for AcUiAppraisal. A property can legitimately be zero, so readers MUST use these
// flags rather than treating a zero value as absent. AC_APPRAISAL_SUCCESS mirrors the client's
// appraisal success_flag; the remaining bits say which optional semantic fields were decoded.
enum AcUiAppraisalFlags {
    AC_APPRAISAL_NONE               = 0,
    AC_APPRAISAL_SUCCESS            = 1u << 0,
    AC_APPRAISAL_HAS_NAME           = 1u << 1,
    AC_APPRAISAL_HAS_ITEM_TYPE      = 1u << 2,
    AC_APPRAISAL_HAS_VALUE          = 1u << 3,
    AC_APPRAISAL_HAS_ENCUMBRANCE    = 1u << 4,
    AC_APPRAISAL_HAS_WORKMANSHIP    = 1u << 5,
    AC_APPRAISAL_HAS_ARMOR_LEVEL    = 1u << 6,
    AC_APPRAISAL_HAS_ARMOR          = 1u << 7,
    AC_APPRAISAL_HAS_WEAPON         = 1u << 8,
    AC_APPRAISAL_HAS_CREATURE       = 1u << 9,
    AC_APPRAISAL_HAS_WEAPON_DEFENSE = 1u << 10,
    AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES = 1u << 11,
    AC_APPRAISAL_HAS_LEVEL          = 1u << 12, // v145: creature_level
    AC_APPRAISAL_HAS_EXAMINE_TEXT   = 1u << 13, // v156: examine_text holds examine_count entries
    AC_APPRAISAL_EXAMINE_TRUNCATED  = 1u << 14, // v156: the panel wrote more than examine_text holds
};

// v156 (#3804): what an examine_text entry is. The headline kinds are the text fields retail's
// CharExamineUI (title, heritage, profession, PK status, allegiance name) and CreatureExamineUI (creature
// type) set; a LINE is one BasicCreatureExamineUI::AddLineToMiscInfo row, a label and a value, in the
// panel's order (an empty label and value is retail's blank spacer row).
enum AcUiExamineEntryKind {
    AC_UI_EXAMINE_TITLE      = 1, // the panel title: the rank title and name (string 0x34 or the name)
    AC_UI_EXAMINE_HERITAGE   = 2, // "Male Sho"
    AC_UI_EXAMINE_PROFESSION = 3, // "Life Caster" (int 0x105) or string 5 (an NPC's "Herald")
    AC_UI_EXAMINE_PK_STATUS  = 4, // "Non-Player Killer", "Player Killer", "Player Killer Lite"
    AC_UI_EXAMINE_ALLEGIANCE = 5, // the allegiance name, for a sworn character
    AC_UI_EXAMINE_SPECIES    = 6, // a creature's type ("Drudge")
    AC_UI_EXAMINE_LINE       = 7, // one misc-info row: label and value
};

// v156: an entry's tone, the flag retail passes AddLineToMiscInfo (it colors the row). Nonzero only on the
// Society row: 1 when the examined character is in your society, 2 when in a rival one.
enum AcUiExamineTone {
    AC_UI_EXAMINE_TONE_PLAIN         = 0,
    AC_UI_EXAMINE_TONE_OWN_SOCIETY   = 1,
    AC_UI_EXAMINE_TONE_RIVAL_SOCIETY = 2,
};

// v156: examine_text's capacity. Entries are packed back to back: kind (uint8), tone (uint8), the label
// (UTF-8, NUL-terminated; empty for a headline kind), the value (UTF-8, NUL-terminated). examine_bytes
// says how many bytes they use; an entry that would not fit whole is left out and sets
// AC_APPRAISAL_EXAMINE_TRUNCATED.
#define AC_UI_EXAMINE_TEXT_MAX 1880u

#define AC_UI_APPRAISAL_NAME_MAX 64u

// Semantic order for AcUiAppraisal::armor_mods, matching the client's own ArmorProfile
// layout exactly -- the bridge copies the eight floats straight through.
//
// This comment previously claimed the client stores nether before electric and that the
// bridge normalized the tail. That was wrong, and the "normalization" transposed the two.
// ADR 0017 P9b0 proved the raw order against the client's own examine panel on two items
// whose electric and nether values differ; see re/offsets/item-detail-appraisal.md.
enum AcUiArmorModIndex {
    AC_UI_ARMOR_MOD_SLASH    = 0,
    AC_UI_ARMOR_MOD_PIERCE   = 1,
    AC_UI_ARMOR_MOD_BLUDGEON = 2,
    AC_UI_ARMOR_MOD_COLD     = 3,
    AC_UI_ARMOR_MOD_FIRE     = 4,
    AC_UI_ARMOR_MOD_ACID     = 5,
    AC_UI_ARMOR_MOD_ELECTRIC = 6,
    AC_UI_ARMOR_MOD_NETHER   = 7,
    AC_UI_ARMOR_MOD_COUNT    = 8,
};

// Structured appraisal receive (v29). CM_Examine::SendNotice_SetAppraiseInfo hands the bridge an
// AppraisalProfile whose typed property tables and armor/weapon/creature profiles remain valid for
// the duration of the hook. The bridge copies this POD summary synchronously under SEH, before the
// client frees the profile. Values are semantic fields from the profile -- never parsed panel text;
// v156's examine_text is the panel's own words, carried for display and never parsed for values.
// `name` is resolved from the iid's live weenie so an event remains self-contained if selection
// changes before UE consumes it. See re/offsets/ui-semantic-events.md.
typedef struct AcUiAppraisal {
    uint32_t iid;
    uint32_t flags;             // AcUiAppraisalFlags
    uint32_t item_type;         // ITEM_TYPE mask; meaningful with HAS_ITEM_TYPE
    int32_t  value;             // PropertyInt::Value
    int32_t  encumbrance;       // PropertyInt::EncumbranceVal (burden)
    int32_t  workmanship;       // PropertyInt::ItemWorkmanship
    int32_t  armor_level;       // PropertyInt::ArmorLevel
    uint32_t damage_type;       // WeaponProfile DAMAGE_TYPE mask
    uint32_t weapon_skill;      // WeaponProfile skill id
    int32_t  weapon_damage;     // WeaponProfile max damage
    int32_t  weapon_time;       // WeaponProfile speed/time
    float    damage_variance;   // WeaponProfile damage variance
    float    damage_mod;        // WeaponProfile damage modifier
    float    weapon_offense;    // WeaponProfile attack modifier
    float    weapon_defense;    // PropertyFloat::WeaponDefense
    uint32_t creature_health;
    uint32_t creature_health_max;
    uint32_t creature_stamina;
    uint32_t creature_stamina_max;
    uint32_t creature_mana;
    uint32_t creature_mana_max;
    float    armor_mods[AC_UI_ARMOR_MOD_COUNT]; // indexed by AcUiArmorModIndex
    char     name[AC_UI_APPRAISAL_NAME_MAX]; // UTF-8, NUL-terminated; display only
    uint32_t _reserved;
    // v121: effective attributes, gated by HAS_CREATURE_ATTRIBUTES.
    // Zero means unavailable, matching retail InqAttribute; show that row as retail's "???" (#2283).
    uint32_t creature_strength;
    uint32_t creature_endurance;
    uint32_t creature_coordination;
    uint32_t creature_quickness;
    uint32_t creature_focus;
    uint32_t creature_self;
    // v145: PropertyInt::Level, gated by HAS_LEVEL (the server sends it for creatures and players).
    int32_t  creature_level;
    // v156 (#3804): the words retail's player or creature examine panel set for this appraisal, gated by
    // HAS_EXAMINE_TEXT (an item's panel sets none). Display only: the client's own text, in its order.
    uint32_t examine_count; // entries packed in examine_text
    uint32_t examine_bytes; // bytes of examine_text they use
    char     examine_text[AC_UI_EXAMINE_TEXT_MAX];
} AcUiAppraisal;

// One UI event, discriminated by `type`. Fixed 2120 bytes (v109; 192 before), align 4 (x86 == x64) so the
// Python mirror parses a constant record stride regardless of variant. The union is sized by its largest
// member, AcUiCombat.
typedef struct AcUiEvent {
    uint32_t type;   // AcUiEventType
    uint32_t flags;  // AcUiCombatFlags for COMBAT; AcUiSystemTextFlags for SYSTEM_TEXT;
                     // AcUiVitalChangeFlags for VITAL_CHANGE; 0 otherwise
    union {
        AcUiCombat    combat;    // AC_UI_EVENT_COMBAT
        AcUiAppraisal appraisal; // AC_UI_EVENT_APPRAISAL
        AcUiChat      chat;      // AC_UI_EVENT_CHAT
        AcUiSystemText system_text; // AC_UI_EVENT_SYSTEM_TEXT (v105)
        AcUiVitalChange vital_change; // AC_UI_EVENT_VITAL_CHANGE (v126)
        uint8_t       raw[2112];
    } u;
} AcUiEvent;

typedef struct AcUiEvents {
    uint32_t  seq;          // total events ever written; event i lives at events[i % MAX]
    uint32_t  _reserved[3];
    AcUiEvent events[AC_BRIDGE_MAX_UI_EVENTS];
} AcUiEvents;

// Mutually exclusive retail combat-panel presentation. Melee and missile share
// gmCombatUI but remain distinct semantic children here; magic uses
// gmSpellcastingUI. combat_mode is retained alongside this normalized value so
// readers can diagnose future/unknown client modes without inferring equipment.
enum AcActionBarPresentation {
    AC_ACTION_BAR_PRESENTATION_NONE    = 0,
    AC_ACTION_BAR_PRESENTATION_MELEE   = 1,
    AC_ACTION_BAR_PRESENTATION_MISSILE = 2,
    AC_ACTION_BAR_PRESENTATION_SPELL   = 3,
};

// VALID: the panel, combat mode and presentation read. COMBAT_VALID and SPELLS_VALID each say
// whether that part read, independently (v158, #3990): a VALID bar may carry either, both or
// neither. Without SPELLS_VALID the spell fields (active_tab, tab_count, spell_count,
// source_spell_count, tabs, spells) and TRUNCATED are zero; without COMBAT_VALID, combat is.
enum AcActionBarFlags {
    AC_ACTION_BAR_NONE         = 0,
    AC_ACTION_BAR_VALID        = 1u << 0,
    AC_ACTION_BAR_TRUNCATED    = 1u << 1,
    AC_ACTION_BAR_SPELLS_VALID = 1u << 2,
    AC_ACTION_BAR_COMBAT_VALID = 1u << 3,
};

enum AcCombatBarFlags {
    AC_COMBAT_BAR_NONE               = 0,
    AC_COMBAT_BAR_BUILDING           = 1u << 0,
    AC_COMBAT_BAR_ATTACK_IN_PROGRESS = 1u << 1,
    AC_COMBAT_BAR_SERVER_PENDING     = 1u << 2,
    AC_COMBAT_BAR_REQUEST_HELD       = 1u << 3,
    AC_COMBAT_BAR_REPEATING          = 1u << 4,
    AC_COMBAT_BAR_AUTOMATIC          = 1u << 5,
    AC_COMBAT_BAR_QUEUED             = 1u << 6,
    AC_COMBAT_BAR_AUTO_REPEAT_OPTION = 1u << 7,
    AC_COMBAT_BAR_USE_CHARGE_OPTION  = 1u << 8,
};

enum AcPowerBarMode {
    AC_POWER_BAR_UNDEFINED       = 0,
    AC_POWER_BAR_COMBAT          = 1,
    AC_POWER_BAR_ADVANCED_COMBAT = 2,
    AC_POWER_BAR_JUMP            = 3,
    AC_POWER_BAR_DDD             = 4,
};

// Combat validates a concrete attack height; jumping has no attack-height semantic and the
// client may legitimately leave requestedAttackHeight at UNDEF before combat is first entered.
static inline int AcBridge_IsValidCombatAttackHeight(
    uint32_t attack_height, uint32_t power_bar_mode) {
    return (attack_height >= AC_ATK_HEIGHT_HIGH && attack_height <= AC_ATK_HEIGHT_LOW)
        || (power_bar_mode == AC_POWER_BAR_JUMP && attack_height == AC_ATK_HEIGHT_UNDEF);
}

// Client-authored gmCombatUI state (v35; PBM_JUMP admitted in v89). Valid only when the
// parent has AC_ACTION_BAR_COMBAT_VALID. The presentation decides the semantic power labels:
// MELEE = Strength/Speed, MISSILE = Accuracy/Speed; PBM_JUMP is the authoritative jump bar.
// No attack or jump result is calculated here.
typedef struct AcCombatBar {
    uint32_t flags;            // AcCombatBarFlags
    uint32_t attack_height;    // AcAttackHeight (1/2/3; UNDEF is valid for PBM_JUMP)
    uint32_t power_bar_mode;   // AcPowerBarMode; published modes are 0..3 (DDD is unsupported)
    uint32_t _reserved;
    float desired_power;       // client UI slider [0,1]
    float charge_power;        // latest client power-meter level [0,1]
    float requested_power;     // client's current attack request [0,1]
    float queued_power;        // queued-after-response power [0,1]
} AcCombatBar;

enum AcActionBarSpellFlags {
    AC_ACTION_SPELL_NONE                  = 0,
    AC_ACTION_SPELL_METADATA_VALID        = 1u << 0,
    AC_ACTION_SPELL_COOLDOWN_ACTIVE       = 1u << 1,
    AC_ACTION_SPELL_NAME_TRUNCATED        = 1u << 2,
    AC_ACTION_SPELL_DESCRIPTION_TRUNCATED = 1u << 3,
};

// One tab's range in AcActionBar::spells. copied_count can be below source_count
// only when the parent TRUNCATED flag is set. selected_spell_id is the retail
// SpellCastSubMenu selection and may be zero even when the tab has favorites.
typedef struct AcActionBarTab {
    uint32_t first_spell;
    uint32_t copied_count;
    uint32_t source_count;
    uint32_t selected_spell_id;
} AcActionBarTab;

// One ordered favorite. Strings are decoded client PString bytes, bounded and
// NUL-terminated. icon_id is the real 0x06 DAT texture DID resolved offline by
// the generated spell-icon manifest; the bridge never invents an asset name.
typedef struct AcActionBarSpell {
    uint32_t spell_id;
    uint32_t icon_id;
    uint32_t icon_power_level;    // exact retail composite background selector (v34)
    uint32_t flags;               // AcActionBarSpellFlags
    uint32_t school;
    uint32_t category;
    uint32_t bitfield;
    uint32_t target_type;
    int32_t  base_mana;
    int32_t  power;
    int32_t  display_order;
    float    recovery_interval;
    float    cooldown_duration;
    float    cooldown_remaining;  // clamped >= 0 at capture time
    char     name[AC_ACTION_BAR_SPELL_NAME_MAX];
    char     description[AC_ACTION_BAR_SPELL_DESC_MAX];
} AcActionBarSpell;

// Independently seqlocked, publish-on-change channel appended in v33 and extended
// with the combat child in the version-namespaced v35 layout. Keeping it
// outside AcBridgeFrame preserves every v32 offset and avoids duplicating a large,
// slowly changing UI payload in both world buffers.
typedef struct AcActionBar {
    uint32_t seq;                  // seqlock (odd = write in progress)
    uint32_t flags;                // AcActionBarFlags
    uint32_t combat_mode;          // retail COMBAT_MODE: 1/2/4/8
    uint32_t presentation;         // AcActionBarPresentation
    uint32_t active_tab;           // 0..7 when SPELLS_VALID
    uint32_t tab_count;            // AC_ACTION_BAR_TAB_COUNT when SPELLS_VALID
    uint32_t spell_count;          // copied entries in spells[]
    uint32_t source_spell_count;   // full validated favorite count across all tabs
    AcCombatBar     combat;         // client-authored melee/missile state when COMBAT_VALID
    AcActionBarTab   tabs[AC_ACTION_BAR_TAB_COUNT];
    AcActionBarSpell spells[AC_ACTION_BAR_MAX_SPELLS];
} AcActionBar;

// Native inventory and item-management foundation (ADR 0017, protocol v41).
// The v22 AcInventory block remains at its original offset for diagnostics. This
// exact-schema extension is appended after every v40 field and is independently
// directory-checked before a reader touches any channel.
#define AC_INVENTORY_EXTENSION_MAGIC 0x49373141u /* 'A17I' */
#define AC_INVENTORY_EXTENSION_SCHEMA 1u
#define AC_INVENTORY_SNAPSHOT_SCHEMA 1u
#define AC_EXTERNAL_SNAPSHOT_SCHEMA 2u
#define AC_VENDOR_SNAPSHOT_SCHEMA 2u
/* v60 (ADR 0017 P9b1) defines the record's slot map, spell list, and presence mask
   for the first time. Schema 1 was declared but never written by any producer, so
   there is no compatibility obligation. See docs/item-detail-channel.md. */
#define AC_ITEM_DETAIL_SCHEMA 2u
#define AC_INVENTORY_MAILBOX_SCHEMA 2u
#define AC_INVENTORY_RESULT_SCHEMA 1u

#define AC_INVENTORY_NAME_MAX 64u
#define AC_INVENTORY_MAX_NODES 2304u
#define AC_INVENTORY_MAX_DEPTH 16u
#define AC_EXTERNAL_MAX_DIRECT 512u
#define AC_EXTERNAL_MAX_NODES 4096u
#define AC_VENDOR_NAME_MAX 64u
#define AC_VENDOR_MAX_ITEMS 4096u
#define AC_ITEM_DETAIL_MAX 256u
#define AC_ITEM_DETAIL_TEXT_MAX 512u
#define AC_ITEM_DETAIL_VALUE_COUNT 20u
#define AC_ITEM_DETAIL_MAX_SPELLS 64u
#define AC_INVENTORY_RESULT_MAX 64u

// Inventory operation sequence numbers reserve zero as the unpublished value.
// These helpers define arithmetic on the resulting 1..UINT32_MAX ring. Keep
// result retention and every reader on this arithmetic; ordinary uint32_t
// subtraction is off by one when a sequence crosses UINT32_MAX -> 1.
static inline uint32_t AcBridge_InventorySeqNext(uint32_t value) {
    ++value;
    return value != 0u ? value : 1u;
}

static inline uint32_t AcBridge_InventorySeqPrevious(uint32_t value) {
    return value == 1u ? UINT32_MAX : value - 1u;
}

static inline uint32_t AcBridge_InventorySeqDistance(uint32_t from, uint32_t to) {
    if (from == 0u) return to;
    return to >= from ? to - from : (UINT32_MAX - from) + to;
}
// v86: raised 24->32 MiB for the paired native occupied-particle snapshots.
// The region is page-file-backed (sized by sizeof(AcBridgeShared), not this
// constant) and maps fine in the 32-bit client's 2 GiB space. This stays a guardrail
// against runaway growth -- only the static_assert below references it.
#define AC_BRIDGE_MAX_BYTES (32u * 1024u * 1024u)

enum AcInventorySnapshotFlags {
    AC_INVENTORY_SNAPSHOT_NONE = 0,
    AC_INVENTORY_SNAPSHOT_VALID = 1u << 0,
    AC_INVENTORY_SNAPSHOT_COMPLETE = 1u << 1,
    AC_INVENTORY_SNAPSHOT_OVERFLOW = 1u << 2,
    AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH = 1u << 3,
    AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE = 1u << 4,
    // v102, player inventory snapshot only (external-container readers reject
    // them): the header's heritage_group / aetheria_bitfield hold the client's
    // values. Without the bit the field is 0 and means unknown, never "none".
    AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN = 1u << 5,
    AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN = 1u << 6,
    // v199, player inventory snapshot only, as above: the header's gender /
    // player_killer_status hold the player's own values, each behind its bit.
    AC_INVENTORY_SNAPSHOT_GENDER_KNOWN = 1u << 7,
    AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN = 1u << 8,
};

// v199: the player's PK status as retail's character panels name it ("Non-Player
// Killer", "Player Killer", "Player Killer Lite"); 0 only while unknown.
enum AcPlayerKillerStatus {
    AC_PLAYER_KILLER_STATUS_UNKNOWN = 0,
    AC_PLAYER_KILLER_STATUS_NON_PLAYER_KILLER = 1,
    AC_PLAYER_KILLER_STATUS_PLAYER_KILLER = 2,
    AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE = 3,
};

enum AcInventoryNodeMetadataFlags {
    AC_INVENTORY_META_NONE = 0,
    AC_INVENTORY_META_NAME = 1u << 0,
    AC_INVENTORY_META_WIELD = 1u << 1,
    AC_INVENTORY_META_CAPACITY = 1u << 2,
    AC_INVENTORY_META_STACK = 1u << 3,
    AC_INVENTORY_META_BURDEN_VALUE = 1u << 4,
    AC_INVENTORY_META_MATERIAL_WORKMANSHIP = 1u << 5,
    AC_INVENTORY_META_ICONS = 1u << 6,
    AC_INVENTORY_META_ACTIONS = 1u << 7,
    AC_INVENTORY_META_RARITY = 1u << 8,
    // v104: structure / max_structure hold the client's PublicWeenieDesc
    // _structure / _maxStructure (a salvage bag's units, a kit's uses left).
    AC_INVENTORY_META_STRUCTURE = 1u << 9,
    // v135: cooldown_id holds the item's shared cooldown group (#2679).
    AC_INVENTORY_META_COOLDOWN = 1u << 10,
    // v140: clothing_priority holds the item's coverage layers (#2914).
    AC_INVENTORY_META_CLOTHING_PRIORITY = 1u << 11,
};

enum AcInventoryParentKind {
    AC_INVENTORY_PARENT_NONE = 0,
    AC_INVENTORY_PARENT_PLAYER = 1,
    AC_INVENTORY_PARENT_CONTAINER = 2,
    AC_INVENTORY_PARENT_WIELDER = 3,
    AC_INVENTORY_PARENT_EXTERNAL = 4,
};

enum AcInventorySlotKind {
    AC_INVENTORY_SLOT_NONE = 0,
    AC_INVENTORY_SLOT_ITEM = 1,
    AC_INVENTORY_SLOT_CONTAINER = 2,
    AC_INVENTORY_SLOT_WIELDED = 3,
};

enum AcExternalContainerFlags {
    AC_EXTERNAL_CONTAINER_NONE = 0,
    AC_EXTERNAL_CONTAINER_ACTIVE = 1u << 0,
    AC_EXTERNAL_CONTAINER_OPENING = 1u << 1,
    // The active root passed the supported client's ACCWeenieObject::IsStorage.
    // Only this external-root class may accept ADR 0038 storage deposits.
    AC_EXTERNAL_CONTAINER_HOUSE_STORAGE = 1u << 2,
    // The active root passed the supported client's ACCWeenieObject::IsHook.
    // Placement still requires the client-owned ItemHolder hook check.
    AC_EXTERNAL_CONTAINER_HOUSE_HOOK = 1u << 3,
};

enum AcExternalContainerCloseReason {
    AC_EXTERNAL_CLOSE_NONE = 0,
    AC_EXTERNAL_CLOSE_USER = 1,
    AC_EXTERNAL_CLOSE_RANGE = 2,
    AC_EXTERNAL_CLOSE_SERVER = 3,
    AC_EXTERNAL_CLOSE_PLAYER_EPOCH = 4,
};

// Structural inventory item. Optional groups are gated by metadata_flags; zero
// is never interpreted as "known" without the corresponding bit.
typedef struct AcInventoryNode {
    uint32_t iid;
    uint32_t wcid;
    uint32_t parent_iid;
    uint32_t parent_kind;          // AcInventoryParentKind
    uint32_t ordinal;
    uint32_t depth;
    uint32_t item_type;
    uint32_t client_flags;
    uint32_t wielded;
    uint32_t valid_wield_locations;
    uint32_t current_wield_location;
    uint32_t item_capacity;
    uint32_t container_capacity;
    uint32_t stack_size;
    uint32_t max_stack_size;
    uint32_t base_burden;
    uint32_t base_value;
    uint32_t material;
    float workmanship;
    uint32_t base_icon_did;
    uint32_t underlay_icon_did;
    uint32_t overlay_icon_did;
    uint32_t useability;
    uint32_t action_eligibility;
    uint32_t metadata_flags;       // AcInventoryNodeMetadataFlags
    uint32_t ui_effects;           // UI_EFFECT_TYPE mask used by the retail icon compositor
    uint32_t rare_id;              // STypeInt::RARE_ID; known only with META_RARITY
    uint32_t slot_kind;             // AcInventorySlotKind; source list, independent of capacity
    // v104: units / uses, valid only with AC_INVENTORY_META_STRUCTURE. max_structure 0
    // means the item has none (retail hides its meter then, and when they are equal).
    uint32_t structure;
    uint32_t max_structure;
    // v135: the item's shared cooldown group (PublicWeenieDesc._cooldown_id), valid only with
    // AC_INVENTORY_META_COOLDOWN; 0 = the item has none. AcItemCooldowns says which groups are cooling down.
    uint32_t cooldown_id;
    // v140: the item's coverage layers (PublicWeenieDesc._priority, retail's ClothingPriority), valid only with
    // AC_INVENTORY_META_CLOTHING_PRIORITY; 0 = it takes none (jewellery, a weapon). Retail refuses armour or clothing
    // whose layers meet the worn set's (CPlayerSystem::AutoWearIsLegal), and a higher value is the outer piece.
    uint32_t clothing_priority;
    char name[AC_INVENTORY_NAME_MAX];
} AcInventoryNode;

// Common 128-byte snapshot header. Generations and observed frame counters are
// split into fixed-width words so the layout is identical under x86 and x64.
typedef struct AcInventorySnapshotHeader {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t player_epoch;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t flags;                // AcInventorySnapshotFlags
    uint32_t declared_node_count;
    uint32_t node_count;
    uint32_t direct_count;
    uint32_t equipped_count;
    uint32_t recursive_count;
    uint32_t current_burden;
    uint32_t maximum_burden;
    uint32_t encumbrance_state;
    uint32_t main_pack_free_slots;
    uint32_t container_free_slots;
    uint32_t item_capacity;
    uint32_t container_capacity;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t player_iid;
    uint32_t root_iid;
    // v102: STypeInt 188 HeritageGroup as the client holds it (ACE values 1-13);
    // valid only with AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN.
    uint32_t heritage_group;
    // v102: STypeInt 322 AetheriaBitfield, raw (bit 1 = blue sigil one
    // 0x10000000, bit 2 = yellow sigil two 0x20000000, bit 4 = red sigil three
    // 0x40000000). Valid only with AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN, which the
    // bridge sets exactly with HERITAGE_KNOWN; a missing property then reads 0
    // (no sigil unlocked), as retail's paper doll reads it.
    uint32_t aetheria_bitfield;
    // v199: STypeInt 113 Gender as the client holds it (1 Male, 2 Female); valid
    // only with AC_INVENTORY_SNAPSHOT_GENDER_KNOWN.
    uint32_t gender;
    // v199: an AcPlayerKillerStatus; valid only with
    // AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN.
    uint32_t player_killer_status;
    uint32_t _reserved[5];
} AcInventorySnapshotHeader;

typedef struct AcInventorySnapshot {
    AcInventorySnapshotHeader header;
    AcInventoryNode nodes[AC_INVENTORY_MAX_NODES];
} AcInventorySnapshot;

// Dedicated external-container session header. The root is described here so
// all 4,096 nodes remain available for contents and a reader can distinguish a
// requested/opening session, an active session, and its terminal close reason.
typedef struct AcExternalContainerSnapshotHeader {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t player_epoch;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t flags;                // AcInventorySnapshotFlags
    uint32_t declared_node_count;
    uint32_t node_count;
    uint32_t direct_count;
    uint32_t recursive_count;
    uint32_t item_capacity;
    uint32_t container_capacity;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t player_iid;
    uint32_t root_iid;
    uint32_t requested_iid;
    uint32_t session_generation;
    uint32_t close_reason;         // AcExternalContainerCloseReason
    uint32_t wcid;
    uint32_t item_type;
    uint32_t base_icon_did;
    uint32_t underlay_icon_did;
    uint32_t overlay_icon_did;
    uint32_t client_flags;
    uint32_t useability;
    uint32_t external_flags;       // AcExternalContainerFlags
    uint32_t ui_effects;
    uint32_t _reserved[3];
    char name[AC_INVENTORY_NAME_MAX];
} AcExternalContainerSnapshotHeader;

typedef struct AcExternalContainerSnapshot {
    AcExternalContainerSnapshotHeader header;
    AcInventoryNode nodes[AC_EXTERNAL_MAX_NODES];
} AcExternalContainerSnapshot;

enum AcVendorSnapshotFlags {
    AC_VENDOR_SNAPSHOT_NONE = 0,
    AC_VENDOR_SNAPSHOT_VALID = 1u << 0,
    AC_VENDOR_SNAPSHOT_COMPLETE = 1u << 1,
    AC_VENDOR_SNAPSHOT_ACTIVE = 1u << 2,
    AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY = 1u << 3,
    AC_VENDOR_SNAPSHOT_OVERFLOW = 1u << 4,
    AC_VENDOR_SNAPSHOT_MALFORMED = 1u << 5,
    AC_VENDOR_SNAPSHOT_UNSUPPORTED_STATE = 1u << 6,
};

// Why the vendor session ended. USER: the bridge's own close (AC_INVENTORY_ACTION_VENDOR_CLOSE, v100).
// RANGE: retail's walk-away close (gmVendorUI::OnObjectRangeExit). SERVER: any other close through
// retail's CloseVendor notice (a ground container opening, the game UI cleanup). Nothing reaches the
// server on a close; it ends its own session when the player walks away (ADR 0017 s19).
enum AcVendorCloseReason {
    AC_VENDOR_CLOSE_NONE = 0,
    AC_VENDOR_CLOSE_USER = 1,
    AC_VENDOR_CLOSE_RANGE = 2,
    AC_VENDOR_CLOSE_SERVER = 3,
    AC_VENDOR_CLOSE_PLAYER_EPOCH = 4,
};

enum AcVendorItemFlags {
    AC_VENDOR_ITEM_NONE = 0,
    AC_VENDOR_ITEM_STOCK = 1u << 0,
    AC_VENDOR_ITEM_RECENTLY_SOLD = 1u << 1,
    AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE = 1u << 2,
    AC_VENDOR_ITEM_ACCEPTED = 1u << 3,
    AC_VENDOR_ITEM_UNLIMITED = 1u << 4,
    AC_VENDOR_ITEM_WIELDED = 1u << 5,
    AC_VENDOR_ITEM_REJECTED_TYPE = 1u << 6,
    AC_VENDOR_ITEM_REJECTED_RETAINED = 1u << 7,
    AC_VENDOR_ITEM_REJECTED_NO_VALUE = 1u << 8,
    AC_VENDOR_ITEM_REJECTED_BELOW_MIN = 1u << 9,
    AC_VENDOR_ITEM_REJECTED_ABOVE_MAX = 1u << 10,
    AC_VENDOR_ITEM_REJECTED_MAGIC = 1u << 11,
};

typedef struct AcVendorItem {
    uint32_t iid;
    uint32_t wcid;
    uint32_t stock_ordinal;
    uint32_t flags;                 // AcVendorItemFlags
    uint32_t quantity;
    uint32_t maximum_quantity;
    uint32_t unit_price;
    uint32_t total_price;
    uint32_t currency_wcid;
    uint32_t base_icon_did;
    uint32_t underlay_icon_did;
    uint32_t overlay_icon_did;
    uint32_t item_type;
    uint32_t metadata_flags;
    uint32_t client_flags;
    uint32_t ui_effects;
    char name[AC_VENDOR_NAME_MAX];
    uint32_t unit_value;            // v101: unrounded value of one item
} AcVendorItem;

typedef struct AcVendorSnapshotHeader {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t player_epoch;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t flags;
    uint32_t declared_item_count;
    uint32_t item_count;
    uint32_t stock_count;
    uint32_t recently_sold_count;
    uint32_t player_sell_candidate_count;
    uint32_t vendor_iid;
    uint32_t currency_wcid;
    uint32_t session_generation;
    uint32_t close_reason;          // AcVendorCloseReason
    uint32_t available_currency;
    uint32_t staged_buy_count;
    uint32_t staged_sell_count;
    uint32_t staged_buy_total;
    uint32_t staged_sell_total;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t accepted_item_types;
    int32_t minimum_value;
    int32_t maximum_value;
    uint32_t accepts_magic;
    float buy_price_multiplier;
    float sell_price_multiplier;
    uint32_t response_generation;  // server-authored vendor refreshes in this session
    uint32_t _reserved[2];
    char currency_name[AC_VENDOR_NAME_MAX];
    char vendor_name[AC_VENDOR_NAME_MAX];
} AcVendorSnapshotHeader;

typedef struct AcVendorSnapshot {
    AcVendorSnapshotHeader header;
    AcVendorItem items[AC_VENDOR_MAX_ITEMS];
} AcVendorSnapshot;

enum AcItemDetailFieldState {
    AC_ITEM_DETAIL_UNKNOWN = 0,
    AC_ITEM_DETAIL_PENDING = 1,
    AC_ITEM_DETAIL_KNOWN = 2,
    AC_ITEM_DETAIL_STALE = 3,
    AC_ITEM_DETAIL_FAILED = 4,
};

enum AcItemDetailFlags {
    AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED = 1u << 0, /* item carries > AC_ITEM_DETAIL_MAX_SPELLS */
    AC_ITEM_DETAIL_FLAG_TEXT_TRUNCATED   = 1u << 1, /* text exceeded AC_ITEM_DETAIL_TEXT_MAX - 1 */
};

/* Snapshot-level flags (AcItemDetailSnapshot.flags). OVERFLOW means the capture queue
   dropped at least one record since the previous publish -- a drop-oldest event the
   reader would otherwise be unable to distinguish from an appraisal that never happened.
   It is edge-triggered and consumed each publish, not sticky, and is written INSIDE the
   snapshot seqlock so a reader cannot tear on it. */
enum AcItemDetailSnapshotFlags {
    AC_ITEM_DETAIL_SNAPSHOT_OVERFLOW = 1u << 0,
};

/* values[] slot map. Every slot is a two's-complement int32: the underlying ACE
   PropertyInt is signed, and a negative must not surface as ~4e9. Presence is
    value_present_mask bit i, NOT a zero test -- a legitimate zero (a client-observed
    gem count of zero) and an unobserved property are otherwise the same bits, which is
   exactly what ADR 0017 invariant 6 forbids.

   Slots 0-10 are live-proven; see re/offsets/item-detail-appraisal.md for the
   ordinal each is read from and the two disagreeing samples behind it.

    Slots 11-13 and 15 are allocated but unwritten. Slots 14 and 16 were activated without
    a protocol bump: ADR 0040 live-proved the client's STypeInt 171 against two differently
    tinkered items, and ADR 0046 P3-14c read STypeInt 176 as 6/44/46 on three items whose
    slot 7 the client panel prints as "Activation requires <skill>: N". */
enum AcItemDetailValueSlot {
    AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS = 0,  /* STypeInt 158 */
    AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE   = 1,  /* STypeInt 159 */
    AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY   = 2,  /* STypeInt 160 */
    AC_ITEM_DETAIL_VALUE_CURRENT_MANA       = 3,  /* STypeInt 107 */
    AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA       = 4,  /* STypeInt 108 */
    AC_ITEM_DETAIL_VALUE_SPELLCRAFT         = 5,  /* STypeInt 106 */
    AC_ITEM_DETAIL_VALUE_ARCANE_LORE        = 6,  /* STypeInt 109 (ItemDifficulty) */
    AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT  = 7,  /* STypeInt 115 */
    AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE      = 8,  /* STypeInt 131 */
    AC_ITEM_DETAIL_VALUE_GEM_COUNT          = 9,  /* STypeInt 177 */
    AC_ITEM_DETAIL_VALUE_GEM_TYPE           = 10, /* STypeInt 178 */
    AC_ITEM_DETAIL_VALUE_ITEM_LEVEL         = 11, /* reserved: ordinal not proven */
    AC_ITEM_DETAIL_VALUE_HERITAGE           = 12, /* reserved: ordinal not proven */
    AC_ITEM_DETAIL_VALUE_ALLEGIANCE_RANK    = 13, /* reserved: ordinal not proven */
    AC_ITEM_DETAIL_VALUE_TINKER_COUNT       = 14, /* STypeInt 171 */
    AC_ITEM_DETAIL_VALUE_IMBUED_EFFECT      = 15, /* reserved: ordinal not proven */
    AC_ITEM_DETAIL_VALUE_ACTIVATION_SKILL   = 16, /* STypeInt 176 (AppraisalItemSkill) */
    /* v107 (#1915): read by ItemExamineUI::ShowSet / ShowMagicInfo. */
    AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET      = 17, /* STypeInt 265 (the panel's "Set: " line) */
    AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS  = 18, /* retail's "1 point per N seconds": N from float 5 */
    AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST     = 19, /* STypeInt 117 ("Mana Cost: N.") */
};

/* v107 (#1915): the rest of the record's former _reserved[24]. Each field is written only
   when the client's own Inq for it succeeded, and says so in extra_present_mask (ADR 0017
   invariant 6); AC_ITEM_DETAIL_EXTRA_READ says the whole group was read, so an absent bit
   then means the item has no such property. Sources and formats: re/offsets/item-examine-panel.md. */
enum AcItemDetailExtraPresent {
    AC_ITEM_DETAIL_EXTRA_RARE_ID            = 1u << 0,  /* rare_id <- STypeInt 17 */
    AC_ITEM_DETAIL_EXTRA_IMBUED_EFFECTS     = 1u << 1,  /* STypeInt 179 | 303 | 304 | 305 | 306 */
    AC_ITEM_DETAIL_EXTRA_REQUIREMENT_2      = 1u << 2,  /* wield_requirements[0] <- 270-272 */
    AC_ITEM_DETAIL_EXTRA_REQUIREMENT_3      = 1u << 3,  /* wield_requirements[1] <- 273-275 */
    AC_ITEM_DETAIL_EXTRA_REQUIREMENT_4      = 1u << 4,  /* wield_requirements[2] <- 276-278 */
    AC_ITEM_DETAIL_EXTRA_MISSILE_DEFENSE    = 1u << 5,  /* STypeFloat 149 */
    AC_ITEM_DETAIL_EXTRA_MAGIC_DEFENSE      = 1u << 6,  /* STypeFloat 150 */
    AC_ITEM_DETAIL_EXTRA_MANA_CONVERSION    = 1u << 7,  /* STypeFloat 144 */
    AC_ITEM_DETAIL_EXTRA_ELEMENTAL_DAMAGE   = 1u << 8,  /* STypeFloat 152 */
    AC_ITEM_DETAIL_EXTRA_ITEM_LEVEL         = 1u << 9,  /* item_level / item_max_level */
    AC_ITEM_DETAIL_EXTRA_CASTER_DAMAGE_TYPE = 1u << 10, /* STypeInt 45 */
    AC_ITEM_DETAIL_EXTRA_BONDED             = 1u << 11, /* item_flags bits 16-23 <- STypeInt 33 */
    AC_ITEM_DETAIL_EXTRA_ATTUNED            = 1u << 12, /* item_flags bits 24-31 <- STypeInt 114 */
    AC_ITEM_DETAIL_EXTRA_READ               = 1u << 31, /* the whole v107 group was read */
};

/* item_flags bits 0-15: the panel's Properties words and "This item cannot be sold."
   Bits 16-23 carry the bonded int8 (1 Bonded, -1 Dropped on Death, -2 Destroyed on
   Death), bits 24-31 the attuned int8 (1-2 Attuned), each valid with its present bit. */
enum AcItemDetailItemFlag {
    AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD = 1u << 0, /* STypeBool 69 present and false */
    AC_ITEM_DETAIL_ITEM_RETAINED       = 1u << 1, /* STypeBool 91 */
    AC_ITEM_DETAIL_ITEM_DYEABLE        = 1u << 2, /* STypeBool 100 */
    AC_ITEM_DETAIL_ITEM_IVORYABLE      = 1u << 3, /* STypeBool 99 */
    AC_ITEM_DETAIL_ITEM_UNENCHANTABLE  = 1u << 4, /* STypeInt 36 >= 9999 */
    AC_ITEM_DETAIL_ITEM_RARE_TIMER     = 1u << 5, /* STypeBool 108 */
};
#define AC_ITEM_DETAIL_ITEM_BONDED_SHIFT  16u
#define AC_ITEM_DETAIL_ITEM_ATTUNED_SHIFT 24u

/* ratings[] index -> STypeInt (ShowRatings reads these fourteen). */
enum AcItemDetailRating {
    AC_ITEM_DETAIL_RATING_DAMAGE               = 0,  /* 370 "Dam" */
    AC_ITEM_DETAIL_RATING_DAMAGE_RESIST        = 1,  /* 371 "Dam Resist" */
    AC_ITEM_DETAIL_RATING_CRIT                 = 2,  /* 372 "Crit" */
    AC_ITEM_DETAIL_RATING_CRIT_RESIST          = 3,  /* 373 "Crit Resist" */
    AC_ITEM_DETAIL_RATING_CRIT_DAMAGE          = 4,  /* 374 "Crit Dam" */
    AC_ITEM_DETAIL_RATING_CRIT_DAMAGE_RESIST   = 5,  /* 375 "Crit Dam Resist" */
    AC_ITEM_DETAIL_RATING_HEAL_BOOST           = 6,  /* 376 "Heal Boost" */
    AC_ITEM_DETAIL_RATING_NETHER_RESIST        = 7,  /* 377 "Nether Resist" */
    AC_ITEM_DETAIL_RATING_LIFE_RESIST          = 8,  /* 378 "Life Resist" */
    AC_ITEM_DETAIL_RATING_VITALITY             = 9,  /* 379 "This item adds N Vitality." */
    AC_ITEM_DETAIL_RATING_PK_DAMAGE            = 10, /* 383 "PK Dam" */
    AC_ITEM_DETAIL_RATING_PK_DAMAGE_RESIST     = 11, /* 384 "PK Dam Resist" */
    AC_ITEM_DETAIL_RATING_OVERPOWER            = 12, /* 388 "Overpower%" */
    AC_ITEM_DETAIL_RATING_OVERPOWER_REDUCTION  = 13, /* 389 "Overpower Reduction%" */
};
#define AC_ITEM_DETAIL_RATING_COUNT 14u

/* One extra wield requirement (the panel's "Wield requires" lines 2-4): kind_and_skill =
   WieldRequirements | (WieldSkillType << 8), difficulty = WieldDifficulty. */
typedef struct AcItemDetailWieldRequirement {
    uint32_t kind_and_skill;
    int32_t difficulty;
} AcItemDetailWieldRequirement;

/* The appraisal's three enchantment bitfields (AppraisalProfile+0x34/0x38/0x3C; the
   client's own panel colours the matching lines from them). Bits 0-15 say "an
   enchantment changes this stat"; the same bit << 16 says the change is beneficial.
   All zero with enchant_state KNOWN means the appraisal named no enchanted stat;
   enchant_state UNKNOWN (zero) is a record from a producer that did not read them.
   See re/offsets/item-examine-panel.md. */
enum AcItemDetailArmorEnchantBit {
    AC_ITEM_DETAIL_ARMOR_ENCHANT_ARMOR_LEVEL = 1u << 0,
    AC_ITEM_DETAIL_ARMOR_ENCHANT_SLASH       = 1u << 1, /* then pierce, bludgeon, cold, fire, */
    AC_ITEM_DETAIL_ARMOR_ENCHANT_NETHER      = 1u << 8, /* acid, electric: AcUiArmorModIndex + 1 */
};
enum AcItemDetailWeaponEnchantBit {
    AC_ITEM_DETAIL_WEAPON_ENCHANT_OFFENSE       = 1u << 0,
    AC_ITEM_DETAIL_WEAPON_ENCHANT_MELEE_DEFENSE = 1u << 1,
    AC_ITEM_DETAIL_WEAPON_ENCHANT_SPEED         = 1u << 2,
    AC_ITEM_DETAIL_WEAPON_ENCHANT_DAMAGE        = 1u << 3,
    AC_ITEM_DETAIL_WEAPON_ENCHANT_VARIANCE      = 1u << 4,
    AC_ITEM_DETAIL_WEAPON_ENCHANT_DAMAGE_MOD    = 1u << 5,
};
#define AC_ITEM_DETAIL_ENCHANT_BENEFICIAL_SHIFT 16u

/* Exactly 1024 bytes, unchanged from schema 1, so no offset assertion in the
   extension moves and the mapping size is unaffected by the restructure. What was
   a trailing _reserved[96] is now named members: a reader cannot misinterpret
   spells[3], but can very easily misinterpret _reserved[6]. */
typedef struct AcItemDetailRecord {
    uint32_t iid;                  /*   0 */
    uint32_t player_epoch;         /*   4 */
    uint32_t detail_generation;    /*   8 */
    uint32_t flags;                /*  12  AcItemDetailFlags */
    uint32_t identity_state;       /*  16  AcItemDetailFieldState, one per group */
    uint32_t combat_state;         /*  20 */
    uint32_t armor_state;          /*  24 */
    uint32_t magic_state;          /*  28 */
    uint32_t restriction_state;    /*  32 */
    uint32_t text_state;           /*  36 */
    uint32_t error_code;           /*  40  meaningful only when a group is FAILED */
    uint32_t text_length;          /*  44  bytes, excluding the NUL */
    uint32_t value_present_mask;   /*  48  bit i <-> values[i] observed */
    uint32_t spell_count;          /*  52  entries valid in spells[] */
    uint32_t spell_capacity;       /*  56  == AC_ITEM_DETAIL_MAX_SPELLS, echoed for readers */
    uint32_t _pad0;                /*  60  reserved; must be zero */
    int32_t values[AC_ITEM_DETAIL_VALUE_COUNT];  /*  64  AcItemDetailValueSlot */
    char text[AC_ITEM_DETAIL_TEXT_MAX];          /* 144  UTF-8 (v161; ASCII before), NUL-terminated */
    /* Client SpellID values, NOT DataIDs -- live capture returned 0x841/0x5ce, and a
       DataID would carry the 0x06 type prefix. spell_count == 0 with magic_state
       KNOWN means "no spells"; the client represents that as a NULL _spellBook
       pointer, which must never be confused with a failed read. */
    uint32_t spells[AC_ITEM_DETAIL_MAX_SPELLS];  /* 656 */
    /* Named out of the former _reserved[28] without a protocol bump: an older producer
       leaves them zero, which reads as enchant_state UNKNOWN. */
    uint32_t enchant_state;                      /* 912  AcItemDetailFieldState */
    uint32_t armor_enchant_bits;                 /* 916  AcItemDetailArmorEnchantBit */
    uint32_t weapon_enchant_bits;                /* 920  AcItemDetailWeaponEnchantBit */
    uint32_t resist_enchant_bits;                /* 924  client resist bitfield, same halves */
    /* v107 (#1915), named out of the former _reserved[24]; AcItemDetailExtraPresent. */
    uint32_t extra_present_mask;                 /* 928  AcItemDetailExtraPresent */
    uint32_t item_flags;                         /* 932  AcItemDetailItemFlag + bonded/attuned */
    int32_t rare_id;                             /* 936  STypeInt 17 */
    uint32_t imbued_effects;                     /* 940  OR of STypeInt 179, 303-306 */
    AcItemDetailWieldRequirement wield_requirements[3]; /* 944  requirements 2-4 */
    float missile_defense;                       /* 968  STypeFloat 149 (a multiplier) */
    float magic_defense;                         /* 972  STypeFloat 150 */
    float mana_conversion;                       /* 976  STypeFloat 144 */
    float elemental_damage;                      /* 980  STypeFloat 152 */
    uint16_t rating_present_mask;                /* 984  bit i <-> ratings[i] */
    int16_t ratings[AC_ITEM_DETAIL_RATING_COUNT];/* 986  AcItemDetailRating */
    uint16_t item_level;                         /* 1014 ItemTotalXPToLevel(...) */
    uint16_t item_max_level;                     /* 1016 STypeInt 319 */
    uint16_t caster_damage_type;                 /* 1018 STypeInt 45 */
    uint32_t _reserved;                          /* 1020 reserved; must be zero */
} AcItemDetailRecord;              /* 1024 */

typedef struct AcItemDetailSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t player_epoch;
    uint32_t generation;
    uint32_t flags;
    uint32_t declared_count;
    uint32_t count;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t _reserved[6];
    AcItemDetailRecord records[AC_ITEM_DETAIL_MAX];
} AcItemDetailSnapshot;

enum AcInventoryOperationState {
    AC_INVENTORY_OPERATION_NONE = 0,
    AC_INVENTORY_OPERATION_ACCEPTED = 1,
    AC_INVENTORY_OPERATION_PENDING = 2,
    AC_INVENTORY_OPERATION_SUCCEEDED = 3,
    AC_INVENTORY_OPERATION_FAILED = 4,
    AC_INVENTORY_OPERATION_CANCELLED = 5,
    AC_INVENTORY_OPERATION_TIMED_OUT = 6,
    AC_INVENTORY_OPERATION_INDETERMINATE = 7,
};

enum AcInventoryOperationAction {
    AC_INVENTORY_ACTION_NONE = 0,
    AC_INVENTORY_ACTION_INSPECT = 1,
    AC_INVENTORY_ACTION_USE = 2,
    AC_INVENTORY_ACTION_EQUIP_EXACT = 3,
    AC_INVENTORY_ACTION_EQUIP_AUTOMATIC = 4,
    AC_INVENTORY_ACTION_STOW = 5,
    AC_INVENTORY_ACTION_MOVE_EXACT = 6,
    AC_INVENTORY_ACTION_MERGE = 7,
    AC_INVENTORY_ACTION_SPLIT = 8,
    AC_INVENTORY_ACTION_TAKE_PREFERRED = 9,
    AC_INVENTORY_ACTION_TAKE_EXACT = 10,
    AC_INVENTORY_ACTION_GIVE = 11,
    AC_INVENTORY_ACTION_DROP = 12,
    AC_INVENTORY_ACTION_VENDOR_STAGE_BUY = 13,
    AC_INVENTORY_ACTION_VENDOR_UNSTAGE_BUY = 14,
    AC_INVENTORY_ACTION_VENDOR_STAGE_SELL = 15,
    AC_INVENTORY_ACTION_VENDOR_UNSTAGE_SELL = 16,
    AC_INVENTORY_ACTION_VENDOR_COMMIT = 17,
    AC_INVENTORY_ACTION_CLOSE_EXTERNAL = 18,
    AC_INVENTORY_ACTION_STORE_EXACT = 19,
    AC_INVENTORY_ACTION_PLACE_HOOK_EXACT = 20,
    // source_iid is an owned item, target_iid any other object -- the player too (a healing kit on
    // yourself): the client's own compatibility check decides whether the pair is legal.
    AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET = 21,
    // v99 (ADR 0017 s12): the retail paper doll's drop onto one slot (gmPaperDollUI::AcceptDragObject).
    // ordinal_or_wield_location is the slot's location (one bit, or the weapon slot's 0x3500000). A
    // head, hands, feet, clothing or cloak slot wears the item (CPlayerSystem::AutoWear, which refuses
    // an overlap); any other slot wields it with unblock (CPlayerSystem::AutoWield), which swaps an
    // occupied slot: the item there goes to the main pack and the wield follows. A melee weapon on the
    // shield slot is dual wielded.
    AC_INVENTORY_ACTION_EQUIP_SLOT = 22,
    // v100 (ADR 0017 s19): end the vendor session through the client, as retail's close does
    // (ClientUISystem::CloseVendor(false) -> the vendor UI's teardown; nothing goes to the server).
    // source_iid is the open vendor, vendor_session_generation its session (or the one before a refresh
    // that raced the request); every other request field is zero. The result is terminal on dispatch.
    AC_INVENTORY_ACTION_VENDOR_CLOSE = 23,
    // v122 (#2290): take part of a stack lying on the ground into an owned pack, as retail's drag
    // with a split quantity does (ItemHolder::AttemptToPlaceInContainer ->
    // ACCWeenieObject::UIAttemptSplitToContainer). source_iid is the ground stack (not owned
    // nor in an open container before v123; the bridge reads its weenie: no container, no wielder), destination_iid
    // the player or an owned pack, ordinal_or_wield_location the place, quantity 1..count-1 (v141: or
    // count, below). flags and target_iid are zero. It succeeds once the ground stack is
    // down by exactly quantity and the owned stack total of its class has grown by quantity.
    // v123 (#2300): the source may instead be a stack in the open external container's snapshot (a chest
    // or a corpse; retail's loot-window drag with a split quantity takes the same call). Its weenie must be
    // held by the container's root or one of the root's packs, and expected_external_generation_lo/hi must
    // match the open container's generation, as a TAKE_* request's do. It succeeds on the same rule, the
    // source's own weenie count down by exactly quantity.
    // v141 (#2942): quantity may be the source's whole live count. The bridge then puts the stack at the
    // destination (UIAttemptPutInContainer), as retail's drag without a split does, and it succeeds once the
    // source is owned (or its weenie is gone, merged into an owned stack) and the owned stack total of its
    // class has grown by quantity.
    AC_INVENTORY_ACTION_SPLIT_FROM_WORLD = 24,
};

enum AcInventoryOperationResultFlags {
    AC_INVENTORY_RESULT_NONE = 0,
    AC_INVENTORY_RESULT_TERMINAL = 1u << 0,
    AC_INVENTORY_RESULT_FOREIGN_NATIVE = 1u << 1,
    AC_INVENTORY_RESULT_RECONCILED = 1u << 2,
    // v105: the client showed a screen line (an AC_UI_SYSTEM_TEXT_SCREEN record) while this operation was
    // with the server, so the game already told the player why; a reader need not add its own copy.
    AC_INVENTORY_RESULT_GAME_SCREEN_TEXT = 1u << 3,
};

enum AcInventoryOperationRequestFlags {
    AC_INVENTORY_REQUEST_NONE = 0,
    AC_INVENTORY_REQUEST_VENDOR_BUY = 1u << 0,
    AC_INVENTORY_REQUEST_VENDOR_SELL = 1u << 1,
    // MERGE's exact source is a loose world stack.
    AC_INVENTORY_REQUEST_MERGE_FROM_GROUND = 1u << 2,
};

enum AcInventoryOperationResultsFlags {
    AC_INVENTORY_RESULTS_NONE = 0,
    AC_INVENTORY_RESULTS_BACKPRESSURE = 1u << 0,
};

enum AcInventoryOperationError {
    AC_INVENTORY_ERROR_NONE = 0,
    AC_INVENTORY_ERROR_STALE_EPOCH = 1,
    AC_INVENTORY_ERROR_STALE_GENERATION = 2,
    AC_INVENTORY_ERROR_INVALID_REQUEST = 3,
    AC_INVENTORY_ERROR_NOT_IMPLEMENTED = 4,
    AC_INVENTORY_ERROR_BRIDGE_RESET = 5,
    AC_INVENTORY_ERROR_RESULT_BACKPRESSURE = 6,
    AC_INVENTORY_ERROR_RESULT_OVERRUN = 7,
    AC_INVENTORY_ERROR_SNAPSHOT_INCOMPLETE = 8,
    AC_INVENTORY_ERROR_SOURCE_NOT_FOUND = 9,
    AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND = 10,
    AC_INVENTORY_ERROR_INVALID_QUANTITY = 11,
    AC_INVENTORY_ERROR_NATIVE_NOT_READY = 12,
    AC_INVENTORY_ERROR_NATIVE_REJECTED = 13,
    AC_INVENTORY_ERROR_NATIVE_EXCEPTION = 14,
    AC_INVENTORY_ERROR_TIMEOUT = 15,
    AC_INVENTORY_ERROR_HOOK_INCOMPATIBLE = 16,
    AC_INVENTORY_ERROR_CONFIRMATION_STALE = 17,
    AC_INVENTORY_ERROR_CONFIRMATION_CANCELLED = 18,
    AC_INVENTORY_ERROR_CONFIRMATION_UNAVAILABLE = 19,
    // v104: the server answered and refused (a use-with-target ended in UseDone with no
    // effect); the result's native_error carries its WeenieError code, 0 when it gave none.
    AC_INVENTORY_ERROR_SERVER_REFUSED = 20,
};

// v106 (#1946): the client's own answer (ItemHolder::TargetCompatibleWithObject, quiet) to "would
// this source take this target?" -- retail's TargetCompatible/TargetUnavailable cursor choice.
enum AcTargetQueryResult {
    AC_TARGET_QUERY_NONE = 0,         // not answered (no question, or not yet)
    AC_TARGET_QUERY_COMPATIBLE = 1,
    AC_TARGET_QUERY_INCOMPATIBLE = 2,
    AC_TARGET_QUERY_UNAVAILABLE = 3,  // not askable: no owned source, no target, or the call faulted
};

enum AcInventoryDispatchState {
    AC_INVENTORY_DISPATCH_NONE = 0,
    AC_INVENTORY_DISPATCH_VALIDATING = 1,
    AC_INVENTORY_DISPATCH_NOT_DISPATCHED = 2,
    AC_INVENTORY_DISPATCH_DISPATCHED = 3,
    AC_INVENTORY_DISPATCH_AWAITING_RESPONSE = 4,
    AC_INVENTORY_DISPATCH_TERMINAL = 5,
    AC_INVENTORY_DISPATCH_AWAITING_CONFIRMATION = 6,
};

typedef struct AcVendorTransactionLine {
    uint32_t iid;
    uint32_t wcid;
    uint32_t quantity;
    uint32_t unit_price;
} AcVendorTransactionLine;

typedef struct AcInventoryOperationMailbox {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t terminal_ack_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t expected_inventory_generation_lo;
    uint32_t expected_inventory_generation_hi;
    uint32_t expected_external_generation_lo;
    uint32_t expected_external_generation_hi;
    uint32_t expected_vendor_generation_lo;
    uint32_t expected_vendor_generation_hi;
    uint32_t action;
    uint32_t flags;
    uint32_t source_iid;
    uint32_t target_iid;
    uint32_t destination_iid;
    uint32_t ordinal_or_wield_location;
    uint32_t quantity;
    uint32_t dispatch_state;
    uint32_t terminal_request_seq;
    uint32_t terminal_result_seq;
    uint32_t terminal_state;
    uint32_t vendor_session_generation;
    uint32_t vendor_line_count;
    uint32_t vendor_currency_wcid;
    uint32_t vendor_total;
    // v106 (#1946): Mattekar's target-mode hover question, independent of the operation above.
    // UE writes the armed source and the target under the pointer (0/0: none), then bumps
    // target_query_seq; the bridge answers in AcInventoryOperationResults' target_query_*.
    uint32_t target_query_seq;
    uint32_t target_query_source_iid;
    uint32_t target_query_target_iid;
    uint32_t _reserved[32];
    AcVendorTransactionLine vendor_lines[AC_VENDOR_MAX_ITEMS];
} AcInventoryOperationMailbox;

typedef struct AcInventoryOperationResult {
    uint32_t published_seq;
    uint32_t request_seq;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t action;
    uint32_t state;                // AcInventoryOperationState
    uint32_t error_code;
    uint32_t flags;
    uint32_t source_iid;
    uint32_t target_iid;
    uint32_t destination_iid;
    uint32_t affected_iid;
    uint32_t observed_inventory_generation_lo;
    uint32_t observed_inventory_generation_hi;
    uint32_t observed_external_generation_lo;
    uint32_t observed_external_generation_hi;
    uint32_t observed_vendor_generation_lo;
    uint32_t observed_vendor_generation_hi;
    // v104: the WeenieError code the server gave (UseDone etype, or WeenieError /
    // WeenieErrorWithString before UseDone(0)); 0 = none. Set with SERVER_REFUSED.
    // v105: also set with NATIVE_REJECTED -- the code of the server's InventoryServerSaveFailed
    // (game event 0x00A0) that refused this operation (e.g. 0x586 on an equip); 0 when it gave none.
    uint32_t native_error;
    uint32_t _reserved[43];
} AcInventoryOperationResult;

typedef struct AcInventoryOperationResults {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t bridge_epoch;
    uint32_t result_publish_seq;
    uint32_t oldest_retained_seq;
    uint32_t flags;
    // v106 (#1946): the answer to the mailbox's target-mode hover question, written under seq
    // like the ring: the question's seq and pair echoed, and an AcTargetQueryResult.
    uint32_t target_query_seq;
    uint32_t target_query_source_iid;
    uint32_t target_query_target_iid;
    uint32_t target_query_result;
    uint32_t _reserved[5];
    AcInventoryOperationResult results[AC_INVENTORY_RESULT_MAX];
} AcInventoryOperationResults;

typedef struct AcInventoryExtensionHeader {
    uint32_t magic;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t bridge_epoch;
    uint32_t inventory_offset;
    uint32_t inventory_size;
    uint32_t external_offset;
    uint32_t external_size;
    uint32_t vendor_offset;
    uint32_t vendor_size;
    uint32_t detail_offset;
    uint32_t detail_size;
    uint32_t mailbox_offset;
    uint32_t mailbox_size;
    uint32_t results_offset;
    uint32_t results_size;
} AcInventoryExtensionHeader;

typedef struct AcInventoryExtension {
    AcInventoryExtensionHeader header;
    AcInventorySnapshot inventory;
    AcExternalContainerSnapshot external;
    AcVendorSnapshot vendor;
    AcItemDetailSnapshot details;
    AcInventoryOperationMailbox mailbox;
    AcInventoryOperationResults results;
} AcInventoryExtension;

// Native character sheet and advancement foundation (ADR 0018, protocol v47).
// This extension was appended after every v46 field. Dynamic values and costs are
// client-authored; static names, descriptions, and formulas live in the
// versioned character-definition catalog.
#define AC_CHARACTER_SNAPSHOT_SCHEMA 1u
#define AC_CHARACTER_MAILBOX_SCHEMA 1u
#define AC_CHARACTER_RESULT_SCHEMA 1u

#define AC_CHARACTER_PRIMARY_COUNT 6u
#define AC_CHARACTER_VITAL_COUNT 3u
#define AC_CHARACTER_MAX_SKILLS 64u
#define AC_CHARACTER_MAX_AUGMENTATIONS 128u

// Character operation sequence numbers reserve zero as the unpublished value.
// One operation may be outstanding, so modular distance is only interpreted
// inside that one-request/one-result window.
static inline uint32_t AcBridge_CharacterSeqNext(uint32_t value) {
    ++value;
    return value != 0u ? value : 1u;
}

static inline uint32_t AcBridge_CharacterSeqPrevious(uint32_t value) {
    return value == 1u ? UINT32_MAX : value - 1u;
}

static inline uint32_t AcBridge_CharacterSeqDistance(uint32_t from, uint32_t to) {
    if (from == 0u) return to;
    return to >= from ? to - from : (UINT32_MAX - from) + to;
}

enum AcCharacterSnapshotFlags {
    AC_CHARACTER_SNAPSHOT_NONE = 0,
    AC_CHARACTER_SNAPSHOT_VALID = 1u << 0,
    AC_CHARACTER_SNAPSHOT_COMPLETE = 1u << 1,
    AC_CHARACTER_SNAPSHOT_OVERFLOW = 1u << 2,
    AC_CHARACTER_SNAPSHOT_MALFORMED = 1u << 3,
    AC_CHARACTER_SNAPSHOT_UNSUPPORTED_STATE = 1u << 4,
    // v148 (#3311): the player carries a vitae penalty (the registry's vitae below 1.0, as retail's
    // gmUIElement_VitaeIndicator lights). The header's vitae fields are meaningful only with it.
    AC_CHARACTER_SNAPSHOT_VITAE = 1u << 5,
};

enum AcCharacterInvalidReason {
    AC_CHARACTER_INVALID_NONE = 0,
    AC_CHARACTER_INVALID_NO_PLAYER = 1,
    AC_CHARACTER_INVALID_IDENTITY_CHANGED = 2,
    AC_CHARACTER_INVALID_SOURCE_UNAVAILABLE = 3,
    AC_CHARACTER_INVALID_CORE_COUNT = 4,
    AC_CHARACTER_INVALID_DUPLICATE_ID = 5,
    AC_CHARACTER_INVALID_UNSUPPORTED_CLASS = 6,
    AC_CHARACTER_INVALID_OVERFLOW = 7,
    AC_CHARACTER_INVALID_FAULT = 8,
};

enum AcCharacterOrderingFlags {
    AC_CHARACTER_ORDER_NONE = 0,
    AC_CHARACTER_ORDER_SKILLS_EXPLICIT = 1u << 0,
};

enum AcCharacterStatKind {
    AC_CHARACTER_STAT_NONE = 0,
    AC_CHARACTER_STAT_PRIMARY = 1,
    AC_CHARACTER_STAT_VITAL = 2,
};

enum AcCharacterRecordFlags {
    AC_CHARACTER_RECORD_NONE = 0,
    AC_CHARACTER_RECORD_VALID = 1u << 0,
    AC_CHARACTER_RECORD_CAN_RAISE_1 = 1u << 1,
    AC_CHARACTER_RECORD_CAN_RAISE_10 = 1u << 2,
    AC_CHARACTER_RECORD_CAPPED = 1u << 3,
    AC_CHARACTER_RECORD_TRAINABLE = 1u << 4,
    AC_CHARACTER_RECORD_UNAVAILABLE = 1u << 5,
};

enum AcCharacterAdvancementClass {
    AC_CHARACTER_CLASS_UNAVAILABLE = 0,
    AC_CHARACTER_CLASS_UNTRAINED = 1,
    AC_CHARACTER_CLASS_TRAINED = 2,
    AC_CHARACTER_CLASS_SPECIALIZED = 3,
};

enum AcCharacterAugmentationFlags {
    AC_CHARACTER_AUGMENTATION_NONE = 0,
    AC_CHARACTER_AUGMENTATION_PRESENT = 1u << 0,
    AC_CHARACTER_AUGMENTATION_VALID = 1u << 1,
};

typedef struct AcCharacterSnapshotHeader {
    uint32_t seq;
    uint32_t schema;
    uint32_t flags;                // AcCharacterSnapshotFlags
    uint32_t player_iid;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t total_xp_lo;
    uint32_t total_xp_hi;
    uint32_t available_xp_lo;
    uint32_t available_xp_hi;
    uint32_t level;
    uint32_t available_skill_credits;
    uint32_t primary_count;
    uint32_t vital_count;
    uint32_t skill_count;
    uint32_t augmentation_count;
    uint32_t invalid_reason;       // AcCharacterInvalidReason
    uint32_t ordering_flags;       // AcCharacterOrderingFlags
    // v148 (#3311; were _reserved[0..2], always 0), valid with AC_CHARACTER_SNAPSHOT_VITAE and
    // 0 without it: the vitae multiplier (0.85 for 15% lost; CEnchantmentRegistry::_vitae _smod.val),
    // the vitae XP pool (int quality 0x81) and the pool that returns the next 1%
    // (VitaeSystem::VitaeCPPoolThreshold(vitae, level), level quality 0x8B else 0x19, as retail's
    // gmVitaeUI::Update). The XP still needed is vitae_cp_threshold - vitae_cp_pool.
    float    vitae;
    uint32_t vitae_cp_pool;
    uint32_t vitae_cp_threshold;
    uint32_t _reserved[1];
} AcCharacterSnapshotHeader;

typedef struct AcCharacterStatRecord {
    uint32_t id;
    uint32_t kind;                 // AcCharacterStatKind
    uint32_t flags;                // AcCharacterRecordFlags
    uint32_t base_value;
    uint32_t effective_value;
    uint32_t current_value;
    uint32_t invested_xp_lo;
    uint32_t invested_xp_hi;
    uint32_t cost_to_raise_1_lo;
    uint32_t cost_to_raise_1_hi;
    uint32_t cost_to_raise_10_lo;
    uint32_t cost_to_raise_10_hi;
} AcCharacterStatRecord;

typedef struct AcCharacterSkillRecord {
    uint32_t id;
    uint32_t flags;                // AcCharacterRecordFlags
    uint32_t advancement_class;    // AcCharacterAdvancementClass
    uint32_t display_order;        // valid only with ORDER_SKILLS_EXPLICIT
    uint32_t base_value;
    uint32_t effective_value;
    uint32_t train_credit_cost;
    uint32_t _reserved0;
    uint32_t invested_xp_lo;
    uint32_t invested_xp_hi;
    uint32_t cost_to_raise_1_lo;
    uint32_t cost_to_raise_1_hi;
    uint32_t cost_to_raise_10_lo;
    uint32_t cost_to_raise_10_hi;
} AcCharacterSkillRecord;

typedef struct AcCharacterAugmentationRecord {
    uint32_t catalog_id;
    uint32_t rank;
    uint32_t flags;                // AcCharacterAugmentationFlags
} AcCharacterAugmentationRecord;

typedef struct AcCharacterSnapshot {
    AcCharacterSnapshotHeader header;
    AcCharacterStatRecord primaries[AC_CHARACTER_PRIMARY_COUNT];
    AcCharacterStatRecord vitals[AC_CHARACTER_VITAL_COUNT];
    AcCharacterSkillRecord skills[AC_CHARACTER_MAX_SKILLS];
    AcCharacterAugmentationRecord augmentations[AC_CHARACTER_MAX_AUGMENTATIONS];
} AcCharacterSnapshot;

// Each stat's helpful/harmful split (v107, #1926; appended after appraisal_ack). The bridge runs
// the client's own getters (InqAttribute, InqAttribute2nd, InqSkill; raw = 0) on a scratch copy
// of the player's CACQualities whose enchantment registry keeps only one side's enchantments, so
// every clamp, the multiply-then-add order, vitae and the skill-from-attribute chain are the
// client's (re/offsets/character-advancement.md "Buff split"). neutral_value is the stat with
// neither side; helpful_delta / harmful_delta are each side ALONE minus neutral. A spell is
// helpful when its CSpellBase bitfield has 0x04 (the Magic window's rule); vitae is harmful.
// Primaries and vitals split every enchantment; a skill splits only skill enchantments and keeps
// its governing attributes at their enchanted values in every pass (so the split explains the
// gap between the published skill base and effective). EXACT says neutral + helpful + harmful
// equals the published effective value; it can differ when the two sides interact through a
// clamp or a multiplier. The tail carries the character snapshot's player_iid and generation:
// a reader uses it only when both match the snapshot it holds.
#define AC_CHARACTER_BUFF_SPLIT_SCHEMA 1u

enum AcCharacterBuffSplitFlags {
    AC_CHARACTER_BUFF_SPLIT_NONE     = 0,
    AC_CHARACTER_BUFF_SPLIT_VALID    = 1u << 0, // the records below describe this generation
    AC_CHARACTER_BUFF_SPLIT_DISABLED = 1u << 1, // a fault disabled the split for this bridge session
    AC_CHARACTER_BUFF_SPLIT_OVERFLOW = 1u << 2, // more enchantments than the bridge's scratch holds
    AC_CHARACTER_BUFF_SPLIT_UNKNOWN_SPELL = 1u << 3, // an enchantment's spell was not in the table
};

enum AcCharacterBuffSplitRecordFlags {
    AC_CHARACTER_BUFF_SPLIT_RECORD_NONE  = 0,
    AC_CHARACTER_BUFF_SPLIT_RECORD_VALID = 1u << 0,
    AC_CHARACTER_BUFF_SPLIT_RECORD_EXACT = 1u << 1, // neutral + helpful + harmful == effective
};

// 20 bytes, align 4.
typedef struct AcCharacterBuffSplitRecord {
    uint32_t id;            // attribute id, vital id (1/3/5) or skill id
    uint32_t flags;         // AcCharacterBuffSplitRecordFlags
    int32_t neutral_value;  // the stat with neither side's enchantments
    int32_t helpful_delta;  // helpful side alone minus neutral (>= 0 in practice)
    int32_t harmful_delta;  // harmful side alone minus neutral (<= 0 in practice)
} AcCharacterBuffSplitRecord;

// 1,528 bytes, align 4. Seqlocked; the bridge writes it right after the character snapshot.
typedef struct AcCharacterBuffSplit {
    uint32_t seq;           // seqlock (odd = write in progress)
    uint32_t schema;        // AC_CHARACTER_BUFF_SPLIT_SCHEMA
    uint32_t flags;         // AcCharacterBuffSplitFlags
    uint32_t player_iid;    // == the character snapshot's player_iid
    uint32_t player_epoch;  // == the character snapshot's player_epoch
    uint32_t generation_lo; // == the character snapshot's generation
    uint32_t generation_hi;
    uint32_t primary_count; // records valid in primaries[] (index = snapshot primaries[] index)
    uint32_t vital_count;   // records valid in vitals[] (index = snapshot vitals[] index)
    uint32_t skill_count;   // records valid in skills[] (index = snapshot skills[] index)
    uint32_t enchantment_count; // registry nodes seen (mult + add) this generation
    uint32_t sweep_microseconds; // the last split's cost on the game thread
    uint32_t _reserved[4];
    AcCharacterBuffSplitRecord primaries[AC_CHARACTER_PRIMARY_COUNT];
    AcCharacterBuffSplitRecord vitals[AC_CHARACTER_VITAL_COUNT];
    AcCharacterBuffSplitRecord skills[AC_CHARACTER_MAX_SKILLS];
    uint32_t _tail_reserved; // keeps the size a multiple of 8
} AcCharacterBuffSplit;

enum AcCharacterOperation {
    AC_CHARACTER_OPERATION_NONE = 0,
    AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1 = 1,
    AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_10 = 2,
    AC_CHARACTER_OPERATION_RAISE_VITAL_1 = 3,
    AC_CHARACTER_OPERATION_RAISE_VITAL_10 = 4,
    AC_CHARACTER_OPERATION_RAISE_SKILL_1 = 5,
    AC_CHARACTER_OPERATION_RAISE_SKILL_10 = 6,
    AC_CHARACTER_OPERATION_TRAIN_SKILL = 7,
};

enum AcCharacterDispatchState {
    AC_CHARACTER_DISPATCH_NONE = 0,
    AC_CHARACTER_DISPATCH_ACCEPTED_NOT_DISPATCHED = 1,
    AC_CHARACTER_DISPATCH_DISPATCHED_AWAITING = 2,
    AC_CHARACTER_DISPATCH_TERMINAL = 3,
};

enum AcCharacterTerminalState {
    AC_CHARACTER_TERMINAL_NONE = 0,
    AC_CHARACTER_TERMINAL_SUCCEEDED = 1,
    AC_CHARACTER_TERMINAL_REJECTED = 2,
    AC_CHARACTER_TERMINAL_INVALID_REQUEST = 3,
    AC_CHARACTER_TERMINAL_UNAVAILABLE = 4,
    AC_CHARACTER_TERMINAL_CANCELLED_BEFORE_DISPATCH = 5,
    AC_CHARACTER_TERMINAL_INDETERMINATE = 6,
};

enum AcCharacterOperationError {
    AC_CHARACTER_ERROR_NONE = 0,
    AC_CHARACTER_ERROR_STALE_BRIDGE_EPOCH = 1,
    AC_CHARACTER_ERROR_STALE_PLAYER_EPOCH = 2,
    AC_CHARACTER_ERROR_STALE_GENERATION = 3,
    AC_CHARACTER_ERROR_STALE_VALUE = 4,
    AC_CHARACTER_ERROR_STALE_CLASS = 5,
    AC_CHARACTER_ERROR_INVALID_TARGET = 6,
    AC_CHARACTER_ERROR_INVALID_OPERATION = 7,
    AC_CHARACTER_ERROR_SNAPSHOT_UNAVAILABLE = 8,
    AC_CHARACTER_ERROR_NOT_AFFORDABLE = 9,
    AC_CHARACTER_ERROR_CAPPED = 10,
    AC_CHARACTER_ERROR_NATIVE_NOT_READY = 11,
    AC_CHARACTER_ERROR_NATIVE_REJECTED = 12,
    AC_CHARACTER_ERROR_NATIVE_EXCEPTION = 13,
    AC_CHARACTER_ERROR_SERVER_REJECTED = 14,
    AC_CHARACTER_ERROR_TIMEOUT = 15,
    AC_CHARACTER_ERROR_BRIDGE_RESET = 16,
    AC_CHARACTER_ERROR_RESULT_BACKPRESSURE = 17,
};

enum AcCharacterResultFlags {
    AC_CHARACTER_RESULT_NONE = 0,
    AC_CHARACTER_RESULT_TERMINAL = 1u << 0,
    AC_CHARACTER_RESULT_RECONCILED = 1u << 1,
    AC_CHARACTER_RESULT_FOREIGN_CHANGE = 1u << 2,
};

typedef struct AcCharacterOperationMailbox {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t terminal_ack_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t expected_generation_lo;
    uint32_t expected_generation_hi;
    uint32_t player_iid;
    uint32_t operation;            // AcCharacterOperation
    uint32_t target_id;
    uint32_t expected_advancement_class;
    uint32_t expected_base_value;
    uint32_t expected_effective_value;
    uint32_t dispatch_state;       // AcCharacterDispatchState
    uint32_t terminal_request_seq;
    uint32_t terminal_result_seq;
    uint32_t terminal_state;       // AcCharacterTerminalState
} AcCharacterOperationMailbox;

typedef struct AcCharacterOperationResultControl {
    uint32_t seq;
    uint32_t schema;
    uint32_t flags;                // AcCharacterResultFlags
    uint32_t bridge_epoch;
    uint32_t result_publish_seq;
    uint32_t _reserved[3];
} AcCharacterOperationResultControl;

typedef struct AcCharacterOperationResult {
    uint32_t published_seq;
    uint32_t request_seq;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t submitted_bridge_epoch;
    uint32_t submitted_player_epoch;
    uint32_t observed_generation_lo;
    uint32_t observed_generation_hi;
    uint32_t player_iid;
    uint32_t operation;
    uint32_t target_id;
    uint32_t terminal_state;       // AcCharacterTerminalState
    uint32_t error_code;           // AcCharacterOperationError
    uint32_t native_result;
    uint32_t before_value;
    uint32_t after_value;
    uint32_t before_advancement_class;
    uint32_t after_advancement_class;
    uint32_t before_available_xp_lo;
    uint32_t before_available_xp_hi;
    uint32_t after_available_xp_lo;
    uint32_t after_available_xp_hi;
    uint32_t before_available_skill_credits;
    uint32_t after_available_skill_credits;
} AcCharacterOperationResult;

typedef struct AcCharacterExtension {
    AcCharacterSnapshot snapshot;
    AcCharacterOperationMailbox mailbox;
    AcCharacterOperationResultControl result_control;
    AcCharacterOperationResult result;
} AcCharacterExtension;

// Native pre-world character management (ADR 0020 P1). This is independent of
// AcCharacterExtension, which describes the currently entered player's sheet.
#define AC_PREWORLD_EXTENSION_MAGIC 0x30575041u /* 'APW0' */
#define AC_PREWORLD_EXTENSION_SCHEMA 3u
#define AC_PREWORLD_SNAPSHOT_SCHEMA 1u
#define AC_PREWORLD_MAILBOX_SCHEMA 3u
#define AC_PREWORLD_RESULT_SCHEMA 1u
#define AC_PREWORLD_MAX_IDENTITIES 32u
#define AC_PREWORLD_NAME_MAX 64u
#define AC_PREWORLD_CREATION_MAX_OPTIONS 4096u
#define AC_PREWORLD_CREATION_MAX_SKILLS 128u
#define AC_PREWORLD_CREATION_MAX_PART_SWAPS 128u
#define AC_PREWORLD_CREATION_MAX_TEXTURE_OVERRIDES 256u
#define AC_PREWORLD_CREATION_MAX_PAL_SHIFTS 128u
#define AC_PREWORLD_CREATION_MAX_PALETTES 8u
#define AC_PREWORLD_CREATION_EXTENSION_MAGIC 0x31435041u /* 'APC1' */
#define AC_PREWORLD_CREATION_EXTENSION_SCHEMA 1u
#define AC_PREWORLD_CREATION_CATALOG_SCHEMA 1u
#define AC_PREWORLD_CREATION_STATE_SCHEMA 1u
#define AC_PREWORLD_CREATION_PROPOSAL_SCHEMA 1u
#define AC_PREWORLD_CREATION_REQUEST_SCHEMA 1u
#define AC_PREWORLD_CREATION_RESULT_SCHEMA 1u
#define AC_PREWORLD_DELETION_REQUEST_SCHEMA 1u

enum AcPreWorldMode {
    AC_PREWORLD_MODE_UNAVAILABLE = 0,
    AC_PREWORLD_MODE_CHARACTER_LIST = 1,
    AC_PREWORLD_MODE_CREATING = 2,
    AC_PREWORLD_MODE_ENTERING = 3,
    AC_PREWORLD_MODE_IN_WORLD = 4,
};

enum AcPreWorldSnapshotFlags {
    AC_PREWORLD_SNAPSHOT_NONE = 0,
    AC_PREWORLD_SNAPSHOT_VALID = 1u << 0,
    AC_PREWORLD_SNAPSHOT_COMPLETE = 1u << 1,
    AC_PREWORLD_SNAPSHOT_STALE = 1u << 2,
    AC_PREWORLD_SNAPSHOT_OVERFLOW = 1u << 3,
    AC_PREWORLD_SNAPSHOT_MALFORMED = 1u << 4,
};

enum AcPreWorldAvailabilityFlags {
    AC_PREWORLD_AVAILABLE_NONE = 0,
    AC_PREWORLD_AVAILABLE_SELECT = 1u << 0,
    AC_PREWORLD_AVAILABLE_ENTER = 1u << 1,
    AC_PREWORLD_AVAILABLE_CREATE = 1u << 2,
    AC_PREWORLD_AVAILABLE_DELETE = 1u << 3,
    AC_PREWORLD_AVAILABLE_SHUTDOWN = 1u << 4,
};

enum AcPreWorldCreationCatalogFlags {
    AC_PREWORLD_CREATION_CATALOG_NONE = 0,
    AC_PREWORLD_CREATION_CATALOG_VALID = 1u << 0,
    AC_PREWORLD_CREATION_CATALOG_COMPLETE = 1u << 1,
    AC_PREWORLD_CREATION_CATALOG_OVERFLOW = 1u << 2,
    AC_PREWORLD_CREATION_CATALOG_MALFORMED = 1u << 3,
    AC_PREWORLD_CREATION_CATALOG_BARBER = 1u << 4,  // v139: published for retail's barber page, in world
};

enum AcPreWorldCreationOptionKind {
    AC_PREWORLD_CREATION_OPTION_NONE = 0,
    AC_PREWORLD_CREATION_OPTION_START_AREA = 1,
    AC_PREWORLD_CREATION_OPTION_HERITAGE = 2,
    AC_PREWORLD_CREATION_OPTION_GENDER = 3,
    AC_PREWORLD_CREATION_OPTION_TEMPLATE = 4,
    AC_PREWORLD_CREATION_OPTION_SKILL = 5,
    AC_PREWORLD_CREATION_OPTION_HAIR_COLOR = 6,
    AC_PREWORLD_CREATION_OPTION_HAIR_STYLE = 7,
    AC_PREWORLD_CREATION_OPTION_EYE_COLOR = 8,
    AC_PREWORLD_CREATION_OPTION_EYES = 9,
    AC_PREWORLD_CREATION_OPTION_NOSE = 10,
    AC_PREWORLD_CREATION_OPTION_MOUTH = 11,
    AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE = 12,
    AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE = 13,
    AC_PREWORLD_CREATION_OPTION_TROUSERS_STYLE = 14,
    AC_PREWORLD_CREATION_OPTION_FOOTWEAR_STYLE = 15,
    AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR = 16,
};

enum AcPreWorldCreationOptionFlags {
    AC_PREWORLD_CREATION_OPTION_FLAG_NONE = 0,
    AC_PREWORLD_CREATION_OPTION_FLAG_LABEL_VALID = 1u << 0,
    AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID = 1u << 1,
    AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID1_VALID = 1u << 2,
    AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID = 1u << 3,
    AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID = 1u << 4,
    AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT = 1u << 5,
};

typedef struct AcPreWorldCreationOption {
    uint32_t kind;              // AcPreWorldCreationOptionKind
    uint32_t native_index;
    uint32_t heritage_key;
    uint32_t gender_key;
    uint32_t flags;             // AcPreWorldCreationOptionFlags
    uint32_t data_id0;
    uint32_t data_id1;
    int32_t value0;
    int32_t value1;
    uint32_t _reserved[3];
    char label[AC_PREWORLD_NAME_MAX];
} AcPreWorldCreationOption;

typedef struct AcPreWorldCreationCatalogHeader {
    uint32_t seq;
    uint32_t schema;
    uint32_t flags;             // AcPreWorldCreationCatalogFlags
    uint32_t bridge_epoch;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t content_hash_lo;
    uint32_t content_hash_hi;
    uint32_t option_count;
    uint32_t start_area_count;
    uint32_t heritage_count;
    uint32_t gender_count;
    uint32_t skill_count;
    uint32_t invalid_reason;    // AcPreWorldInvalidReason
    uint32_t _reserved[18];
} AcPreWorldCreationCatalogHeader;

typedef struct AcPreWorldCreationCatalog {
    AcPreWorldCreationCatalogHeader header;
    AcPreWorldCreationOption options[AC_PREWORLD_CREATION_MAX_OPTIONS];
} AcPreWorldCreationCatalog;

typedef struct AcPreWorldCreationProposal {
    uint32_t schema;
    uint32_t flags;
    uint32_t catalog_generation_lo;
    uint32_t catalog_generation_hi;
    uint32_t heritage_key;
    uint32_t gender_key;
    int32_t template_index;
    uint32_t start_area;
    int32_t eyes_index;
    int32_t nose_index;
    int32_t mouth_index;
    int32_t hair_color_index;
    int32_t eye_color_index;
    int32_t hair_style_index;
    int32_t headgear_style_index;
    int32_t headgear_color_index;
    int32_t shirt_style_index;
    int32_t shirt_color_index;
    int32_t trousers_style_index;
    int32_t trousers_color_index;
    int32_t footwear_style_index;
    int32_t footwear_color_index;
    float skin_shade;
    float hair_shade;
    float headgear_shade;
    float shirt_shade;
    float trousers_shade;
    float footwear_shade;
    uint32_t attributes[6];
    uint32_t skill_count;
    uint32_t skill_levels[AC_PREWORLD_CREATION_MAX_SKILLS];
    char requested_name[AC_PREWORLD_NAME_MAX];
    uint32_t _reserved[8];
} AcPreWorldCreationProposal;

enum AcPreWorldCreationStateFlags {
    AC_PREWORLD_CREATION_STATE_NONE = 0,
    AC_PREWORLD_CREATION_STATE_VALID = 1u << 0,
    AC_PREWORLD_CREATION_STATE_COMPLETE = 1u << 1,
    AC_PREWORLD_CREATION_STATE_PREVIEW_VALID = 1u << 2,
    AC_PREWORLD_CREATION_STATE_PREVIEW_OVERFLOW = 1u << 3,
    AC_PREWORLD_CREATION_STATE_PRIVILEGE_REJECTED = 1u << 4,
    AC_PREWORLD_CREATION_STATE_BARBER = 1u << 5,  // v139: retail's barber page, in world (AcBarberExtension)
};

typedef struct AcPreWorldCreationStateHeader {
    uint32_t seq;
    uint32_t schema;
    uint32_t flags;             // AcPreWorldCreationStateFlags
    uint32_t bridge_epoch;
    uint32_t catalog_generation_lo;
    uint32_t catalog_generation_hi;
    uint32_t state_generation_lo;
    uint32_t state_generation_hi;
    uint32_t content_hash_lo;
    uint32_t content_hash_hi;
    uint32_t total_attribute_credits;
    uint32_t remaining_attribute_credits;
    uint32_t total_skill_credits;
    uint32_t remaining_skill_credits;
    uint32_t verification_state;
    uint32_t name_entered;
    uint32_t preview_setup_id;
    uint32_t preview_part_count;
    uint32_t part_swap_count;
    uint32_t texture_override_count;
    uint32_t palette_shift_count;
    uint32_t palette_count;
    uint32_t invalid_reason;    // AcPreWorldInvalidReason
    uint32_t _reserved[9];
} AcPreWorldCreationStateHeader;

typedef struct AcPreWorldCreationState {
    AcPreWorldCreationStateHeader header;
    AcPreWorldCreationProposal echo;
    AcPartSwap part_swaps[AC_PREWORLD_CREATION_MAX_PART_SWAPS];
    AcTextureOverride texture_overrides[
        AC_PREWORLD_CREATION_MAX_TEXTURE_OVERRIDES];
    AcPalShift palette_shifts[AC_PREWORLD_CREATION_MAX_PAL_SHIFTS];
    AcPalette palettes[AC_PREWORLD_CREATION_MAX_PALETTES];
} AcPreWorldCreationState;

typedef struct AcPreWorldCreationRequest {
    uint32_t schema;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t _reserved;
    AcPreWorldCreationProposal proposal;
} AcPreWorldCreationRequest;

enum AcPreWorldCreationResultFlags {
    AC_PREWORLD_CREATION_RESULT_NONE = 0,
    AC_PREWORLD_CREATION_RESULT_VALID = 1u << 0,
    AC_PREWORLD_CREATION_RESULT_RETURNED_NAME_VALID = 1u << 1,
    AC_PREWORLD_CREATION_RESULT_AUTOMATIC_ENTRY = 1u << 2,
};

typedef struct AcPreWorldCreationResultDetail {
    uint32_t schema;
    uint32_t flags;             // AcPreWorldCreationResultFlags
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t verification_response;
    uint32_t result_gid;
    uint32_t _reserved[2];
    char returned_name[AC_PREWORLD_NAME_MAX];
} AcPreWorldCreationResultDetail;

typedef struct AcPreWorldCreationExtensionHeader {
    uint32_t magic;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t bridge_epoch;
    uint32_t catalog_offset;
    uint32_t catalog_size;
    uint32_t state_offset;
    uint32_t state_size;
    uint32_t request_offset;
    uint32_t request_size;
    uint32_t result_offset;
    uint32_t result_size;
    uint32_t _reserved[4];
} AcPreWorldCreationExtensionHeader;

typedef struct AcPreWorldCreationExtension {
    AcPreWorldCreationExtensionHeader header;
    AcPreWorldCreationCatalog catalog;
    AcPreWorldCreationState state;
    AcPreWorldCreationRequest request;
    AcPreWorldCreationResultDetail result;
} AcPreWorldCreationExtension;

typedef struct AcPreWorldDeletionRequest {
    uint32_t schema;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t _reserved;
    char confirmed_name[AC_PREWORLD_NAME_MAX];
} AcPreWorldDeletionRequest;

enum AcPreWorldInvalidReason {
    AC_PREWORLD_INVALID_NONE = 0,
    AC_PREWORLD_INVALID_SOURCE_UNAVAILABLE = 1,
    AC_PREWORLD_INVALID_MODE = 2,
    AC_PREWORLD_INVALID_ARRAY = 3,
    AC_PREWORLD_INVALID_OVERFLOW = 4,
    AC_PREWORLD_INVALID_DUPLICATE_GID = 5,
    AC_PREWORLD_INVALID_NAME = 6,
    AC_PREWORLD_INVALID_ACCESSOR = 7,
    AC_PREWORLD_INVALID_UNSTABLE = 8,
    AC_PREWORLD_INVALID_FAULT = 9,
};

enum AcPreWorldIdentityFlags {
    AC_PREWORLD_IDENTITY_NONE = 0,
    AC_PREWORLD_IDENTITY_VALID = 1u << 0,
    AC_PREWORLD_IDENTITY_DISPLAY_NAME_VALID = 1u << 1,
    AC_PREWORLD_IDENTITY_ENTER_ELIGIBLE = 1u << 2,
    AC_PREWORLD_IDENTITY_DELETE_ELIGIBLE = 1u << 3,
    AC_PREWORLD_IDENTITY_SOFT_DELETED = 1u << 4,
    AC_PREWORLD_IDENTITY_DELETED_SET = 1u << 5,
};

typedef struct AcPreWorldIdentity {
    uint32_t gid;
    uint32_t flags;             // AcPreWorldIdentityFlags
    uint32_t roster_order;
    uint32_t native_slot;
    uint32_t greyed_seconds;
    uint32_t _reserved[3];
    char raw_name[AC_PREWORLD_NAME_MAX];
    char display_name[AC_PREWORLD_NAME_MAX];
} AcPreWorldIdentity;

typedef struct AcPreWorldSnapshotHeader {
    uint32_t seq;
    uint32_t schema;
    uint32_t flags;             // AcPreWorldSnapshotFlags
    uint32_t bridge_epoch;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t content_hash_lo;
    uint32_t content_hash_hi;
    uint32_t mode;              // AcPreWorldMode
    uint32_t availability;      // AcPreWorldAvailabilityFlags
    uint32_t selected_gid;
    uint32_t allowed_characters;
    uint32_t active_count;
    uint32_t deleted_count;
    uint32_t identity_count;
    uint32_t invalid_reason;    // AcPreWorldInvalidReason
    uint32_t stale_ticks;
    uint32_t native_set_status;
    uint32_t _reserved[6];
} AcPreWorldSnapshotHeader;

typedef struct AcPreWorldSnapshot {
    AcPreWorldSnapshotHeader header;
    AcPreWorldIdentity identities[AC_PREWORLD_MAX_IDENTITIES];
} AcPreWorldSnapshot;

enum AcPreWorldOperation {
    AC_PREWORLD_OPERATION_NONE = 0,
    AC_PREWORLD_OPERATION_SELECT = 1,
    AC_PREWORLD_OPERATION_ENTER = 2,
    AC_PREWORLD_OPERATION_SHUTDOWN = 3,
    AC_PREWORLD_OPERATION_BEGIN_CREATE = 4,
    AC_PREWORLD_OPERATION_APPLY_PROPOSAL = 5,
    AC_PREWORLD_OPERATION_RANDOMIZE = 6,
    AC_PREWORLD_OPERATION_SUBMIT_CREATE = 7,
    AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES = 8,
    AC_PREWORLD_OPERATION_CANCEL_CREATE = 9,
    AC_PREWORLD_OPERATION_DELETE = 10,
};

enum AcPreWorldDispatchState {
    AC_PREWORLD_DISPATCH_NONE = 0,
    AC_PREWORLD_DISPATCH_ACCEPTED_NOT_DISPATCHED = 1,
    AC_PREWORLD_DISPATCH_DISPATCHED_AWAITING = 2,
    AC_PREWORLD_DISPATCH_TERMINAL = 3,
};

enum AcPreWorldTerminalState {
    AC_PREWORLD_TERMINAL_NONE = 0,
    AC_PREWORLD_TERMINAL_SUCCEEDED = 1,
    AC_PREWORLD_TERMINAL_REJECTED = 2,
    AC_PREWORLD_TERMINAL_INVALID_REQUEST = 3,
    AC_PREWORLD_TERMINAL_UNAVAILABLE = 4,
    AC_PREWORLD_TERMINAL_INDETERMINATE = 5,
    AC_PREWORLD_TERMINAL_CANCELLED_BEFORE_DISPATCH = 6,
};

enum AcPreWorldOperationError {
    AC_PREWORLD_ERROR_NONE = 0,
    AC_PREWORLD_ERROR_STALE_BRIDGE_EPOCH = 1,
    AC_PREWORLD_ERROR_STALE_GENERATION = 2,
    AC_PREWORLD_ERROR_INVALID_TARGET = 3,
    AC_PREWORLD_ERROR_INVALID_OPERATION = 4,
    AC_PREWORLD_ERROR_SNAPSHOT_UNAVAILABLE = 5,
    AC_PREWORLD_ERROR_NOT_ELIGIBLE = 6,
    AC_PREWORLD_ERROR_NATIVE_NOT_READY = 7,
    AC_PREWORLD_ERROR_NATIVE_REJECTED = 8,
    AC_PREWORLD_ERROR_NATIVE_EXCEPTION = 9,
    AC_PREWORLD_ERROR_TIMEOUT = 10,
    AC_PREWORLD_ERROR_MODE_CHANGED = 11,
    AC_PREWORLD_ERROR_RESULT_BACKPRESSURE = 12,
    AC_PREWORLD_ERROR_BRIDGE_RESET = 13,
    AC_PREWORLD_ERROR_CATALOG_UNAVAILABLE = 14,
    AC_PREWORLD_ERROR_STALE_CATALOG = 15,
    AC_PREWORLD_ERROR_INVALID_PROPOSAL = 16,
    AC_PREWORLD_ERROR_PRIVILEGE_REQUEST = 17,
    AC_PREWORLD_ERROR_NAME_REJECTED = 18,
    AC_PREWORLD_ERROR_ROSTER_FULL = 19,
    AC_PREWORLD_ERROR_CREDIT_CONFIRMATION_REQUIRED = 20,
    AC_PREWORLD_ERROR_VERIFICATION_REJECTED = 21,
    AC_PREWORLD_ERROR_NAME_CONFIRMATION_MISMATCH = 22,
};

enum AcPreWorldResultFlags {
    AC_PREWORLD_RESULT_NONE = 0,
    AC_PREWORLD_RESULT_TERMINAL = 1u << 0,
    AC_PREWORLD_RESULT_RECONCILED = 1u << 1,
};

typedef struct AcPreWorldOperationMailbox {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t terminal_ack_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t expected_generation_lo;
    uint32_t expected_generation_hi;
    uint32_t operation;         // AcPreWorldOperation
    uint32_t target_gid;
    uint32_t dispatch_state;    // AcPreWorldDispatchState
    uint32_t terminal_request_seq;
    uint32_t terminal_result_seq;
    uint32_t terminal_state;    // AcPreWorldTerminalState
    uint32_t _reserved;
} AcPreWorldOperationMailbox;

typedef struct AcPreWorldOperationResultControl {
    uint32_t seq;
    uint32_t schema;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t result_publish_seq;
    uint32_t _reserved[3];
} AcPreWorldOperationResultControl;

typedef struct AcPreWorldOperationResult {
    uint32_t published_seq;
    uint32_t request_seq;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t submitted_bridge_epoch;
    uint32_t observed_generation_lo;
    uint32_t observed_generation_hi;
    uint32_t operation;
    uint32_t target_gid;
    uint32_t terminal_state;    // AcPreWorldTerminalState
    uint32_t error_code;        // AcPreWorldOperationError
    uint32_t native_result;
    uint32_t observed_mode;     // AcPreWorldMode
    uint32_t observed_selected_gid;
    uint32_t _reserved[2];
} AcPreWorldOperationResult;

typedef struct AcPreWorldExtensionHeader {
    uint32_t magic;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t bridge_epoch;
    uint32_t snapshot_offset;
    uint32_t snapshot_size;
    uint32_t mailbox_offset;
    uint32_t mailbox_size;
    uint32_t result_control_offset;
    uint32_t result_control_size;
    uint32_t result_offset;
    uint32_t result_size;
} AcPreWorldExtensionHeader;

typedef struct AcPreWorldExtension {
    AcPreWorldExtensionHeader header;
    AcPreWorldSnapshot snapshot;
    AcPreWorldOperationMailbox mailbox;
    AcPreWorldOperationResultControl result_control;
    AcPreWorldOperationResult result;
    AcPreWorldCreationExtension creation;
    AcPreWorldDeletionRequest deletion_request;
} AcPreWorldExtension;

// ----------------------------------------------------------------------------
// MCP-owned in-world action mailbox (ADR 0043, protocol v90).
//
// The UE product path owns AcInput, whose one-shot channels (object command,
// chat, magic cast, combat, logoff) only fire under AcBridge_ApplyInput's
// enabled+heartbeat gate -- i.e. while UE is running and writing input.seq.
// Headless (MCP-driven, no UE) that gate is always closed, which is why the MCP
// action tools historically drove the client through Frida. This extension is a
// SECOND owner for those same client calls: MCP publishes one action here, the
// bridge consumes it on its EndScene pump INDEPENDENTLY of the UE input gate and
// dispatches to the same client-owned wrappers (ApplyObjectCommand,
// ApplyMagicCast, ApplyChatCommand, the g_setModeReq combat path, ApplyLogoff),
// then echoes a terminal result. One action is outstanding at a time.
//
// Discipline (no bridge-side mutex; the render thread must never block):
//   * Each writer serializes its writes under the existing Global\AC1Bridge.InputMutex.
//   * Request publish is a seqlock on publish_seq: the writer sets it ODD (writing),
//     stores request_id + operation + payload, then sets it to the next EVEN
//     value (published). The bridge reads publish_seq (even, newer than the last
//     it accepted), snapshots the payload, re-reads publish_seq to confirm it did
//     not change mid-snapshot, then runs the op and sets accepted_seq.
//   * Result publish is a seqlock on result_control.seq (ODD while the bridge
//     writes the result, EVEN when stable), with result_publish_seq echoing the
//     mailbox publish_seq the result answers. The writer polls until result_publish_seq
//     matches its request and result.request_id agrees, then reads the outcome.
//   * publish_seq/accepted_seq are latched at bridge attach so stale shared
//     memory from a crashed session is never replayed as a fresh action.
//   * Writers: the MCP server (mcp/ac_mcp_server.py) and, since the ac.LightingMenu
//     client clock, the UE editor (FAcBridgeInputWriter::SubmitLightingPhase, and since v137
//     SubmitWeatherDayGroup). Both
//     serialize under the same InputMutex and both may reclaim a slot whose result
//     the bridge has already published; a writer that finds publish_seq moved past
//     its own request treats it as superseded (no result will come) and re-issues.
#define AC_ACTION_MAILBOX_SCHEMA 1u
#define AC_ACTION_RESULT_SCHEMA  1u
#define AC_ACTION_CHAT_MAX       AC_CHAT_COMMAND_MAX  /* v110: one cap for both chat channels (was 256) */
#define AC_ACTION_PATH_MAX       260u  /* MAX_PATH for CAPTURE_FRAME output (incl NUL) */

enum AcActionOperation {
    AC_ACTION_OP_NONE               = 0,
    AC_ACTION_OP_SELECT             = 1, // select object (AcUseVerb SELECT); iid 0 deselects
    AC_ACTION_OP_USE                = 2, // select + use (AcUseVerb USE)
    AC_ACTION_OP_EXAMINE            = 3, // select + identify/appraise (AcUseVerb EXAMINE)
    AC_ACTION_OP_CAST_SPELL         = 4, // cast spell_id; flags AC_ACTION_FLAG_TARGETED uses object_iid
    AC_ACTION_OP_SEND_COMMAND       = 5, // chat/admin line (chat_command)
    AC_ACTION_OP_SET_COMBAT_MODE    = 6, // combat_mode via the g_setModeReq path
    AC_ACTION_OP_LOG_OFF            = 7, // return in-world character to the character list
    AC_ACTION_OP_CAPTURE_FRAME      = 8, // write one backbuffer PNG to capture_path
    AC_ACTION_OP_SET_LIGHTING_PHASE = 9, // apply/restore an outdoor lighting phase
    AC_ACTION_OP_SET_RENDER_POLICY  = 10, // ADR 0044: render_policy (AcClientRenderPolicy) for a live client
    AC_ACTION_OP_SET_WEATHER_DAY_GROUP = 11, // v137: pin/restore the client's weather day group (weather_day_group)
};

// v137 SET_WEATHER_DAY_GROUP: representative Dereth day groups, one per kind. Indices are the
// 20-profile table the bridge classifies weather by (re/offsets/weather.md; datpipe
// export-weather): 0 is Sunny, 12 Cloudy, 3 Rainy (storm-capable). A pin is accepted only on a
// 20-group sky; it holds across frames until restore or eject.
#define AC_WEATHER_DAY_GROUP_CLEAR  0u
#define AC_WEATHER_DAY_GROUP_CLOUDY 12u
#define AC_WEATHER_DAY_GROUP_RAIN   3u

// ADR 0044 render policy a consumer (the editor toolbar, the MCP tool) asks a LIVE client to
// adopt. It sets the two bridge-owned inputs of the render-mode policy -- the dev opt-in and
// the window hide -- so the mode follows on the next DoFrameSleep tick. The render consumers
// that force RENDER (Original View, CAPTURE_FRAME, Decal, eject) still win while active.
// The same three values are what a launch passes as AC_BRIDGE_SIM_ONLY / AC_BRIDGE_HIDE.
enum AcClientRenderPolicy {
    AC_RENDER_POLICY_VISIBLE_RENDER   = 0, // window shown, the client renders its own scene
    AC_RENDER_POLICY_VISIBLE_SIM_ONLY = 1, // window shown (frozen last frame), render span skipped
    AC_RENDER_POLICY_HIDDEN_SIM_ONLY  = 2, // window hidden by policy, render span skipped
};

enum AcActionRequestFlags {
    AC_ACTION_FLAG_NONE            = 0,
    AC_ACTION_FLAG_TARGETED        = 1u << 0, // CAST_SPELL: object_iid is the cast target
    AC_ACTION_FLAG_LIGHTING_RESTORE= 1u << 1, // SET_LIGHTING_PHASE: restore instead of apply
    AC_ACTION_FLAG_WEATHER_RESTORE = 1u << 2, // SET_WEATHER_DAY_GROUP: release the pin instead of applying one
};

enum AcActionTerminalState {
    AC_ACTION_TERMINAL_NONE            = 0,
    AC_ACTION_TERMINAL_SUCCEEDED       = 1, // the client call ran (dispatched)
    AC_ACTION_TERMINAL_REJECTED        = 2, // the client refused / no-op'd the request
    AC_ACTION_TERMINAL_INVALID_REQUEST = 3, // malformed operation/payload
    AC_ACTION_TERMINAL_UNAVAILABLE     = 4, // not in-world / required singleton null
};

enum AcActionError {
    AC_ACTION_ERROR_NONE               = 0,
    AC_ACTION_ERROR_INVALID_OPERATION  = 1,
    AC_ACTION_ERROR_NOT_IN_WORLD       = 2,  // no player instance yet
    AC_ACTION_ERROR_OBJECT_NOT_RESOLVED= 3,  // selection did not stick for a nonzero iid
    AC_ACTION_ERROR_MAGIC_SYSTEM_NULL  = 4,  // CAST_SPELL with no magic-system singleton
    AC_ACTION_ERROR_COMM_NOT_READY     = 5,  // SEND_COMMAND with no communication system
    AC_ACTION_ERROR_CHAT_INVALID       = 6,  // empty / oversized / non-UTF8 chat line
    AC_ACTION_ERROR_CAPTURE_FAILED     = 7,  // backbuffer capture or PNG write failed
    AC_ACTION_ERROR_LIGHTING_FAILED    = 8,  // lighting phase apply/restore failed
    AC_ACTION_ERROR_NATIVE_EXCEPTION   = 9,  // a client call raised (caught by the bridge)
    AC_ACTION_ERROR_BRIDGE_RESET       = 10, // superseded by a bridge re-attach
    AC_ACTION_ERROR_RENDER_POLICY_FAILED = 11, // SET_RENDER_POLICY: unknown policy or the window could not be (un)hidden
    AC_ACTION_ERROR_WEATHER_FAILED     = 12, // SET_WEATHER_DAY_GROUP: no sky, not a 20-group sky, index out of range, or no hook
};

// writer (MCP server or UE editor) -> bridge. One outstanding action. Fixed 2376 bytes (v110; 584 before).
typedef struct AcActionOperationMailbox {
    uint32_t publish_seq;      // seqlock: ODD while the writer writes, EVEN when published; 0 = none
    uint32_t accepted_seq;     // bridge echoes the publish_seq it has consumed
    uint32_t terminal_ack_seq; // the writer echoes result.published_seq it has read (frees the slot)
    uint32_t schema;           // AC_ACTION_MAILBOX_SCHEMA
    uint32_t request_id_lo;    // opaque correlation id (lo/hi), reflected in the result
    uint32_t request_id_hi;
    uint32_t operation;        // AcActionOperation
    uint32_t flags;            // AcActionRequestFlags
    uint32_t object_iid;       // SELECT/USE/EXAMINE target, or CAST target when TARGETED
    uint32_t verb;             // AcUseVerb for object commands (SELECT/USE/EXAMINE set it)
    uint32_t spell_id;         // CAST_SPELL
    uint32_t combat_mode;      // SET_COMBAT_MODE (retail COMBAT_MODE bit)
    uint32_t lighting_phase;   // SET_LIGHTING_PHASE index (ignored when LIGHTING_RESTORE)
    uint32_t render_policy;    // SET_RENDER_POLICY: AcClientRenderPolicy
    uint32_t requester_pid;    // SET_RENDER_POLICY: process to watch for the hidden-window re-show (0 = none)
    uint32_t weather_day_group;// SET_WEATHER_DAY_GROUP index (v137, was _reserved[0]; ignored when WEATHER_RESTORE)
                               // -> 16 u32 header (64 bytes)
    char     chat_command[AC_ACTION_CHAT_MAX]; // SEND_COMMAND line, NUL-terminated (2048, v110)
    char     capture_path[AC_ACTION_PATH_MAX]; // CAPTURE_FRAME output path, NUL-terminated (260)
    uint32_t _tail_pad;        // pad 2372 -> 2376 to keep the struct 8-byte aligned
} AcActionOperationMailbox;

typedef struct AcActionOperationResultControl {
    uint32_t seq;               // seqlock over the result: ODD while the bridge writes it
    uint32_t schema;            // AC_ACTION_RESULT_SCHEMA
    uint32_t result_publish_seq;// the mailbox.publish_seq this result answers (0 = none yet)
    uint32_t _reserved[5];      // -> 32 bytes
} AcActionOperationResultControl;

// bridge -> writer. The outcome of the last consumed action. Fixed 64 bytes.
typedef struct AcActionOperationResult {
    uint32_t published_seq;    // == the mailbox.publish_seq answered (mirrors result_publish_seq)
    uint32_t request_seq;      // == published_seq (kept for symmetry with the other mailboxes)
    uint32_t request_id_lo;    // reflected request id
    uint32_t request_id_hi;
    uint32_t operation;        // the AcActionOperation that ran
    uint32_t terminal_state;   // AcActionTerminalState
    uint32_t error_code;       // AcActionError
    uint32_t native_result;    // op-specific primary echo (selected iid / applied mode / chat ret)
    uint32_t detail_a;         // op-specific (SELECT/USE/EXAMINE: selected iid; CAPTURE: width; WEATHER: pinned group)
    uint32_t detail_b;         // op-specific (CAPTURE: height; LIGHTING: applied phase; WEATHER: day-group count)
    uint32_t detail_c;         // op-specific (CAPTURE: pitch; WEATHER: the group the client computed)
    uint32_t detail_d;         // op-specific (CAPTURE: D3D format)
    uint32_t _reserved[4];     // -> 64 bytes
} AcActionOperationResult;

typedef struct AcActionExtension {
    AcActionOperationMailbox mailbox;              // 584
    AcActionOperationResultControl result_control; // 32
    AcActionOperationResult result;                // 64
} AcActionExtension;                               // 680 bytes total

// Client-authored retail item shortcuts (ADR 0017 P8, protocol v52). The
// source has exactly 18 entries, and every one is an ordinary shortcut: slot
// zero is retail's first (key 1), slot 17 its last (v132; #2585). The
// INVENTORY kind is retained for the ABI but no longer published. A nonzero spell id is
// preserved as unsupported source data and is never promoted into this
// item-only presentation.
#define AC_ITEM_SHORTCUT_SCHEMA 1u
#define AC_ITEM_SHORTCUT_MAILBOX_SCHEMA 1u
#define AC_ITEM_SHORTCUT_RESULT_SCHEMA 1u
#define AC_ITEM_SHORTCUT_SLOT_COUNT 18u

enum AcItemShortcutSnapshotFlags {
    AC_ITEM_SHORTCUT_SNAPSHOT_NONE = 0,
    AC_ITEM_SHORTCUT_SNAPSHOT_VALID = 1u << 0,
    AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE = 1u << 1,
};

enum AcItemShortcutKind {
    AC_ITEM_SHORTCUT_EMPTY = 0,
    AC_ITEM_SHORTCUT_INVENTORY = 1,
    AC_ITEM_SHORTCUT_ITEM = 2,
    AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL = 3,
};

enum AcItemShortcutFlags {
    AC_ITEM_SHORTCUT_FLAG_NONE = 0,
    AC_ITEM_SHORTCUT_FLAG_OCCUPIED = 1u << 0,
    AC_ITEM_SHORTCUT_FLAG_CLIENT_GHOSTED = 1u << 1,
    AC_ITEM_SHORTCUT_FLAG_AVAILABLE = 1u << 2,
    AC_ITEM_SHORTCUT_FLAG_COOLDOWN_ACTIVE = 1u << 3,
};

enum AcItemShortcutAction {
    AC_ITEM_SHORTCUT_ACTION_NONE = 0,
    AC_ITEM_SHORTCUT_ACTION_ASSIGN = 1,
    AC_ITEM_SHORTCUT_ACTION_REMOVE = 2,
};

enum AcItemShortcutDispatchState {
    AC_ITEM_SHORTCUT_DISPATCH_NONE = 0,
    AC_ITEM_SHORTCUT_DISPATCH_ACCEPTED = 1,
    AC_ITEM_SHORTCUT_DISPATCH_TERMINAL = 2,
};

enum AcItemShortcutTerminalState {
    AC_ITEM_SHORTCUT_TERMINAL_NONE = 0,
    AC_ITEM_SHORTCUT_TERMINAL_SUCCEEDED = 1,
    AC_ITEM_SHORTCUT_TERMINAL_REJECTED = 2,
    AC_ITEM_SHORTCUT_TERMINAL_UNAVAILABLE = 3,
    AC_ITEM_SHORTCUT_TERMINAL_INDETERMINATE = 4,
};

enum AcItemShortcutError {
    AC_ITEM_SHORTCUT_ERROR_NONE = 0,
    AC_ITEM_SHORTCUT_ERROR_STALE_EPOCH = 1,
    AC_ITEM_SHORTCUT_ERROR_STALE_GENERATION = 2,
    AC_ITEM_SHORTCUT_ERROR_INVALID_REQUEST = 3,
    AC_ITEM_SHORTCUT_ERROR_SOURCE_NOT_FOUND = 4,
    AC_ITEM_SHORTCUT_ERROR_NATIVE_NOT_READY = 5,
    AC_ITEM_SHORTCUT_ERROR_NATIVE_REJECTED = 6,
    AC_ITEM_SHORTCUT_ERROR_NATIVE_EXCEPTION = 7,
    AC_ITEM_SHORTCUT_ERROR_RESULT_BACKPRESSURE = 8,
};

enum AcItemShortcutResultFlags {
    AC_ITEM_SHORTCUT_RESULT_NONE = 0,
    AC_ITEM_SHORTCUT_RESULT_TERMINAL = 1u << 0,
    AC_ITEM_SHORTCUT_RESULT_RECONCILED = 1u << 1,
};

typedef struct AcItemShortcutSlot {
    uint32_t index;
    uint32_t kind;                 // AcItemShortcutKind
    uint32_t object_iid;
    uint32_t spell_id;
    uint32_t flags;                // AcItemShortcutFlags
    uint32_t cooldown_id;
    float cooldown_duration;
    float cooldown_remaining;
} AcItemShortcutSlot;

typedef struct AcItemShortcutSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;                // AcItemShortcutSnapshotFlags
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t slot_count;
    uint32_t occupied_count;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t _reserved[3];
    AcItemShortcutSlot slots[AC_ITEM_SHORTCUT_SLOT_COUNT];
} AcItemShortcutSnapshot;

typedef struct AcItemShortcutMailbox {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t terminal_ack_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t expected_generation_lo;
    uint32_t expected_generation_hi;
    uint32_t action;               // AcItemShortcutAction
    uint32_t slot_index;
    uint32_t object_iid;
    uint32_t dispatch_state;       // AcItemShortcutDispatchState
    uint32_t terminal_request_seq;
    uint32_t terminal_result_seq;
    uint32_t terminal_state;       // AcItemShortcutTerminalState
    uint32_t error_code;           // AcItemShortcutError
    uint32_t _reserved[2];
} AcItemShortcutMailbox;

typedef struct AcItemShortcutResultControl {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t bridge_epoch;
    uint32_t result_publish_seq;
    uint32_t flags;
    uint32_t _reserved[2];
} AcItemShortcutResultControl;

typedef struct AcItemShortcutResult {
    uint32_t published_seq;
    uint32_t request_seq;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t submitted_bridge_epoch;
    uint32_t submitted_player_epoch;
    uint32_t action;
    uint32_t slot_index;
    uint32_t object_iid;
    uint32_t terminal_state;
    uint32_t error_code;
    uint32_t flags;
    uint32_t before_object_iid;
    uint32_t after_object_iid;
    uint32_t observed_generation_lo;
    uint32_t observed_generation_hi;
} AcItemShortcutResult;

typedef struct AcItemShortcutExtension {
    AcItemShortcutSnapshot snapshot;
    AcItemShortcutMailbox mailbox;
    AcItemShortcutResultControl result_control;
    AcItemShortcutResult result;
} AcItemShortcutExtension;

// Client-authored per-character gameplay options (ADR 0021 P4, protocol v56).
// The client owns all 53 indexed values (0-52). Mattekar publishes the complete bitset
// and writes the options retail's own Options pages offer (the allowlist below).
#define AC_PLAYER_OPTION_SCHEMA 1u
#define AC_PLAYER_OPTION_MAILBOX_SCHEMA 1u
#define AC_PLAYER_OPTION_RESULT_SCHEMA 1u
#define AC_PLAYER_OPTION_COUNT 53u

enum AcPlayerOptionId {
    AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK = 0,
    AC_PLAYER_OPTION_IGNORE_ALLEGIANCE_REQUESTS = 1,
    AC_PLAYER_OPTION_IGNORE_FELLOWSHIP_REQUESTS = 2,
    AC_PLAYER_OPTION_IGNORE_TRADE_REQUESTS = 3,
    AC_PLAYER_OPTION_DISABLE_MOST_WEATHER_EFFECTS = 4,
    AC_PLAYER_OPTION_KEEP_TARGET_IN_VIEW = 7,
    AC_PLAYER_OPTION_AUTO_TARGET = 13,
    AC_PLAYER_OPTION_VIVID_TARGETING_INDICATOR = 14,  // v131 (#2398)
    AC_PLAYER_OPTION_FELLOWSHIP_SHARE_XP = 15,
    AC_PLAYER_OPTION_FELLOWSHIP_SHARE_LOOT = 17,
    AC_PLAYER_OPTION_FELLOWSHIP_AUTO_ACCEPT_REQUESTS = 18,
    AC_PLAYER_OPTION_COORDINATES_ON_RADAR = 20,
    AC_PLAYER_OPTION_USE_CRAFT_SUCCESS_DIALOG = 26,
    AC_PLAYER_OPTION_DISPLAY_TIMESTAMPS = 33,
    AC_PLAYER_OPTION_SALVAGE_MULTIPLE = 34,
    AC_PLAYER_OPTION_APPEAR_OFFLINE = 39,
};

// The writable allowlist as the snapshot's supported_lo / supported_hi words publish it. A reader
// accepts a snapshot only when they match exactly, so a change here is a protocol bump. The one
// definition the bridge and UE share. v197 (#7119): every option retail's Options > Character page
// shows, 0-48, 50 and 52 (39, Appear Offline, is on it too); 49 and 51 are on no page.
#define AC_PLAYER_OPTION_SUPPORTED_LO 0xFFFFFFFFu
#define AC_PLAYER_OPTION_SUPPORTED_HI (((1u << (49u - 32u)) - 1u) | (1u << (50u - 32u)) | (1u << (52u - 32u)))

enum AcPlayerOptionSnapshotFlags {
    AC_PLAYER_OPTION_SNAPSHOT_NONE = 0,
    AC_PLAYER_OPTION_SNAPSHOT_VALID = 1u << 0,
    AC_PLAYER_OPTION_SNAPSHOT_COMPLETE = 1u << 1,
};

enum AcPlayerOptionDispatchState {
    AC_PLAYER_OPTION_DISPATCH_NONE = 0,
    AC_PLAYER_OPTION_DISPATCH_ACCEPTED = 1,
    AC_PLAYER_OPTION_DISPATCH_NATIVE = 2,
    AC_PLAYER_OPTION_DISPATCH_TERMINAL = 3,
};

enum AcPlayerOptionTerminalState {
    AC_PLAYER_OPTION_TERMINAL_NONE = 0,
    AC_PLAYER_OPTION_TERMINAL_SUCCEEDED = 1,
    AC_PLAYER_OPTION_TERMINAL_REJECTED = 2,
    AC_PLAYER_OPTION_TERMINAL_UNAVAILABLE = 3,
    AC_PLAYER_OPTION_TERMINAL_INDETERMINATE = 4,
};

enum AcPlayerOptionError {
    AC_PLAYER_OPTION_ERROR_NONE = 0,
    AC_PLAYER_OPTION_ERROR_STALE_EPOCH = 1,
    AC_PLAYER_OPTION_ERROR_STALE_PLAYER = 2,
    AC_PLAYER_OPTION_ERROR_STALE_GENERATION = 3,
    AC_PLAYER_OPTION_ERROR_INVALID_REQUEST = 4,
    AC_PLAYER_OPTION_ERROR_UNSUPPORTED = 5,
    AC_PLAYER_OPTION_ERROR_NATIVE_NOT_READY = 6,
    AC_PLAYER_OPTION_ERROR_NATIVE_SET_REJECTED = 7,
    AC_PLAYER_OPTION_ERROR_NATIVE_EVENT_REJECTED = 8,
    AC_PLAYER_OPTION_ERROR_NATIVE_EXCEPTION = 9,
    AC_PLAYER_OPTION_ERROR_RESULT_BACKPRESSURE = 10,
    AC_PLAYER_OPTION_ERROR_TIMEOUT = 11,
};

enum AcPlayerOptionResultFlags {
    AC_PLAYER_OPTION_RESULT_NONE = 0,
    AC_PLAYER_OPTION_RESULT_TERMINAL = 1u << 0,
    AC_PLAYER_OPTION_RESULT_RECONCILED = 1u << 1,
};

typedef struct AcPlayerOptionSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t supported_lo;
    uint32_t supported_hi;
    uint32_t values_lo;
    uint32_t values_hi;
    uint32_t defaults_lo;
    uint32_t defaults_hi;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t _reserved[3];
} AcPlayerOptionSnapshot;

typedef struct AcPlayerOptionMailbox {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t terminal_ack_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t expected_generation_lo;
    uint32_t expected_generation_hi;
    uint32_t option_id;
    uint32_t desired_value;
    uint32_t dispatch_state;
    uint32_t terminal_request_seq;
    uint32_t terminal_result_seq;
    uint32_t terminal_state;
    uint32_t error_code;
    uint32_t _reserved[2];
} AcPlayerOptionMailbox;

typedef struct AcPlayerOptionResultControl {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t bridge_epoch;
    uint32_t result_publish_seq;
    uint32_t flags;
    uint32_t _reserved[2];
} AcPlayerOptionResultControl;

typedef struct AcPlayerOptionResult {
    uint32_t published_seq;
    uint32_t request_seq;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t submitted_bridge_epoch;
    uint32_t submitted_player_epoch;
    uint32_t submitted_player_iid;
    uint32_t submitted_generation_lo;
    uint32_t submitted_generation_hi;
    uint32_t option_id;
    uint32_t desired_value;
    uint32_t terminal_state;
    uint32_t error_code;
    uint32_t native_result;
    uint32_t flags;
    uint32_t before_value;
    uint32_t after_value;
    uint32_t observed_bridge_epoch;
    uint32_t observed_player_epoch;
    uint32_t observed_player_iid;
    uint32_t observed_generation_lo;
    uint32_t observed_generation_hi;
    uint32_t _reserved[2];
} AcPlayerOptionResult;

typedef struct AcPlayerOptionExtension {
    AcPlayerOptionSnapshot snapshot;
    AcPlayerOptionMailbox mailbox;
    AcPlayerOptionResultControl result_control;
    AcPlayerOptionResult result;
} AcPlayerOptionExtension;

// ADR 0034 P0/P1: native Social transport. Schema 1 carries Fellowship first;
// later tabs append their own bounded records without changing these offsets.
#define AC_SOCIAL_SCHEMA 1u
#define AC_SOCIAL_MAILBOX_SCHEMA 1u
#define AC_SOCIAL_RESULT_SCHEMA 1u
#define AC_ALLEGIANCE_SCHEMA 1u
#define AC_FRIENDS_SCHEMA 1u
#define AC_SQUELCH_SCHEMA 1u
#define AC_SOCIAL_NAME_MAX 64u
#define AC_FELLOWSHIP_MAX_MEMBERS 9u
#define AC_ALLEGIANCE_MAX_VASSALS 32u
#define AC_FRIENDS_MAX_ENTRIES 100u
#define AC_SQUELCH_MAX_ENTRIES 100u

enum AcSocialSnapshotFlags {
    AC_SOCIAL_SNAPSHOT_VALID = 1u << 0,
    AC_SOCIAL_SNAPSHOT_COMPLETE = 1u << 1,
    AC_SOCIAL_FELLOWSHIP_PRESENT = 1u << 2,
    AC_SOCIAL_FELLOWSHIP_INVITE_PENDING = 1u << 3,
};

enum AcFellowshipFlags {
    AC_FELLOWSHIP_SHARE_XP = 1u << 0,
    AC_FELLOWSHIP_EVEN_XP_SPLIT = 1u << 1,
    AC_FELLOWSHIP_OPEN = 1u << 2,
    AC_FELLOWSHIP_LOCKED = 1u << 3,
};

enum AcSocialOperation {
    AC_SOCIAL_OPERATION_NONE = 0,
    AC_SOCIAL_OPERATION_CREATE_FELLOWSHIP = 1,
    AC_SOCIAL_OPERATION_RECRUIT_FELLOW = 2,
    AC_SOCIAL_OPERATION_DISMISS_FELLOW = 3,
    AC_SOCIAL_OPERATION_ASSIGN_FELLOWSHIP_LEADER = 4,
    AC_SOCIAL_OPERATION_SET_FELLOWSHIP_OPEN = 5,
    AC_SOCIAL_OPERATION_QUIT_FELLOWSHIP = 6,
    AC_SOCIAL_OPERATION_DISBAND_FELLOWSHIP = 7,
    AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE = 8,
    AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE = 9,
    AC_SOCIAL_OPERATION_BREAK_ALLEGIANCE = 10,
      AC_SOCIAL_OPERATION_KICK_VASSAL = 11,
      AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE = 12,
      AC_SOCIAL_OPERATION_ADD_FRIEND = 13,
      AC_SOCIAL_OPERATION_REMOVE_FRIEND = 14,
      AC_SOCIAL_OPERATION_SQUELCH_CHARACTER = 15,
      AC_SOCIAL_OPERATION_SQUELCH_ACCOUNT = 16,
      AC_SOCIAL_OPERATION_REMOVE_SQUELCH = 17,
};

enum AcSocialDispatchState {
    AC_SOCIAL_DISPATCH_NONE = 0,
    AC_SOCIAL_DISPATCH_ACCEPTED = 1,
    AC_SOCIAL_DISPATCH_NATIVE = 2,
    AC_SOCIAL_DISPATCH_TERMINAL = 3,
};

enum AcSocialTerminalState {
    AC_SOCIAL_TERMINAL_NONE = 0,
    AC_SOCIAL_TERMINAL_SUCCEEDED = 1,
    AC_SOCIAL_TERMINAL_REJECTED = 2,
    AC_SOCIAL_TERMINAL_UNAVAILABLE = 3,
    AC_SOCIAL_TERMINAL_INDETERMINATE = 4,
};

enum AcSocialOperationError {
    AC_SOCIAL_ERROR_NONE = 0,
    AC_SOCIAL_ERROR_STALE_EPOCH = 1,
    AC_SOCIAL_ERROR_STALE_PLAYER = 2,
    AC_SOCIAL_ERROR_STALE_GENERATION = 3,
    AC_SOCIAL_ERROR_INVALID_REQUEST = 4,
    AC_SOCIAL_ERROR_INELIGIBLE = 5,
    AC_SOCIAL_ERROR_NATIVE_NOT_READY = 6,
    AC_SOCIAL_ERROR_NATIVE_REJECTED = 7,
    AC_SOCIAL_ERROR_NATIVE_EXCEPTION = 8,
    AC_SOCIAL_ERROR_RESULT_BACKPRESSURE = 9,
    AC_SOCIAL_ERROR_TIMEOUT = 10,
    // v130: the server answered the request with a WeenieError that refuses it; the code is
    // AcSocialOperationResult.server_error.
    AC_SOCIAL_ERROR_SERVER_REFUSED = 11,
};

enum AcSocialResultFlags {
    AC_SOCIAL_RESULT_NONE = 0,
    AC_SOCIAL_RESULT_TERMINAL = 1u << 0,
    AC_SOCIAL_RESULT_RECONCILED = 1u << 1,
};

typedef struct AcFellowshipMember {
    uint32_t object_id;
    uint32_t level;
    uint32_t cached_cp;
    uint32_t cached_luminance;
    uint32_t share_loot_flags;
    uint32_t max_health;
    uint32_t max_stamina;
    uint32_t max_mana;
    uint32_t current_health;
    uint32_t current_stamina;
    uint32_t current_mana;
    uint32_t xp_share_percent;
    char name[AC_SOCIAL_NAME_MAX];
} AcFellowshipMember;

typedef struct AcSocialSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t fellowship_flags;
    uint32_t leader_iid;
    uint32_t member_count;
    uint32_t pending_invite_context;
    uint32_t _reserved;
    char fellowship_name[AC_SOCIAL_NAME_MAX];
    char pending_inviter_name[AC_SOCIAL_NAME_MAX];
    AcFellowshipMember members[AC_FELLOWSHIP_MAX_MEMBERS];
} AcSocialSnapshot;

typedef struct AcSocialOperationMailbox {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t terminal_ack_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t expected_generation_lo;
    uint32_t expected_generation_hi;
    uint32_t operation;
    uint32_t target_iid;
    uint32_t value;
    uint32_t invite_context;
    uint32_t dispatch_state;
    uint32_t terminal_request_seq;
    uint32_t terminal_result_seq;
    uint32_t terminal_state;
    uint32_t error_code;
    char name[AC_SOCIAL_NAME_MAX];
} AcSocialOperationMailbox;

typedef struct AcSocialOperationResultControl {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t bridge_epoch;
    uint32_t result_publish_seq;
    uint32_t flags;
    uint32_t _reserved[2];
} AcSocialOperationResultControl;

typedef struct AcSocialOperationResult {
    uint32_t published_seq;
    uint32_t request_seq;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t submitted_bridge_epoch;
    uint32_t submitted_player_epoch;
    uint32_t submitted_player_iid;
    uint32_t submitted_generation_lo;
    uint32_t submitted_generation_hi;
    uint32_t operation;
    uint32_t target_iid;
    uint32_t value;
    uint32_t invite_context;
    uint32_t terminal_state;
    uint32_t error_code;
    uint32_t native_result;
    uint32_t observed_generation_lo;
    uint32_t observed_generation_hi;
    uint32_t flags;
    uint32_t observed_leader_iid;
    uint32_t observed_member_count;
    // v130: the server's WeenieError code with AC_SOCIAL_ERROR_SERVER_REFUSED, else 0.
    uint32_t server_error;
    uint32_t _reserved[2];
} AcSocialOperationResult;

enum AcAllegianceSnapshotFlags {
    AC_ALLEGIANCE_SNAPSHOT_VALID = 1u << 0,
    AC_ALLEGIANCE_SNAPSHOT_COMPLETE = 1u << 1,
    AC_ALLEGIANCE_PRESENT = 1u << 2,
    AC_ALLEGIANCE_SWEAR_INVITE_PENDING = 1u << 3,
};

typedef struct AcAllegianceMember {
    uint32_t object_id;
    uint32_t rank;
    uint32_t level;
    uint32_t heritage;
    uint32_t gender;
    uint32_t bitfield;
    uint32_t xp_produced;
    uint32_t xp_cached;
    uint32_t loyalty;
    uint32_t leadership;
    char name[AC_SOCIAL_NAME_MAX];
    char title[AC_SOCIAL_NAME_MAX];
} AcAllegianceMember;

typedef struct AcAllegianceSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t rank;
    uint32_t total_members;
    uint32_t total_followers;
    uint32_t monarch_iid;
    uint32_t patron_iid;
    uint32_t vassal_count;
    uint32_t pending_swear_context;
    uint32_t _reserved[2];
    char allegiance_name[AC_SOCIAL_NAME_MAX];
    char pending_swearer_name[AC_SOCIAL_NAME_MAX];
    AcAllegianceMember self;
    AcAllegianceMember monarch;
    AcAllegianceMember patron;
    AcAllegianceMember vassals[AC_ALLEGIANCE_MAX_VASSALS];
} AcAllegianceSnapshot;

enum AcFriendsSnapshotFlags {
    AC_FRIENDS_SNAPSHOT_VALID = 1u << 0,
    AC_FRIENDS_SNAPSHOT_COMPLETE = 1u << 1,
};

enum AcFriendFlags {
    AC_FRIEND_ONLINE = 1u << 0,
};

typedef struct AcFriendEntry {
    uint32_t object_id;
    uint32_t flags;
    char name[AC_SOCIAL_NAME_MAX];
} AcFriendEntry;

typedef struct AcFriendsSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t friend_count;
    uint32_t _reserved[4];
    AcFriendEntry entries[AC_FRIENDS_MAX_ENTRIES];
} AcFriendsSnapshot;

enum AcSquelchSnapshotFlags {
    AC_SQUELCH_SNAPSHOT_VALID = 1u << 0,
    AC_SQUELCH_SNAPSHOT_COMPLETE = 1u << 1,
};

enum AcSquelchEntryFlags {
    AC_SQUELCH_ACCOUNT = 1u << 0,
};

typedef struct AcSquelchEntry {
    uint32_t flags;
    char name[AC_SOCIAL_NAME_MAX];
} AcSquelchEntry;

typedef struct AcSquelchSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t entry_count;
    uint32_t _reserved[4];
    AcSquelchEntry entries[AC_SQUELCH_MAX_ENTRIES];
} AcSquelchSnapshot;

typedef struct AcSocialExtension {
    AcSocialSnapshot snapshot;
    AcSocialOperationMailbox mailbox;
    AcSocialOperationResultControl result_control;
      AcSocialOperationResult result;
      AcAllegianceSnapshot allegiance;
      AcFriendsSnapshot friends;
      AcSquelchSnapshot squelch;
} AcSocialExtension;

// Native Magic read-only foundation (ADR 0035, protocol v69). Learned spells
// and ordinary active effects share the client Spell ID catalog but retain
// distinct lifecycles. This independently seqlocked snapshot is appended after
// every v68 byte; favorites remain owned by AcActionBar.
#define AC_MAGIC_SCHEMA              1u
#define AC_MAGIC_MAX_SPELLS       4608u  // <=4096 learned plus bounded effect-only definitions
#define AC_MAGIC_MAX_EFFECTS       512u
#define AC_MAGIC_SPELL_NAME_MAX     AC_ACTION_BAR_SPELL_NAME_MAX
#define AC_MAGIC_SPELL_DESC_MAX     AC_ACTION_BAR_SPELL_DESC_MAX

enum AcMagicSnapshotFlags {
    AC_MAGIC_NONE             = 0,
    AC_MAGIC_VALID            = 1u << 0,
    AC_MAGIC_COMPLETE         = 1u << 1,
    // v127 (#2370): observed_client_ms carries the clock the effects' remaining_seconds were taken at.
    AC_MAGIC_OBSERVED_TIME_VALID = 1u << 2,
};

enum AcMagicSpellFlags {
    AC_MAGIC_SPELL_NONE                  = 0,
    AC_MAGIC_SPELL_METADATA_VALID        = 1u << 0,
    AC_MAGIC_SPELL_NAME_TRUNCATED        = 1u << 1,
    AC_MAGIC_SPELL_DESCRIPTION_TRUNCATED = 1u << 2,
    AC_MAGIC_SPELL_LEARNED               = 1u << 3,
};

enum AcMagicEffectFlags {
    AC_MAGIC_EFFECT_NONE             = 0,
    AC_MAGIC_EFFECT_HELPFUL          = 1u << 0,
    AC_MAGIC_EFFECT_HARMFUL          = 1u << 1,
    AC_MAGIC_EFFECT_TIMING_VALID     = 1u << 2,
    AC_MAGIC_EFFECT_SOURCE_SUSTAINED = 1u << 3,
};

typedef struct AcMagicSpell {
    uint32_t spell_id;
    uint32_t icon_id;
    uint32_t icon_power_level;
    uint32_t flags;               // AcMagicSpellFlags
    uint32_t school;
    uint32_t category;
    uint32_t bitfield;
    uint32_t target_type;
    int32_t  base_mana;
    int32_t  power;
    int32_t  display_order;
    char name[AC_MAGIC_SPELL_NAME_MAX];
    char description[AC_MAGIC_SPELL_DESC_MAX];
    // v125 (#2334): the scarab level (SpellFormula::GetPowerLevelOfPowerComponent, 1-10) that
    // retail's CompositeSpellIcon keys the level bubble on; 0 when the formula is unreadable.
    // icon_power_level above is the spell level I-VIII, a different value.
    uint32_t scarab_level;
} AcMagicSpell;

typedef struct AcMagicEffect {
    uint32_t raw_enchantment_id;  // full layered identity; low 16 bits are spell_id
    uint32_t spell_id;
    uint32_t spell_set_id;
    uint32_t source_iid;          // player, creature, or granting item retained by client
    uint32_t flags;               // AcMagicEffectFlags
    uint32_t category;
    int32_t  power_level;
    uint32_t stat_type;
    uint32_t stat_key;
    float    stat_value;
    float    duration_seconds;    // meaningful only with TIMING_VALID
    float    remaining_seconds;   // authoritative-at-capture, clamped [0,duration]
} AcMagicEffect;

typedef struct AcMagicSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;               // AcMagicSnapshotFlags
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t spell_count;
    uint32_t source_spell_count;
    uint32_t effect_count;
    uint32_t source_effect_count;
    uint32_t helpful_count;
    uint32_t harmful_count;
    // v127 (#2370; was _reserved, always 0): with AC_MAGIC_OBSERVED_TIME_VALID, the client clock the
    // effects' remaining_seconds were computed at -- AcBridge_ClientClockMs(Timer::cur_time), the clock
    // AcLighting.game_time publishes every frame. The snapshot republishes only on a change, so a reader
    // takes the effects' age as AcBridge_ClientClockAgeSeconds(now, observed_client_ms); 0 without the flag.
    uint32_t observed_client_ms;
    AcMagicSpell spells[AC_MAGIC_MAX_SPELLS];
    AcMagicEffect effects[AC_MAGIC_MAX_EFFECTS];
} AcMagicSnapshot;

typedef struct AcMagicExtension {
    AcMagicSnapshot snapshot;
} AcMagicExtension;

// Native Contracts first slice (ADR 0037, protocol v70). The retained tracker
// table is client/server authoritative; static display definitions are copied
// from the client's contract catalog. Journal pages are a separate client-local
// store and intentionally do not share this wire shape.
#define AC_JOURNAL_SCHEMA                   1u
#define AC_JOURNAL_MAX_CONTRACTS          100u
#define AC_JOURNAL_CONTRACT_NAME_MAX      128u
#define AC_JOURNAL_CONTRACT_DESC_MAX      256u
#define AC_JOURNAL_CONTACT_NAME_MAX       128u

enum AcJournalSnapshotFlags {
    AC_JOURNAL_NONE       = 0,
    AC_JOURNAL_VALID      = 1u << 0,
    AC_JOURNAL_COMPLETE   = 1u << 1,
    AC_JOURNAL_OVERFLOW   = 1u << 2,
};

enum AcJournalContractFlags {
    AC_JOURNAL_CONTRACT_NONE                  = 0,
    AC_JOURNAL_CONTRACT_METADATA_VALID        = 1u << 0,
    AC_JOURNAL_CONTRACT_NAME_TRUNCATED        = 1u << 1,
    AC_JOURNAL_CONTRACT_DESCRIPTION_TRUNCATED = 1u << 2,
    AC_JOURNAL_CONTRACT_PROGRESS_TRUNCATED    = 1u << 3,
    AC_JOURNAL_CONTACT_START_TRUNCATED         = 1u << 4,
    AC_JOURNAL_CONTACT_END_TRUNCATED           = 1u << 5,
    AC_JOURNAL_CONTRACT_TIMER_DEFINED         = 1u << 6,
    // v194 (#5403): the catalog entry's repeat-time quest flag (CContract +0x34) is
    // set; with METADATA_VALID only.
    AC_JOURNAL_CONTRACT_REPEATABLE            = 1u << 7,
};

typedef struct AcJournalContract {
    uint32_t contract_id;
    uint32_t stage;                 // retained CContractTracker::_contract_stage
    uint32_t flags;                 // AcJournalContractFlags
    uint32_t contact_start_cell_id;
    uint32_t contact_end_cell_id;
    uint32_t quest_cell_id;
    uint32_t _reserved[2];
    double time_when_done;
    double time_when_repeats;
    double time_of_server_update;
    char name[AC_JOURNAL_CONTRACT_NAME_MAX];
    char description[AC_JOURNAL_CONTRACT_DESC_MAX];
    char description_progress[AC_JOURNAL_CONTRACT_DESC_MAX];
    char contact_start_name[AC_JOURNAL_CONTACT_NAME_MAX];
    char contact_end_name[AC_JOURNAL_CONTACT_NAME_MAX];
} AcJournalContract;

typedef struct AcJournalSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;                 // AcJournalSnapshotFlags
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t source_count;
    uint32_t contract_count;
    uint32_t overflow_count;
    uint32_t _reserved[2];
    double client_time;             // same clock as tracker timestamps
    AcJournalContract contracts[AC_JOURNAL_MAX_CONTRACTS];
} AcJournalSnapshot;

typedef struct AcJournalExtension {
    AcJournalSnapshot snapshot;
} AcJournalExtension;

// ADR 0036: the retail gmCharacterTitleUI retains the authoritative current
// display id plus the complete earned-id list. Display strings remain static
// product data resolved from the retail language DAT; only identity state crosses
// the process boundary.
#define AC_TITLE_SCHEMA 1u
#define AC_TITLE_MAILBOX_SCHEMA 1u
#define AC_TITLE_MAX_ENTRIES 1024u

enum AcTitleSnapshotFlags {
    AC_TITLE_SNAPSHOT_VALID = 1u << 0,
    AC_TITLE_SNAPSHOT_COMPLETE = 1u << 1,
    AC_TITLE_SNAPSHOT_OVERFLOW = 1u << 2,
};

enum AcTitleDispatchState {
    AC_TITLE_DISPATCH_NONE = 0,
    AC_TITLE_DISPATCH_ACCEPTED = 1,
    AC_TITLE_DISPATCH_NATIVE = 2,
    AC_TITLE_DISPATCH_TERMINAL = 3,
};

enum AcTitleTerminalState {
    AC_TITLE_TERMINAL_NONE = 0,
    AC_TITLE_TERMINAL_SUCCEEDED = 1,
    AC_TITLE_TERMINAL_REJECTED = 2,
    AC_TITLE_TERMINAL_UNAVAILABLE = 3,
    AC_TITLE_TERMINAL_INDETERMINATE = 4,
};

enum AcTitleError {
    AC_TITLE_ERROR_NONE = 0,
    AC_TITLE_ERROR_STALE_EPOCH = 1,
    AC_TITLE_ERROR_STALE_PLAYER = 2,
    AC_TITLE_ERROR_STALE_GENERATION = 3,
    AC_TITLE_ERROR_INVALID_REQUEST = 4,
    AC_TITLE_ERROR_NOT_EARNED = 5,
    AC_TITLE_ERROR_NATIVE_NOT_READY = 6,
    AC_TITLE_ERROR_NATIVE_REJECTED = 7,
    AC_TITLE_ERROR_NATIVE_EXCEPTION = 8,
    AC_TITLE_ERROR_TIMEOUT = 9,
};

typedef struct AcTitleSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t display_title_id;
    uint32_t title_count;
    uint32_t _reserved[3];
    uint32_t title_ids[AC_TITLE_MAX_ENTRIES];
} AcTitleSnapshot;

typedef struct AcTitleMailbox {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t terminal_ack_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t expected_generation_lo;
    uint32_t expected_generation_hi;
    uint32_t title_id;
    uint32_t dispatch_state;
    uint32_t terminal_request_seq;
    uint32_t terminal_state;
    uint32_t error_code;
    uint32_t observed_generation_lo;
    uint32_t observed_generation_hi;
    uint32_t _reserved[2];
} AcTitleMailbox;

typedef struct AcTitleExtension {
    AcTitleSnapshot snapshot;
    AcTitleMailbox mailbox;
} AcTitleExtension;

// ADR 0037: Contract Abandon remains client/server authoritative. UE submits one
// identity- and generation-bound request; the injected bridge invokes the proved
// retail send function and retains a terminal until UE acknowledges it.
#define AC_CONTRACT_ACTION_STATE_SCHEMA 1u
#define AC_CONTRACT_ACTION_MAILBOX_SCHEMA 1u

enum AcContractActionDispatchState {
    AC_CONTRACT_ACTION_DISPATCH_NONE = 0,
    AC_CONTRACT_ACTION_DISPATCH_ACCEPTED = 1,
    AC_CONTRACT_ACTION_DISPATCH_NATIVE = 2,
    AC_CONTRACT_ACTION_DISPATCH_TERMINAL = 3,
};

enum AcContractActionTerminalState {
    AC_CONTRACT_ACTION_TERMINAL_NONE = 0,
    AC_CONTRACT_ACTION_TERMINAL_SUCCEEDED = 1,
    AC_CONTRACT_ACTION_TERMINAL_REJECTED = 2,
    AC_CONTRACT_ACTION_TERMINAL_UNAVAILABLE = 3,
    AC_CONTRACT_ACTION_TERMINAL_INDETERMINATE = 4,
};

enum AcContractActionError {
    AC_CONTRACT_ACTION_ERROR_NONE = 0,
    AC_CONTRACT_ACTION_ERROR_STALE_EPOCH = 1,
    AC_CONTRACT_ACTION_ERROR_STALE_PLAYER = 2,
    AC_CONTRACT_ACTION_ERROR_STALE_GENERATION = 3,
    AC_CONTRACT_ACTION_ERROR_INVALID_REQUEST = 4,
    AC_CONTRACT_ACTION_ERROR_NOT_FOUND = 5,
    AC_CONTRACT_ACTION_ERROR_NATIVE_NOT_READY = 6,
    AC_CONTRACT_ACTION_ERROR_NATIVE_REJECTED = 7,
    AC_CONTRACT_ACTION_ERROR_NATIVE_EXCEPTION = 8,
    AC_CONTRACT_ACTION_ERROR_TIMEOUT = 9,
};

typedef struct AcContractActionState {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t _reserved[2];
} AcContractActionState;

typedef struct AcContractActionMailbox {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t terminal_ack_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t expected_generation_lo;
    uint32_t expected_generation_hi;
    uint32_t contract_id;
    uint32_t dispatch_state;
    uint32_t terminal_request_seq;
    uint32_t terminal_state;
    uint32_t error_code;
    uint32_t observed_generation_lo;
    uint32_t observed_generation_hi;
    uint32_t _reserved[2];
} AcContractActionMailbox;

typedef struct AcContractActionExtension {
    AcContractActionState state;
    AcContractActionMailbox mailbox;
} AcContractActionExtension;

// ADR 0038 P1: retained client/server-authored owned-property summary. A VALID,
// COMPLETE snapshot without HAS_HOUSE is the authoritative no-house state. Purchase
// and maintenance rows preserve the client's WCIDs, quantities, and localized labels.
// Requirement rows are profile-authored; UE only stages exact inventory IIDs and mirrors
// the supported English client's Trade Note denomination behavior before dispatch.
#define AC_HOUSING_SCHEMA 2u
#define AC_HOUSING_PROFILE_SCHEMA 1u
#define AC_HOUSING_ACTION_SCHEMA 1u
#define AC_HOUSING_MAX_PAYMENTS 8u
#define AC_HOUSING_MAX_STAGED_ITEMS 32u
#define AC_HOUSING_PAYMENT_NAME_MAX 64u
// The marker profile's owner name (v111, #2086): UTF-8, NUL-terminated; empty for no owner.
#define AC_HOUSING_OWNER_NAME_MAX 64u
#define AC_HOUSING_ACCESS_SCHEMA 1u
#define AC_HOUSING_MANAGEMENT_SCHEMA 4u /* v113: 4 adds the boot actions (#2115) */
#define AC_HOUSING_MAX_GUESTS 64u
#define AC_HOUSING_GUEST_NAME_MAX 64u

enum AcHousingSnapshotFlags {
    AC_HOUSING_NONE       = 0,
    AC_HOUSING_VALID      = 1u << 0,
    AC_HOUSING_COMPLETE   = 1u << 1,
    AC_HOUSING_HAS_HOUSE  = 1u << 2,
    AC_HOUSING_OVERFLOW   = 1u << 3,
};

enum AcHousingHookVisibility {
    AC_HOUSING_HOOK_VISIBILITY_UNKNOWN = 0,
    AC_HOUSING_HOOK_VISIBILITY_VISIBLE = 1,
    AC_HOUSING_HOOK_VISIBILITY_HIDDEN = 2,
    AC_HOUSING_HOOK_VISIBILITY_MIXED = 3,
};

enum AcHousingPaymentFlags {
    AC_HOUSING_PAYMENT_NONE               = 0,
    AC_HOUSING_PAYMENT_SINGULAR_TRUNCATED = 1u << 0,
    AC_HOUSING_PAYMENT_PLURAL_TRUNCATED   = 1u << 1,
};

typedef struct AcHousingPayment {
    uint32_t wcid;
    uint32_t required;
    uint32_t paid;
    uint32_t flags; // AcHousingPaymentFlags
    char singular[AC_HOUSING_PAYMENT_NAME_MAX];
    char plural[AC_HOUSING_PAYMENT_NAME_MAX];
} AcHousingPayment;

typedef struct AcHousingSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags; // AcHousingSnapshotFlags
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t purchase_time;
    uint32_t maintenance_time;
    uint32_t house_type; // retail value; only observed type 2 = captured Villa
    uint32_t maintenance_free;
    uint32_t cell_id;
    float origin_x;
    float origin_y;
    float origin_z;
    uint32_t purchase_count;
    uint32_t maintenance_count;
    uint32_t hook_visibility; // AcHousingHookVisibility; loaded empty-hook evidence
    uint32_t hook_generation_lo;
    uint32_t hook_generation_hi;
    AcHousingPayment purchase[AC_HOUSING_MAX_PAYMENTS];
    AcHousingPayment maintenance[AC_HOUSING_MAX_PAYMENTS];
} AcHousingSnapshot;

enum AcHousingProfileFlags {
    AC_HOUSING_PROFILE_NONE      = 0,
    AC_HOUSING_PROFILE_VALID     = 1u << 0,
    AC_HOUSING_PROFILE_COMPLETE  = 1u << 1,
    AC_HOUSING_PROFILE_ACTIVE    = 1u << 2,
    AC_HOUSING_PROFILE_OVERFLOW  = 1u << 3,
    AC_HOUSING_PROFILE_OWNER_NAME_TRUNCATED = 1u << 4, // v111: owner_name was cut to fit
};

typedef struct AcHousingProfileSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags; // AcHousingProfileFlags
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t marker_iid;
    uint32_t house_id;
    uint32_t owner_iid;
    uint32_t bitmask;
    uint32_t house_type;
    uint32_t min_level;
    uint32_t max_level;
    uint32_t min_allegiance_rank;
    uint32_t max_allegiance_rank;
    uint32_t maintenance_free;
    uint32_t purchase_count;
    uint32_t maintenance_count;
    uint32_t _reserved;
    AcHousingPayment purchase[AC_HOUSING_MAX_PAYMENTS];
    AcHousingPayment maintenance[AC_HOUSING_MAX_PAYMENTS];
    char owner_name[AC_HOUSING_OWNER_NAME_MAX]; // v111 (#2086): retail's HouseProfile owner name
} AcHousingProfileSnapshot;

enum AcHousingAction {
    AC_HOUSING_ACTION_NONE = 0,
    AC_HOUSING_ACTION_BUY = 1,
    AC_HOUSING_ACTION_MAINTENANCE = 2,
    AC_HOUSING_ACTION_SET_OPEN = 3,
    AC_HOUSING_ACTION_ADD_GUEST = 4,
    AC_HOUSING_ACTION_REMOVE_GUEST = 5,
    AC_HOUSING_ACTION_SET_GUEST_STORAGE = 6,
    AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST = 7,
    AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE = 8,
    AC_HOUSING_ACTION_RECALL_HOUSE = 9,
    AC_HOUSING_ACTION_RECALL_MANSION = 10,
    AC_HOUSING_ACTION_REMOVE_ALL_GUESTS = 11,
    AC_HOUSING_ACTION_REMOVE_ALL_STORAGE = 12,
    AC_HOUSING_ACTION_ABANDON = 13,
    AC_HOUSING_ACTION_SET_HOOKS_VISIBLE = 14,
    // v113 (#2115), management schema 4: retail's /house boot. BOOT_PLAYER carries a name;
    // BOOT_ALL carries none. Both finish on the client's acceptance (the server's reply is a
    // chat line; a boot never changes the guest list).
    AC_HOUSING_ACTION_BOOT_PLAYER = 15,
    AC_HOUSING_ACTION_BOOT_ALL = 16,
};

enum AcHousingActionState {
    AC_HOUSING_ACTION_STATE_NONE = 0,
    AC_HOUSING_ACTION_STATE_ACCEPTED = 1,
    AC_HOUSING_ACTION_STATE_PENDING = 2,
    AC_HOUSING_ACTION_STATE_SUCCEEDED = 3,
    AC_HOUSING_ACTION_STATE_FAILED = 4,
    AC_HOUSING_ACTION_STATE_INDETERMINATE = 5,
};

enum AcHousingActionError {
    AC_HOUSING_ACTION_ERROR_NONE = 0,
    AC_HOUSING_ACTION_ERROR_STALE_EPOCH = 1,
    AC_HOUSING_ACTION_ERROR_STALE_PROFILE = 2,
    AC_HOUSING_ACTION_ERROR_INVALID_REQUEST = 3,
    AC_HOUSING_ACTION_ERROR_PROFILE_UNAVAILABLE = 4,
    AC_HOUSING_ACTION_ERROR_ITEM_NOT_FOUND = 5,
    AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED = 6,
    AC_HOUSING_ACTION_ERROR_NATIVE_EXCEPTION = 7,
    AC_HOUSING_ACTION_ERROR_TIMEOUT = 8,
    AC_HOUSING_ACTION_ERROR_NATIVE_FAILED = 9,
    AC_HOUSING_ACTION_ERROR_BRIDGE_RESTARTED = 10,
};

enum AcHousingActionRequestFlags {
    AC_HOUSING_ACTION_REQUEST_NONE = 0,
    AC_HOUSING_ACTION_REQUEST_CONFIRMED = 1u << 0,
};

enum AcHousingActionResultFlags {
    AC_HOUSING_ACTION_RESULT_NONE = 0,
    AC_HOUSING_ACTION_RESULT_TERMINAL = 1u << 0,
    AC_HOUSING_ACTION_RESULT_RECONCILED = 1u << 1,
};

typedef struct AcHousingActionMailbox {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t terminal_ack_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t expected_profile_generation_lo;
    uint32_t expected_profile_generation_hi;
    uint32_t action;
    uint32_t flags;
    uint32_t marker_iid;
    uint32_t item_count;
    uint32_t dispatch_state;
    uint32_t terminal_request_seq;
    uint32_t terminal_result_seq;
    uint32_t terminal_state;
    uint32_t _reserved[14];
    uint32_t item_iids[AC_HOUSING_MAX_STAGED_ITEMS];
} AcHousingActionMailbox;

typedef struct AcHousingActionResult {
    uint32_t seq;
    uint32_t published_seq;
    uint32_t request_seq;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t action;
    uint32_t state;
    uint32_t error_code;
    uint32_t flags;
    uint32_t marker_iid;
    uint32_t observed_profile_generation_lo;
    uint32_t observed_profile_generation_hi;
    uint32_t _reserved[18];
} AcHousingActionResult;

enum AcHousingAccessFlags {
    AC_HOUSING_ACCESS_NONE = 0,
    AC_HOUSING_ACCESS_VALID = 1u << 0,
    AC_HOUSING_ACCESS_COMPLETE = 1u << 1,
    AC_HOUSING_ACCESS_OVERFLOW = 1u << 2,
};

enum AcHousingHarBits {
    AC_HOUSING_HAR_OPEN = 1u << 0,
    AC_HOUSING_HAR_ALLEGIANCE_GUEST = 1u << 1,
    AC_HOUSING_HAR_ALLEGIANCE_STORAGE = 1u << 2,
};

enum AcHousingGuestFlags {
    AC_HOUSING_GUEST_NONE = 0,
    AC_HOUSING_GUEST_STORAGE = 1u << 0,
    AC_HOUSING_GUEST_NAME_TRUNCATED = 1u << 1,
};

typedef struct AcHousingGuest {
    uint32_t iid;
    uint32_t flags;
    char name[AC_HOUSING_GUEST_NAME_MAX];
} AcHousingGuest;

typedef struct AcHousingAccessSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t generation_lo;
    uint32_t generation_hi;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t har_version;
    uint32_t access_bitmask;
    uint32_t monarch_iid;
    uint32_t guest_count;
    uint32_t roommate_count;
    AcHousingGuest guests[AC_HOUSING_MAX_GUESTS];
} AcHousingAccessSnapshot;

typedef struct AcHousingManagementMailbox {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t terminal_ack_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t expected_access_generation_lo;
    uint32_t expected_access_generation_hi;
    uint32_t action;
    uint32_t value;
    uint32_t name_length;
    uint32_t dispatch_state;
    uint32_t terminal_request_seq;
    uint32_t terminal_result_seq;
    uint32_t terminal_state;
    uint32_t expected_house_generation_lo;
    uint32_t expected_house_generation_hi;
    uint32_t expected_hook_generation_lo;
    uint32_t expected_hook_generation_hi;
    uint32_t _reserved[27];
    char name[AC_HOUSING_GUEST_NAME_MAX];
} AcHousingManagementMailbox;

typedef struct AcHousingManagementResult {
    uint32_t seq;
    uint32_t published_seq;
    uint32_t request_seq;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t action;
    uint32_t state;
    uint32_t error_code;
    uint32_t flags;
    uint32_t observed_access_generation_lo;
    uint32_t observed_access_generation_hi;
    uint32_t observed_house_generation_lo;
    uint32_t observed_house_generation_hi;
    uint32_t observed_hook_generation_lo;
    uint32_t observed_hook_generation_hi;
    uint32_t _reserved[15];
} AcHousingManagementResult;

typedef struct AcHousingExtension {
    AcHousingSnapshot snapshot;
    AcHousingProfileSnapshot profile;
    AcHousingActionMailbox mailbox;
    AcHousingActionResult result;
    AcHousingAccessSnapshot access;
    AcHousingManagementMailbox management_mailbox;
    AcHousingManagementResult management_result;
} AcHousingExtension;

// ADR 0039: client-owned server-link telemetry. This is independently seqlocked
// because it advances at a lower rate than the world frame buffers.
#define AC_LINK_STATUS_SCHEMA 1u

enum AcLinkStatusFlags {
    AC_LINK_STATUS_NONE              = 0,
    AC_LINK_STATUS_VALID             = 1u << 0,
    AC_LINK_STATUS_CONNECTED         = 1u << 1,
    AC_LINK_STATUS_HEARTBEAT_VALID   = 1u << 2,
    AC_LINK_STATUS_LATENCY_VALID     = 1u << 3,
    AC_LINK_STATUS_PACKET_LOSS_VALID = 1u << 4,
    AC_LINK_STATUS_PING_PENDING      = 1u << 5,
};

enum AcLinkConnectionState {
    AC_LINK_CONNECTION_CREATED = 0,
    AC_LINK_CONNECTION_INITIALIZED = 1,
    AC_LINK_CONNECTION_CONNECTING = 2,
    AC_LINK_CONNECTION_CONNECTED = 3,
    AC_LINK_CONNECTION_DISCONNECTED = 4,
};

typedef struct AcLinkStatusSnapshot {
    uint32_t seq;
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t generation;
    uint32_t connection_state;
    uint32_t latency_ms;
    uint32_t packet_loss_ppm;
    uint32_t heartbeat_age_ms;
    uint32_t sample_age_ms;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t _reserved[3];
} AcLinkStatusSnapshot;

// ADR 0040: client-owned UST session state. v81 introduced staging-only capture;
// v83 adds mutation readiness after explicit capacity-risk confirmation.
#define AC_CRAFTING_SESSION_SCHEMA 1u

enum AcCraftingSessionFlags {
    AC_CRAFTING_SESSION_VALID          = 1u << 0,
    AC_CRAFTING_SESSION_OPEN           = 1u << 1,
    AC_CRAFTING_SESSION_HOOKS_INSTALLED= 1u << 2,
    AC_CRAFTING_SESSION_STAGING_ONLY   = 1u << 3,
    AC_CRAFTING_SESSION_MUTATION_READY = 1u << 4,
};

enum AcCraftingSessionEvent {
    AC_CRAFTING_EVENT_NONE  = 0,
    AC_CRAFTING_EVENT_OPEN  = 1,
    AC_CRAFTING_EVENT_CLOSE = 2,
    AC_CRAFTING_EVENT_RESET = 3,
};

typedef struct AcCraftingSessionSnapshot {
    uint32_t schema;
    uint32_t byte_size;
    uint32_t seq;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t tool_iid;
    uint32_t session_generation;
    uint32_t last_event;
    uint32_t open_count;
    uint32_t close_count;
    uint32_t observed_frame_lo;
    uint32_t observed_frame_hi;
    uint32_t _reserved[2];
} AcCraftingSessionSnapshot;

// ADR 0040 P2: one ordered, single-flight salvage request and one retained
// authoritative server result. Zero remains the unpublished sequence value.
#define AC_CRAFTING_OPERATION_SCHEMA 1u
#define AC_CRAFTING_RESULT_SCHEMA 1u
#define AC_CRAFTING_MAX_ITEMS 64u
#define AC_CRAFTING_MAX_RESULT_ROWS 64u

static inline uint32_t AcBridge_CraftingSeqNext(uint32_t value) {
    ++value;
    return value != 0u ? value : 1u;
}

enum AcCraftingRequestFlags {
    AC_CRAFTING_REQUEST_NONE = 0,
    AC_CRAFTING_REQUEST_CAPACITY_CONFIRMED = 1u << 0,
};

enum AcCraftingDispatchState {
    AC_CRAFTING_DISPATCH_NONE = 0,
    AC_CRAFTING_DISPATCH_ACCEPTED = 1,
    AC_CRAFTING_DISPATCH_AWAITING_RESULT = 2,
    AC_CRAFTING_DISPATCH_TERMINAL = 3,
};

enum AcCraftingTerminalState {
    AC_CRAFTING_TERMINAL_NONE = 0,
    AC_CRAFTING_TERMINAL_SUCCEEDED = 1,
    AC_CRAFTING_TERMINAL_REJECTED = 2,
    AC_CRAFTING_TERMINAL_INVALID_REQUEST = 3,
    AC_CRAFTING_TERMINAL_UNAVAILABLE = 4,
    AC_CRAFTING_TERMINAL_INDETERMINATE = 5,
};

enum AcCraftingOperationError {
    AC_CRAFTING_ERROR_NONE = 0,
    AC_CRAFTING_ERROR_STALE_EPOCH = 1,
    AC_CRAFTING_ERROR_STALE_INVENTORY = 2,
    AC_CRAFTING_ERROR_STALE_SESSION = 3,
    AC_CRAFTING_ERROR_INVALID_REQUEST = 4,
    AC_CRAFTING_ERROR_NATIVE_NOT_READY = 5,
    AC_CRAFTING_ERROR_NATIVE_REJECTED = 6,
    AC_CRAFTING_ERROR_NATIVE_EXCEPTION = 7,
    AC_CRAFTING_ERROR_TIMEOUT = 8,
    AC_CRAFTING_ERROR_RESULT_OVERFLOW = 9,
    AC_CRAFTING_ERROR_BRIDGE_RESET = 10,
    AC_CRAFTING_ERROR_LATE_RESULT_EXPIRED = 11,
};

enum AcCraftingResultFlags {
    AC_CRAFTING_RESULT_NONE = 0,
    AC_CRAFTING_RESULT_TERMINAL = 1u << 0,
    AC_CRAFTING_RESULT_AUTHORITATIVE = 1u << 1,
    AC_CRAFTING_RESULT_CAPACITY_UNCERTAIN = 1u << 2,
};

typedef struct AcCraftingOperationMailbox {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t terminal_ack_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t expected_inventory_generation_lo;
    uint32_t expected_inventory_generation_hi;
    uint32_t expected_session_generation;
    uint32_t tool_iid;
    uint32_t flags;
    uint32_t item_count;
    uint32_t dispatch_state;
    uint32_t terminal_request_seq;
    uint32_t terminal_result_seq;
    uint32_t terminal_state;
    uint32_t _reserved[6];
    uint32_t item_iids[AC_CRAFTING_MAX_ITEMS];
} AcCraftingOperationMailbox;

typedef struct AcCraftingResultRow {
    uint32_t material;
    uint32_t units;
    double workmanship;
} AcCraftingResultRow;

typedef struct AcCraftingOperationResultControl {
    uint32_t seq;
    uint32_t schema;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t result_publish_seq;
    uint32_t _reserved[3];
} AcCraftingOperationResultControl;

typedef struct AcCraftingOperationResult {
    uint32_t published_seq;
    uint32_t request_seq;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t submitted_bridge_epoch;
    uint32_t submitted_player_epoch;
    uint32_t terminal_state;
    uint32_t error_code;
    uint32_t flags;
    uint32_t skill_used;
    double percent_return;
    uint32_t augmentation_bonus;
    uint32_t unsuitable_count;
    uint32_t material_count;
    uint32_t observed_inventory_generation_lo;
    uint32_t observed_inventory_generation_hi;
    uint32_t _reserved[3];
    uint32_t unsuitable_iids[AC_CRAFTING_MAX_RESULT_ROWS];
    AcCraftingResultRow materials[AC_CRAFTING_MAX_RESULT_ROWS];
} AcCraftingOperationResult;

typedef struct AcCraftingOperationTransport {
    AcCraftingOperationMailbox mailbox;
    AcCraftingOperationResultControl result_control;
    AcCraftingOperationResult result;
} AcCraftingOperationTransport;

// ADR 0040 P3B: translated prompts for the generic source-on-target inventory
// operation. The client publishes one active prompt; UE replies through the
// independently sequenced response. Both identities bind to the originating
// inventory mailbox request so a stale accept can never continue a new use.
#define AC_CRAFTING_CONFIRMATION_SCHEMA 1u
#define AC_CRAFTING_CONFIRMATION_TEXT_MAX 512u

enum AcCraftingConfirmationFlags {
    AC_CRAFTING_CONFIRMATION_NONE       = 0,
    AC_CRAFTING_CONFIRMATION_VALID      = 1u << 0,
    AC_CRAFTING_CONFIRMATION_ACTIVE     = 1u << 1,
    AC_CRAFTING_CONFIRMATION_TEXT_VALID = 1u << 2,
};

enum AcCraftingConfirmationKind {
    AC_CRAFTING_CONFIRMATION_KIND_NONE = 0,
    AC_CRAFTING_CONFIRMATION_KIND_LOCAL_DESTRUCTIVE = 1,
    AC_CRAFTING_CONFIRMATION_KIND_SERVER_CHANCE = 2,
};

enum AcCraftingConfirmationDecision {
    AC_CRAFTING_CONFIRMATION_DECISION_NONE = 0,
    AC_CRAFTING_CONFIRMATION_DECISION_ACCEPT = 1,
    AC_CRAFTING_CONFIRMATION_DECISION_DECLINE = 2,
};

typedef struct AcCraftingConfirmationSnapshot {
    uint32_t seq;                       // independent seqlock
    uint32_t schema;
    uint32_t byte_size;
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t request_seq;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t generation;                // skips zero
    uint32_t kind;                      // AcCraftingConfirmationKind
    uint32_t source_iid;
    uint32_t target_iid;
    uint32_t server_type;               // opaque; five for the proved craft prompt
    uint32_t server_context;            // opaque server sequence
    uint32_t text_length;               // bytes excluding terminator
    char text[AC_CRAFTING_CONFIRMATION_TEXT_MAX];
} AcCraftingConfirmationSnapshot;

typedef struct AcCraftingConfirmationResponse {
    uint32_t publish_seq;
    uint32_t accepted_seq;
    uint32_t schema;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t request_seq;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t confirmation_generation;
    uint32_t decision;                  // AcCraftingConfirmationDecision
    uint32_t _reserved[6];
} AcCraftingConfirmationResponse;

typedef struct AcCraftingConfirmationTransport {
    AcCraftingConfirmationSnapshot snapshot;
    AcCraftingConfirmationResponse response;
} AcCraftingConfirmationTransport;

// Control block at offset 0 of the shared region. 32 bytes.
typedef struct AcBridgeControl {
    uint32_t magic;        // AC_BRIDGE_MAGIC
    uint32_t version;      // AC_BRIDGE_PROTOCOL_VERSION
    uint32_t active_index; // 0 or 1: which buffer is currently readable
    uint32_t writer_pid;   // pid of the client hosting the bridge (0 if none)
    uint32_t max_objects;  // == AC_BRIDGE_MAX_OBJECTS (reader capacity check)
    uint32_t status;       // bridge status flags: 1 mapped, 2 hook installed, 4 hook failed,
                           // 8 tick firing, 0x10 last load-handshake release was a fail-safe,
                           // 0x20 client render span skipped (ADR 0044 SIM_ONLY),
                           // 0x40 client world draw skipped, EndScene kept (#1438 WORLD_SKIP),
                           // 0x80 client runs at the REALTIME GPU scheduling class (#1438)
    uint32_t _reserved[2];
} AcBridgeControl;

// v91: final CPhysicsPart.pos for parts the current animation does not author.
// These are CELL-SPACE poses, already combined with the owner (not local bone poses).
// ranges[i] belongs to buffers[index].objects[i]. COMPLETE with first_part == live_parts
// (see also AcTranslucencyFrame below, which shares the world-placed-only gate)
// explicitly clears a prior override; FAULT/OVERFLOW never mean an empty complete pose.
// HELD captures every part when the source node is invalid or has zero playback rate.
// Zero flags means not captured (non-world object); it never clears a previous pose.
// The two frames are appended to AcBridgeShared and share the matching world buffer's
// seqlock and active_index. Readers must copy BOTH inside that one validation window.
#define AC_ANIMATION_MAX_PARTS 128u
#define AC_ANIMATION_MAX_POSES 4096u
#define AC_ANIMATION_PART_COMPLETE 0x1u
#define AC_ANIMATION_PART_HELD 0x2u
#define AC_ANIMATION_PART_FAULT 0x4u
#define AC_ANIMATION_PART_OVERFLOW 0x8u
typedef struct AcAnimationPartPose {
    uint32_t cell_id;
    AcQuat rotation;
    AcVec3 origin;
} AcAnimationPartPose;
typedef struct AcAnimationPartRange {
    uint32_t object_id;
    uint32_t setup_id;
    uint32_t animation_id;
    uint32_t playback_seq;
    uint32_t live_parts;
    uint32_t first_part; // complete suffix [first_part, live_parts), or all parts for HELD
    uint32_t pose_offset;
    uint32_t flags;
} AcAnimationPartRange;
typedef struct AcAnimationPartFrame {
    uint64_t frame_index; // must equal the paired AcFrameHeader::frame_index
    uint32_t object_count;
    uint32_t pose_count;
    uint32_t fault_count;
    uint32_t overflow_count;
    uint32_t _reserved[2];
    AcAnimationPartRange ranges[AC_BRIDGE_MAX_OBJECTS];
    AcAnimationPartPose poses[AC_ANIMATION_MAX_POSES];
} AcAnimationPartFrame;

// v174: visible entity parts, paired with buffers[i] under its seqlock.
// Final cell-space simulation poses include the owner frame. Appearance uses the
// applied GfxObj, the first band's surface slots and per-slot texture differences.
// Composed palettes come from the paired frame's pal_shifts and palettes arrays.
#define AC_ORIGINAL_VIEW_MAX_ENTITY_PARTS 4096u
#define AC_ORIGINAL_VIEW_MAX_ENTITY_TEXTURES 4096u
#define AC_ORIGINAL_VIEW_MAX_DOOR_ROOMS 512u
typedef struct AcOriginalViewEntityPart {
    uint32_t object_id;
    uint32_t part_index;
    uint32_t applied_gfx_id;
    uint32_t surface_gfx_id;
    AcAnimationPartPose pose;
    AcVec3 scale;
    float translucency;
    float diffuse;
    float luminosity;
    uint16_t first_texture;
    uint16_t texture_count;
} AcOriginalViewEntityPart;

typedef struct AcOriginalViewEntityTexture {
    uint32_t surface_slot;
    uint32_t texture_id;
} AcOriginalViewEntityTexture;

typedef struct AcOriginalViewDoorRoom {
    uint32_t object_id;
    uint32_t cell_id;
} AcOriginalViewDoorRoom;

enum AcOriginalViewEntityFogFlags {
    AC_ORIGINAL_VIEW_ENTITY_FOG_VALID = 1u << 0,
    AC_ORIGINAL_VIEW_ENTITY_FOG_ENABLED = 1u << 1
};

typedef struct AcOriginalViewEntityFog {
    float near_meters;
    float far_meters;
    uint32_t color_argb;
    uint32_t flags;
} AcOriginalViewEntityFog;

typedef struct AcOriginalViewEntityFrame {
    uint64_t frame_index;
    uint32_t part_count;
    uint32_t texture_count;
    uint32_t skipped_objects; // capacity rejected a complete object
    uint32_t faulted_objects; // a part or appearance could not be read
    AcOriginalViewEntityPart parts[AC_ORIGINAL_VIEW_MAX_ENTITY_PARTS];
    AcOriginalViewEntityTexture textures[AC_ORIGINAL_VIEW_MAX_ENTITY_TEXTURES];
    uint32_t door_room_count;
    uint32_t _reserved;
    AcOriginalViewDoorRoom door_rooms[AC_ORIGINAL_VIEW_MAX_DOOR_ROOMS];
    AcOriginalViewEntityFog fog;
} AcOriginalViewEntityFrame;

#define AC_ORIGINAL_VIEW_MAX_ACTOR_ROOMS 512u
typedef struct AcOriginalViewActorRoom {
    uint32_t object_id;
    uint32_t cell_id;
} AcOriginalViewActorRoom;

// Complete indoor registrations for an actor that has a shadow in a different
// cell from its origin. Missing entries use the regular pose-cell path.
typedef struct AcOriginalViewActorRoomFrame {
    uint32_t count;
    uint32_t _reserved;
    AcOriginalViewActorRoom rooms[AC_ORIGINAL_VIEW_MAX_ACTOR_ROOMS];
} AcOriginalViewActorRoomFrame;

// v182 (#5387): retail's UI layout state for Original View's retail UI host (re/wire/ui-layout-state.md,
// re/offsets/ui-layout-state.md). The bridge publishes, under the layout's seqlock, the login's world name and what the
// player module holds for each gameplay window (InqChatWindowOption), and applies UE's request to move or resize a
// gameplay window through the window's own MoveTo / ResizeTo on the client's frame thread, so the window clamps it and
// stores it in the module as a drag does, and the client's own 0x01A1 save carries it.
#define AC_RETAIL_UI_WINDOW_COUNT 16u
#define AC_RETAIL_UI_WORLD_NAME_MAX 64u
enum AcRetailUiWindowFlags {
    AC_RETAIL_UI_WINDOW_HAS_POSITION   = 1u << 0, // x, y saved
    AC_RETAIL_UI_WINDOW_HAS_SIZE       = 1u << 1, // width, height saved
};
typedef struct AcRetailUiWindowOptions {
    uint32_t element_id;  // the gameplay layout's element (0 for an unused row)
    uint32_t window_id;   // its window id (property 0x1000007E), which keys the module's options
    uint32_t flags;       // AcRetailUiWindowFlags
    int32_t x;            // 0x10000086
    int32_t y;            // 0x10000087
    int32_t width;        // 0x10000088
    int32_t height;       // 0x10000089
    uint32_t _reserved;
} AcRetailUiWindowOptions;
enum AcRetailUiLayoutFlags {
    AC_RETAIL_UI_LAYOUT_VALID      = 1u << 0, // in world, the module read
    AC_RETAIL_UI_LAYOUT_WORLD_NAME = 1u << 1, // world_name holds the login's world
    AC_RETAIL_UI_LAYOUT_FILE_FLAG  = 1u << 2, // the player system's layout-file flag (+0x240): the automatic file opened
};
typedef struct AcRetailUiLayout {
    uint32_t seq;          // seqlock: odd while the bridge writes
    uint32_t generation;   // changes whenever anything below does
    uint32_t flags;        // AcRetailUiLayoutFlags
    uint32_t window_count; // rows used in windows
    uint16_t world_name[AC_RETAIL_UI_WORLD_NAME_MAX]; // UTF-16, NUL-terminated
    AcRetailUiWindowOptions windows[AC_RETAIL_UI_WINDOW_COUNT];
} AcRetailUiLayout;
enum AcRetailUiWindowOp {
    AC_RETAIL_UI_WINDOW_OP_NONE   = 0,
    AC_RETAIL_UI_WINDOW_OP_MOVE   = 1, // a, b = x, y (the window's MoveTo)
    AC_RETAIL_UI_WINDOW_OP_RESIZE = 2, // a, b = width, height (the window's ResizeTo)
    // v195 (#5387): a = 1 show, 0 hide (the window's own SetVisible, vtable +0x18); only the eight windows that keep
    // their visibility (the main and floating chats, the toolbar, the indicators, the power bar), else REFUSED.
    AC_RETAIL_UI_WINDOW_OP_SET_VISIBLE = 3,
};
enum AcRetailUiWindowResult {
    AC_RETAIL_UI_WINDOW_RESULT_NONE      = 0,
    AC_RETAIL_UI_WINDOW_RESULT_APPLIED   = 1,
    AC_RETAIL_UI_WINDOW_RESULT_NOT_FOUND = 2, // no such window in the client's UI (not in world)
    AC_RETAIL_UI_WINDOW_RESULT_REFUSED   = 3, // an unknown op, or the call faulted
};
// One request at a time: UE writes the fields, then publish_seq (one past the last); the bridge applies it on its next
// frame and answers with ack_seq = publish_seq and the result. A request still pending when the bridge attaches is
// dropped (ack_seq takes publish_seq).
typedef struct AcRetailUiWindowRequest {
    uint32_t publish_seq;
    uint32_t op;          // AcRetailUiWindowOp
    uint32_t element_id;
    int32_t a;
    int32_t b;
    uint32_t ack_seq;     // bridge-written
    uint32_t result;      // bridge-written AcRetailUiWindowResult
    uint32_t _reserved;
} AcRetailUiWindowRequest;
typedef struct AcRetailUiExtension {
    AcRetailUiLayout layout;
    AcRetailUiWindowRequest request;
} AcRetailUiExtension;

#define AC_RETAIL_CHAT_WINDOW_COUNT 5u
#define AC_RETAIL_CHAT_MAX_GLYPHS 10000u
#define AC_RETAIL_CHAT_REPLY_LINK 1u

typedef struct AcRetailChatGlyph {
    uint16_t code_unit;
    uint16_t flags;
    uint32_t argb;
} AcRetailChatGlyph;

typedef struct AcRetailChatWindowHistory {
    uint32_t count;
    AcRetailChatGlyph glyphs[AC_RETAIL_CHAT_MAX_GLYPHS];
} AcRetailChatWindowHistory;

typedef struct AcRetailChatSnapshot {
    volatile uint32_t seq;
    uint32_t request_seq;
    uint32_t player_iid;
    uint32_t player_epoch;
    uint32_t next_event_seq;
    uint32_t window_mask; // Main, Speech, Allegiance, Fellowship, Channels
    AcRetailChatWindowHistory windows[AC_RETAIL_CHAT_WINDOW_COUNT];
} AcRetailChatSnapshot;

typedef struct AcRetailChatHistory {
    volatile uint32_t request_seq; // host-written, nonzero
    AcRetailChatSnapshot snapshot;
} AcRetailChatHistory;

// Chat window order matches AcRetailChatSnapshot. Paired with retail_ui.layout.seq.
typedef struct AcRetailChatFilters {
    uint32_t player_iid;
    uint32_t player_epoch;
    uint32_t window_mask;
    uint32_t _reserved;
    uint64_t masks[AC_RETAIL_CHAT_WINDOW_COUNT];
} AcRetailChatFilters;

// v195 (#5387): how each gameplay window shows in the retail client, one row per AcRetailUiLayout.windows row in the
// same order, written with the layout under retail_ui.layout.seq (re/wire/ui-layout-state.md,
// re/offsets/ui-layout-state.md). saved_visibility is the player module's 0x1000008A for the window (1 shown, 0 hidden);
// live_visible is the window element's UIElement::IsVisible; the opacities are a chat window's ChatInterface resting
// (+0x600) and active (+0x604) values.
enum AcRetailUiWindowDisplayFlags {
    AC_RETAIL_UI_DISPLAY_SAVED_VISIBILITY = 1u << 0, // the module holds 0x1000008A for the window
    AC_RETAIL_UI_DISPLAY_LIVE_VISIBLE     = 1u << 1, // live_visible was read
    AC_RETAIL_UI_DISPLAY_OPACITY          = 1u << 2, // default_opacity and active_opacity were read (chat windows only)
};
typedef struct AcRetailUiWindowDisplayRow {
    uint32_t element_id;       // the gameplay layout's element (0 for an unused row)
    uint32_t flags;            // AcRetailUiWindowDisplayFlags
    uint32_t saved_visibility; // 0x1000008A: 1 shown, 0 hidden
    uint32_t live_visible;     // 1 shown, 0 hidden
    float default_opacity;     // at rest
    float active_opacity;      // pointer over the window, or its entry focused
    uint32_t _reserved;
} AcRetailUiWindowDisplayRow;
typedef struct AcRetailUiWindowDisplay {
    AcRetailUiWindowDisplayRow windows[AC_RETAIL_UI_WINDOW_COUNT];
} AcRetailUiWindowDisplay;

// Retail's 28-bit taper seed for the active login. Paired with retail_ui.layout.seq.
// A zero player or epoch means unavailable. A seed of zero is valid.
typedef struct AcRetailSpellFormulaSeed {
    uint32_t player_iid;
    uint32_t player_epoch;
    uint32_t seed;
    uint32_t _reserved;
} AcRetailSpellFormulaSeed;

// v93: per-object CPhysicsPart translucency, the value a TransparentPart animation hook
// ramps (CPhysicsPart::SetTranslucency -> curTranslucency, 0 = opaque, 1 = invisible).
// The Holtburg monument door fades its only part 0 -> ~0.92 over ~0.27 s when used and
// back on close (live-verified 2026-09-15, issue #1416); the retail client renders that
// ramp, then parks the part at NODRAW_DS (AC_OBJ_NODRAW). One record per object in a cell
// (cell_id != 0) with a translucent part this frame; an absent object is fully opaque.
// Contained objects (cell 0) are skipped: they have no mirrored actor, so a record would
// only spend the bounded budget. A wielded item reads its wielder's cell and is recorded,
// so a weenie's steady translucency (a Hollow weapon's 0.7) reaches the mirror. The local
// player's rig is capped at its CPhysicsObj.translucencyOriginal (issue #3462), which drops
// acclient's near-camera self-fade (#1523) and keeps a translucent weapon it wields. Readers
// treat translucent_parts == live_parts as a whole-object fade and apply min_translucency;
// a partial set (some parts opaque) is diagnostic only until per-part visibility ships.
// The two frames are appended to AcBridgeShared and share the matching world buffer's
// seqlock and active_index, exactly like animation_parts.
#define AC_TRANSLUCENCY_MAX_OBJECTS 256u
#define AC_TRANSLUCENCY_TRUNCATED 0x1u // more objects were translucent than fit
typedef struct AcObjectTranslucency {
    uint32_t object_id;
    uint32_t live_parts;        // non-null CPhysicsPart slots scanned
    uint32_t translucent_parts; // of those, curTranslucency > 0
    float    min_translucency;  // over live parts (0 when any part is opaque)
    float    max_translucency;
} AcObjectTranslucency;
typedef struct AcTranslucencyFrame {
    uint64_t frame_index; // must equal the paired AcFrameHeader::frame_index
    uint32_t count;
    uint32_t flags;       // AC_TRANSLUCENCY_TRUNCATED
    AcObjectTranslucency objects[AC_TRANSLUCENCY_MAX_OBJECTS];
} AcTranslucencyFrame;

// v95: client-owned child attachments (issue #1504). The client keeps every wielded or
// otherwise parented object in the parent CPhysicsObj's CHILDLIST (children @ +0x44): the
// child pointer, the parent PART index the child rides, the wield location id, and the
// child's Frame relative to that part. CPhysicsObj::UpdateChild composes the child's world
// frame as parts[part].pos.frame * frame (or the object frame when part >= num_parts); the
// frame carries no scale. One record per child of a WORLD-PLACED parent (cell_id != 0),
// published so a presentation replacement can re-seat the child on its own hand without
// inferring ownership from proximity. The child object is also published in the object
// table under child object_id with its client-derived world transform; readers that do not
// re-seat children ignore this channel and lose nothing. Zero count means no attachments
// this frame (never "unchanged"). The two frames are appended to AcBridgeShared and share
// the matching world buffer's seqlock and active_index, exactly like translucency.
#define AC_ATTACHMENT_MAX_RECORDS 256u
// more attachments were live than fit and some were dropped: a child missing from a truncated frame
// may still be attached. (The writer prefers to keep the local player's own children, #4184; that is
// best effort and not part of this contract; neither is record order.)
#define AC_ATTACHMENT_TRUNCATED 0x1u
typedef struct AcObjectAttachment {
    uint32_t object_id;   // the child (wielded weapon, shield, held item)
    uint32_t parent_id;   // the owning CPhysicsObj (verified: child.parent == parent)
    uint32_t parent_part; // CHILDLIST.part_numbers[i]; >= parent part count => object frame
    uint32_t location_id; // CHILDLIST.location_ids[i] (Placement/wield location; diagnostic)
    AcQuat   rotation;    // CHILDLIST.frames[i] orientation relative to the parent part frame
    AcVec3   origin;      // CHILDLIST.frames[i] origin, meters, relative to the parent part frame
} AcObjectAttachment;
typedef struct AcAttachmentFrame {
    uint64_t frame_index; // must equal the paired AcFrameHeader::frame_index
    uint32_t count;
    uint32_t flags;       // AC_ATTACHMENT_TRUNCATED
    AcObjectAttachment records[AC_ATTACHMENT_MAX_RECORDS];
} AcAttachmentFrame;

// Selection indicator (v97): the client-authored inputs behind retail's VividTargetIndicator
// -- the four corner markers around the selected object and the screen-edge arrow when it is
// off-screen (re/offsets/selection-indicator.md). The bridge mirrors retail's own decisions
// rather than letting a reader infer them: DISPLAY_ON is PlayerModule::VividTargetingIndicator
// (player option 14), HAS_TARGET is VividTargetIndicator::SetSelected's acceptance (never the
// player, a player-owned object, or an object inside a container, and the object must have a
// physics object), color is gmRadarUI::GetBlipColor(target) -- the radar pip's semantic RGBA,
// resolved even for objects the radar never lists -- and the sphere is
// CPhysicsObj::GetSelectionSphere in the object's own frame (AC meters, object scale applied),
// or retail's 0.1 m fallback when the setup has none. PRESENTATION mirror: the reader projects
// and draws it and never writes back. SINGLE-buffered with its own seqlock; the bridge bumps
// seq only on change.
enum AcSelectionIndicatorFlags {
    AC_SELECTION_INDICATOR_NONE       = 0,
    AC_SELECTION_INDICATOR_VALID      = 1u << 0, // populated this session; clear = unknown, show nothing
    AC_SELECTION_INDICATOR_DISPLAY_ON = 1u << 1, // the retail Vivid Targeting Indicator option is on
    AC_SELECTION_INDICATOR_HAS_TARGET = 1u << 2, // target_iid, color, and sphere describe a target
};

// 48 bytes, align 4 (x86 == x64).
typedef struct AcSelectionIndicator {
    uint32_t seq;           // seqlock (odd = write in progress); bumps only on change
    uint32_t flags;         // AcSelectionIndicatorFlags
    uint32_t target_iid;    // accepted indicator target (0 unless HAS_TARGET)
    float    color_rgba[4]; // gmRadarUI::GetBlipColor(target_iid)
    AcVec3   sphere_center; // selection sphere center in the object frame, AC meters
    float    sphere_radius; // selection sphere radius, AC meters
    uint32_t _reserved;     // zero; keeps the tail 8-byte aligned
} AcSelectionIndicator;

// Background appraisal (v98, ADR 0046 P3-14b). UE appraises owned items without selecting them:
// the bridge calls the client's CM_Item::Event_Appraise (RVA 0x2A94A0, cdecl bool(uint iid)) --
// the leaf retail's examine panel funnels into, which packs GameAction 0xC8 and sends it -- and
// NOT the AcInput::use_seq EXAMINE verb, which selects the item first (moving the player's
// target) and shares a coalescing one-slot mailbox with world clicks. The answer arrives on the
// existing receive paths (the AC_UI_EVENT_APPRAISAL record and the item-detail snapshot); the
// examine panel ignores an appraisal it did not ask for, and the UI busy count is untouched
// (live-proven, re/tools/frida/appraise_direct_probe.js). Two single-writer blocks:
//
//   AcAppraisalRequest (UE writes): {iid, seq} published as ONE aligned 64-bit value
//     (AcBridge_RequestAppraisal), so the bridge never pairs a sequence with another request's
//     iid. The bridge latches the value it first sees at attach and acts once per later change.
//   AcAppraisalAck (bridge writes, seqlocked): the request sequence it consumed, the iid, and
//     what happened (AcAppraisalAckResult). SENT means the request left for the server, not that
//     an answer arrived; the reader correlates the answer on the receive paths by iid.
//
// One request is meant to be outstanding at a time: a second publish before the bridge consumed
// the first replaces it (the ack names the sequence actually consumed). Not gated on the UE input
// heartbeat: an appraisal is a read that never moves the character, and every consumed request
// is answered. The reader owns pacing and priority (UAcInventoryDomain's queue).
//
// On ACE an appraisal also becomes the player's "last appraised object", which admin commands act
// on. So that an MCP appraise followed by a command (the ADR 0043 mailbox's EXAMINE, then an
// '@' admin SEND_COMMAND) keeps its target, the bridge answers DEFERRED, sending nothing, for
// AC_APPRAISAL_MCP_HOLD_MS after it dispatches either.
enum AcAppraisalAckResult {
    AC_APPRAISAL_ACK_NONE         = 0, // nothing consumed yet this section
    AC_APPRAISAL_ACK_SENT         = 1, // Event_Appraise returned true: the request left for the server
    AC_APPRAISAL_ACK_SEND_FAILED  = 2, // Event_Appraise returned false: the client could not send it
    AC_APPRAISAL_ACK_NOT_IN_WORLD = 3, // no player in world; nothing sent
    AC_APPRAISAL_ACK_INVALID      = 4, // iid 0; nothing sent
    AC_APPRAISAL_ACK_FAULTED      = 5, // the call faulted (caught); whether it sent is unknown
    AC_APPRAISAL_ACK_DEFERRED     = 6, // an MCP appraise/command handoff is in progress; nothing sent
};

#define AC_APPRAISAL_MCP_HOLD_MS 60000u

// 16 bytes, align 4 (x86 == x64); appended at an 8-aligned offset so the {iid, seq} pair is one
// naturally aligned 64-bit word on both ABIs.
typedef struct AcAppraisalRequest {
    uint32_t iid;          // low word of the atomic pair: the object to appraise
    uint32_t seq;          // high word: bumped once per request (0 = never published)
    uint32_t _reserved[2]; // zero
} AcAppraisalRequest;

// 32 bytes, align 4. Seqlocked like AcSelection; written only when a request is consumed.
typedef struct AcAppraisalAck {
    uint32_t seq;          // seqlock (odd = write in progress)
    uint32_t bridge_epoch; // the bridge instance that wrote it (inventory header epoch)
    uint32_t request_seq;  // the AcAppraisalRequest.seq this answers
    uint32_t iid;          // the iid that request named
    uint32_t result;       // AcAppraisalAckResult
    uint32_t _reserved[3]; // zero
} AcAppraisalAck;

// Spell-favorite editing (v112, ADR 0035 P1; #2191). UE edits the client-owned favorite list of the
// OPEN spell tab the way retail's drag and drop does: there is no in-place replace, each tab is an
// ordered list, and the bridge makes exactly one native call on the EndScene thread
// (re/offsets/action-bar.md "Editing favorites"):
//
//   PLACE  gmSpellcastingUI::AddSpellShortcut (RVA 0x0C7F10, thiscall(spell, pos, allowReplace=true)):
//          insert before `position`; position == count appends; a spell already in the tab MOVES
//          (retail removes it first, so an old index below position lands at position - 1).
//   REMOVE SpellCastSubMenu::RemoveSpellFromMenu (RVA 0x0C74E0, thiscall(spell)) on the open tab.
//
// Both update the client's list synchronously and send the server's GameAction (0x1E3 add /
// 0x1E4 remove); ACE never acknowledges, so APPLIED means "the client list changed as asked and the
// packets were sent", not a server confirmation. The new list arrives through AcActionBar.
//
// v116 (#2227) adds SELECT_TAB on the same request/ack: open `tab` the way a click on retail's tab
// number does (re/offsets/action-bar.md "Selecting a tab"): UIElement_Panel::OpenTab (RVA 0x06C110)
// on the tab view at gmSpellcastingUI +0x5FC with the tab's button id, then UpdateEndowmentIcon and
// UpdateCastButtonTooltip. Client-only UI state (no server packet), refused (STALE) out of magic
// stance, where retail's tab keys do nothing. spell_id, position and expected_tab_count are unused
// (zero); the ack's observed_index is the open tab afterwards and observed_count its spell count.
//
// v119 (#2196) adds APPEND_TO_TAB: a spell dropped on ANOTHER tab's number, as retail's
// gmSpellcastingUI::HandleDropRelease (RVA 0x0C8520) takes it: SpellCastSubMenu::AddFavorite
// (RVA 0x0C7C50, thiscall(spell, pos = -1, allowReplace = true), ret 0Ch) on THAT tab's submenu, then
// UpdateEndowmentIcon and UpdateCastButtonTooltip. It appends to `tab` and leaves the open tab open
// and unchanged (retail does not switch). `tab` is the target, never the open tab (STALE);
// expected_tab_count is the target's count UE saw; position is unused (zero). A spell the target
// already holds is ALREADY_IN_TAB, with nothing called. The ack's observed_index and observed_count
// are the spell's index in the TARGET tab and its count afterwards.
//
//   AcSpellFavoriteRequest (UE writes, seqlocked: seq odd while writing, a new even nonzero seq per
//     request). The bridge latches the seq it first sees at attach (an old request is never
//     replayed), ignores an odd or repeated seq, and answers every later one exactly once.
//   AcSpellFavoriteAck (bridge writes, seqlocked): the request it consumed and what happened.
//
// v133 (#2590) adds PLACE_IN_TAB, the Split spell bar's edit on a tab that need not be open:
// SpellCastSubMenu::AddFavorite(&subMenus[tab], spell, position, allowReplace = true) on THAT tab's
// submenu, then UpdateEndowmentIcon and UpdateCastButtonTooltip (re/offsets/action-bar.md "Split spell
// bars"). It never opens a tab, so it is not bound to the open tab the way PLACE/REMOVE are; it still
// needs magic stance with the bar shown (STALE otherwise). `tab` is the target (open or not) and
// expected_tab_count its count as UE saw it (STALE when it moved); a position past the end is clamped
// to an append. With source_tab_plus_one == 0 a spell the target already holds moves inside it (the
// PLACE index rule; onto its own place is UNCHANGED). With a source (never the target: INVALID), the
// spell must be on the source (NOT_IN_TAB) and not on the target (ALREADY_IN_TAB); the bridge checks
// the target can take the insert and the spell is learned BEFORE anything is called, then calls
// SpellCastSubMenu::RemoveSpellFromMenu on the source (GameAction 0x1E4) and AddFavorite on the target
// (0x1E3) in that order, retail's drag between tabs. The ack's observed_index / observed_count are the
// spell's index in the TARGET tab and the target's count afterwards; APPLIED means both lists read
// back as planned.
//
// One request is meant to be in flight at a time (UAcActionBarDomain enforces it); a second publish
// before the bridge consumed the first replaces it, and the ack names the sequence consumed.
enum AcSpellFavoriteOp {
    AC_SPELL_FAVORITE_OP_NONE   = 0,
    AC_SPELL_FAVORITE_OP_PLACE  = 1, // insert before position (== count appends); moves an existing copy
    AC_SPELL_FAVORITE_OP_REMOVE = 2, // remove the spell from the open tab
    AC_SPELL_FAVORITE_OP_SELECT_TAB = 3, // v116: open `tab` (no spell)
    AC_SPELL_FAVORITE_OP_APPEND_TO_TAB = 4, // v119: append the spell to `tab`, not the open tab
    AC_SPELL_FAVORITE_OP_PLACE_IN_TAB = 5,  // v133: insert before position on ANY tab (no tab switch),
                                            // optionally removing it from source_tab_plus_one - 1 first
};

enum AcSpellFavoriteResult {
    AC_SPELL_FAVORITE_RESULT_NONE         = 0, // nothing consumed yet this section
    AC_SPELL_FAVORITE_RESULT_APPLIED      = 1, // the list changed as asked; the server packet was sent
    AC_SPELL_FAVORITE_RESULT_STALE        = 2, // not the open tab, its count moved, or not in magic stance
    AC_SPELL_FAVORITE_RESULT_NOT_LEARNED  = 3, // PLACE of a spell the character has not learned
    AC_SPELL_FAVORITE_RESULT_NOT_IN_TAB   = 4, // REMOVE of a spell the open tab does not hold
    AC_SPELL_FAVORITE_RESULT_INVALID      = 5, // bad op, spell 0, tab > 7, or position > count
    AC_SPELL_FAVORITE_RESULT_NOT_IN_WORLD = 6, // no player in world
    AC_SPELL_FAVORITE_RESULT_UNCHANGED    = 7, // a move onto the spell's own place, or SELECT_TAB of
                                                 // the tab already open; nothing called
    AC_SPELL_FAVORITE_RESULT_FAULTED      = 8, // the call faulted or left an unexpected list; disabled
    AC_SPELL_FAVORITE_RESULT_UNAVAILABLE  = 9, // the feature is off (prologue mismatch, an earlier
                                               // fault) or the client list cannot take the edit now
    AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB = 10, // v119 APPEND_TO_TAB: the target tab holds the spell
};

// 32 bytes, align 4 (x86 == x64); appended at an 8-aligned offset.
typedef struct AcSpellFavoriteRequest {
    uint32_t seq;                // seqlock: odd while UE writes; each request a new even nonzero value
    uint32_t op;                 // AcSpellFavoriteOp
    uint32_t spell_id;
    uint32_t tab;                // PLACE/REMOVE: the tab UE saw open (0..7); they act on the open tab
                                 // only. SELECT_TAB: the tab to open. APPEND_TO_TAB: the tab appended
                                 // to (never the open one)
    uint32_t position;           // PLACE: insert before this index; == expected_tab_count appends
    uint32_t expected_tab_count; // the count UE decided from: the open tab's (PLACE/REMOVE) or the
                                 // target's (APPEND_TO_TAB, PLACE_IN_TAB)
    uint32_t source_tab_plus_one; // v133 PLACE_IN_TAB: 0 = no source; else the tab (1..8 = tab 0..7)
                                  // the spell moves out of in the same EndScene (was _reserved[0];
                                  // zero for every other op)
    uint32_t _reserved;          // zero
} AcSpellFavoriteRequest;

// 48 bytes, align 4. Seqlocked like AcAppraisalAck; written only when a request is consumed.
typedef struct AcSpellFavoriteAck {
    uint32_t seq;            // seqlock (odd = write in progress)
    uint32_t bridge_epoch;   // the bridge instance that wrote it (inventory header epoch)
    uint32_t request_seq;    // the AcSpellFavoriteRequest.seq this answers
    uint32_t op;             // echo
    uint32_t spell_id;       // echo
    uint32_t tab;            // echo
    uint32_t position;       // echo
    uint32_t result;         // AcSpellFavoriteResult
    int32_t  observed_index; // the spell's index in the open tab afterwards (-1 = absent or unknown);
                             // SELECT_TAB: the open tab afterwards (-1 = unknown); APPEND_TO_TAB:
                             // the spell's index in the TARGET tab
    uint32_t observed_count; // the open tab's count afterwards (before, when nothing was called);
                             // APPEND_TO_TAB: the target tab's
    uint32_t _reserved[2];   // zero
} AcSpellFavoriteAck;

// World-object name query (v115, ADR 0013 world tooltip WT-2; #2199). UE's world tooltip names
// whatever the pointer is over; the radar, inventory and selection carry names for only some
// objects (no corpse, door, ground item, or the player when unselected). UE asks the bridge for
// one iid at a time and the bridge answers on the client main thread with the client's own name:
//
//   ACCWeenieObject::GetObjectName  RVA 0x18F510  thiscall char*(NameType, int), on the weenie
//   the bridge looks up in CObjectMaint's weenie table, called with (NAME_APPROPRIATE = 2, 0) --
//   what retail's tooltip shows through the static wrapper at 0x18F840 (never called): the
//   singular, or the plural for a stack of more than one. Live-proven for a corpse, a ground item,
//   a ground stack, a chest, a door, an NPC and the player (re/offsets/ui-semantic-events.md
//   "World-object names"). The bridge compares the function's prologue once before its first call.
//
//   AcWorldNameRequest (UE writes): {iid, seq} as ONE aligned 64-bit value
//     (AcBridge_RequestWorldName), latched at attach and consumed once per change, exactly like
//     AcAppraisalRequest.
//   AcWorldNameAck (bridge writes, seqlocked): the request it consumed, the result, the weenie's
//     ITEM_TYPE mask and the name (NUL-terminated, truncated to 63 bytes).
//
// One request is meant to be in flight at a time (FAcWorldNameQuery enforces it); a second publish
// before the bridge consumed the first replaces it, and the ack names the sequence consumed. A read:
// never gated on the UE input heartbeat, never moves the selection.
enum AcWorldNameResult {
    AC_WORLD_NAME_NONE         = 0, // nothing consumed yet this section
    AC_WORLD_NAME_NAMED        = 1, // name holds the client's name for iid
    AC_WORLD_NAME_UNKNOWN      = 2, // the client has no weenie (or no name) for iid right now
    AC_WORLD_NAME_NOT_IN_WORLD = 3, // no player in world; nothing called
    AC_WORLD_NAME_INVALID      = 4, // iid 0; nothing called
    AC_WORLD_NAME_UNAVAILABLE  = 5, // the query is off (prologue mismatch or an earlier fault)
    AC_WORLD_NAME_FAULTED      = 6, // the call faulted (caught); the query is now off
};

#define AC_WORLD_NAME_MAX 64u

// 16 bytes, align 4 (x86 == x64); appended at an 8-aligned offset so the {iid, seq} pair is one
// naturally aligned 64-bit word on both ABIs.
typedef struct AcWorldNameRequest {
    uint32_t iid;          // low word of the atomic pair: the object to name
    uint32_t seq;          // high word: bumped once per request (0 = never published)
    uint32_t _reserved[2]; // zero
} AcWorldNameRequest;

// 96 bytes, align 4. Seqlocked like AcAppraisalAck; written only when a request is consumed.
typedef struct AcWorldNameAck {
    uint32_t seq;                     // seqlock (odd = write in progress)
    uint32_t bridge_epoch;            // the bridge instance that wrote it (inventory header epoch)
    uint32_t request_seq;             // the AcWorldNameRequest.seq this answers
    uint32_t iid;                     // the iid that request named
    uint32_t result;                  // AcWorldNameResult
    uint32_t item_type;               // the weenie's ITEM_TYPE mask when it has a weenie, else 0
    // v122 (#2290; were zero reserved words): the weenie's stack count and its class's largest
    // stack when it has a weenie, else 0 -- a ground stack's count, which a SPLIT_FROM_WORLD asks
    // for part of (an object that does not stack reads 0 or 1 and a max of 0 or 1).
    uint32_t stack_size;
    uint32_t max_stack_size;
    char     name[AC_WORLD_NAME_MAX]; // NUL-terminated when NAMED, else empty
} AcWorldNameAck;

// v152 (#3490): the answered object's icon, written right after AcWorldNameAck for the same request
// (request_seq and iid stamp it, so a reader pairs it with the ack it read). 32 bytes, align 4; the DIDs
// are 0 without a weenie. Seqlocked like the ack.
typedef struct AcWorldNameArt {
    uint32_t seq;               // seqlock (odd = write in progress)
    uint32_t bridge_epoch;      // as the ack's
    uint32_t request_seq;       // the AcWorldNameRequest.seq this answers
    uint32_t iid;               // the iid that request named
    uint32_t icon_did;          // PublicWeenieDesc._iconID
    uint32_t underlay_icon_did; // PublicWeenieDesc._iconUnderlayID
    uint32_t overlay_icon_did;  // PublicWeenieDesc._iconOverlayID
    // v153 (#3516; was a zero reserved word): PublicWeenieDesc._bitfield (ACCWeenieObject +0x100), 0 without
    // a weenie. AC_WEENIE_BITFIELD_STUCK marks an object that never leaves its place (a portal, a chest).
    uint32_t weenie_bitfield;
} AcWorldNameArt;

#define AC_WEENIE_BITFIELD_STUCK 0x4u

// v154 (#3698): retail input actions. UE asks the client to run one of retail's own keymap actions, named
// by its input action id and the input map (keymap section) that binds it: the ids the client's
// CMasterInputMap carries (re/offsets/retail-input-actions.md). The bridge hands each, in order, to the
// callback the client registered for that map (CInputManager::m_inputMapList) through
// CInputManager::SendActionToListeners, the call a key press ends in, so retail's handler decides what
// it does (CPlayerSystem's selection cycling, ACCmdInterp's autorun, ClientUISystem's use and examine).
//
// A single-producer ring: UE fills entries[write_seq % AC_RETAIL_ACTION_RING], then advances write_seq;
// the bridge runs every entry from read_seq up to write_seq on the client thread and advances read_seq.
// UE never writes past read_seq + AC_RETAIL_ACTION_RING (the queue answers 0: full). The bridge's first
// observation latches read_seq to write_seq, so requests left by an earlier session never run.
#define AC_RETAIL_ACTION_RING 16u

enum AcRetailActionFlags {
    AC_RETAIL_ACTION_START = 1u << 0, // the key went down (InputEvent.m_fStart); clear: it came up
};

enum AcRetailActionResult {
    AC_RETAIL_ACTION_RESULT_NONE         = 0,
    AC_RETAIL_ACTION_RESULT_DISPATCHED   = 1, // handed to the map's callback
    AC_RETAIL_ACTION_RESULT_NOT_IN_WORLD = 2, // no player: not run
    AC_RETAIL_ACTION_RESULT_NO_INPUT_MAP = 3, // no callback is registered for that map: not run
    AC_RETAIL_ACTION_RESULT_UNAVAILABLE  = 4, // the dispatch's prologue did not match: the channel is off
    AC_RETAIL_ACTION_RESULT_FAULTED      = 5, // the dispatch faulted: the channel is off
    AC_RETAIL_ACTION_RESULT_INVALID      = 6, // action 0
};

// 16 bytes, align 4.
typedef struct AcRetailActionRequest {
    uint32_t action;    // retail input action id (0 is invalid)
    uint32_t input_map; // the input map that binds it (an m_inputMapList map id)
    uint32_t flags;     // AcRetailActionFlags
    uint32_t _reserved; // zero
} AcRetailActionRequest;

// 288 bytes, align 4; appended at an 8-aligned offset.
typedef struct AcRetailActionTransport {
    uint32_t write_seq;    // UE: requests queued (modular; entries[(write_seq - 1) % RING] is the newest)
    uint32_t read_seq;     // bridge: requests run or refused
    uint32_t bridge_epoch; // the bridge instance that last advanced read_seq (inventory header epoch)
    uint32_t last_action;  // the last request's action
    uint32_t last_result;  // AcRetailActionResult of the last request
    uint32_t dispatched;   // requests handed to a callback (wraps)
    uint32_t refused;      // requests not run, for any reason (wraps)
    uint32_t _reserved;    // zero
    AcRetailActionRequest entries[AC_RETAIL_ACTION_RING];
} AcRetailActionTransport;

// The full shared region. One instance mapped by all processes. `input` is appended
// AFTER the buffers so the control/buffer offsets are byte-identical to v2 -- a v2
// reader that ignores input still maps the read path correctly.
// v117 (#2002). Same slots, identity, generation and seqlock as item details.
// Appended separately so AcItemDetailRecord remains 1024 bytes and all old offsets stay fixed.
#define AC_ITEM_EXAMINE_DESCRIPTION_MAX 1024u
#define AC_ITEM_EXAMINE_NAME_MAX 64u
enum AcItemExaminePresent {
    AC_ITEM_EXAMINE_DESCRIPTION = 1u << 0,
    AC_ITEM_EXAMINE_TINKER = 1u << 1,
    AC_ITEM_EXAMINE_IMBUER = 1u << 2,
    AC_ITEM_EXAMINE_SLAYER = 1u << 3,
    AC_ITEM_EXAMINE_CLEAVE = 1u << 4,
    AC_ITEM_EXAMINE_UNIQUE = 1u << 5,
    AC_ITEM_EXAMINE_PLAYER_DAMAGE = 1u << 6,
    AC_ITEM_EXAMINE_XP = 1u << 7,
    AC_ITEM_EXAMINE_REQUIREMENT_1 = 1u << 8, // four consecutive name bits
    AC_ITEM_EXAMINE_COOLDOWN = 1u << 12,
    AC_ITEM_EXAMINE_SHARED_COOLDOWN = 1u << 13,
};
enum AcItemExamineSpecial {
    AC_ITEM_EXAMINE_MULTI_STRIKE = 1u << 0,
    AC_ITEM_EXAMINE_MAGIC_ABSORBING = 1u << 1,
    AC_ITEM_EXAMINE_CRUSHING_BLOW = 1u << 2,
    AC_ITEM_EXAMINE_BITING_STRIKE = 1u << 3,
    AC_ITEM_EXAMINE_ARMOR_CLEAVING = 1u << 4,
    AC_ITEM_EXAMINE_RESISTANCE_CLEAVING = 1u << 5,
    AC_ITEM_EXAMINE_CAST_ON_STRIKE = 1u << 6,
    AC_ITEM_EXAMINE_LEFT_TETHER = 1u << 7,
};
typedef struct AcItemExamineRecord {
    uint32_t iid;
    uint32_t player_epoch;
    uint32_t detail_generation;
    uint32_t present;
    uint32_t truncated; // same bits as present, for bounded text
    uint32_t special;
    int32_t unique_count;
    int32_t cleave_count;
    int32_t resistance_type;
    float player_damage;
    uint64_t total_xp;
    uint64_t next_level_xp;
    double cooldown_seconds;
    int32_t shared_cooldown;
    uint32_t _pad;
    char description[AC_ITEM_EXAMINE_DESCRIPTION_MAX];
    char last_tinkered_by[AC_ITEM_EXAMINE_NAME_MAX];
    char imbued_by[AC_ITEM_EXAMINE_NAME_MAX];
    char slayer[AC_ITEM_EXAMINE_NAME_MAX];
    char requirement_names[4][AC_ITEM_EXAMINE_NAME_MAX];
} AcItemExamineRecord;
typedef struct AcItemExamineTail {
    AcItemExamineRecord records[AC_ITEM_DETAIL_MAX];
} AcItemExamineTail;

// v157 (#3832): what retail's item examine panel shows of an item's use, beside the v117 examine record and
// under the same slots, identity and seqlock. Each line is gated as ItemExamineUI gates it, in the bridge (a
// present bit means the panel would print the line); re/offsets/item-examine-panel.md "Use lines" has the
// functions, properties and formats.
#define AC_ITEM_USE_TEXT_MAX 512u
#define AC_ITEM_USE_NAME_MAX 64u
enum AcItemUsePresent {
    AC_ITEM_USE_TEXT              = 1u << 0,  // use_text: string 14, verbatim
    AC_ITEM_USE_MIN_LEVEL         = 1u << 1,  // min_level: int 86 > 0
    AC_ITEM_USE_MAX_LEVEL         = 1u << 2,  // max_level: int 87 > 0
    AC_ITEM_USE_DESTINATION       = 1u << 3,  // destination: string 38
    AC_ITEM_USE_LEVEL             = 1u << 4,  // use_level: int 369 > 0
    AC_ITEM_USE_SKILL             = 1u << 5,  // use_skill, use_skill_level, use_skill_name: ints 366 and 367 nonzero
    AC_ITEM_USE_SPECIALIZED       = 1u << 6,  // specialized_skill, specialized_skill_name: int 368 nonzero
    AC_ITEM_USE_BOOST             = 1u << 7,  // booster_vital (2, 4 or 6), boost_value: ints 89 and 90, not a healer
    AC_ITEM_USE_HEALING_BONUS     = 1u << 8,  // boost_value: int 90 on a healer
    AC_ITEM_USE_RESTORATION       = 1u << 9,  // restoration_percent: float 100 x 100 on a healer
    AC_ITEM_USE_CAPACITY          = 1u << 10, // items_capacity, containers_capacity (the weenie's; either > 0)
    AC_ITEM_USE_PAGES             = 1u << 11, // pages_used, pages_max: ints 174 and 175
    AC_ITEM_USE_LOCK              = 1u << 12, // locked: bool 3 (1 Locked, 0 Unlocked)
    AC_ITEM_USE_LOCK_RESISTANCE   = 1u << 13, // lock_resistance: int 38 (a lockpick's bonus without bool 3)
    AC_ITEM_USE_LOCKPICK_CHANCE   = 1u << 14, // lockpick_chance: int 173 (the lock's difficulty word)
    AC_ITEM_USE_STORED_MANA       = 1u << 15, // stored_mana: int 107, no spell book
    AC_ITEM_USE_EFFICIENCY        = 1u << 16, // efficiency_percent: float 87 x 100, no spell book
    AC_ITEM_USE_DESTROY_CHANCE    = 1u << 17, // destroy_percent: float 137 x 100, no spell book
    AC_ITEM_USE_KEYS              = 1u << 18, // keys: int 193
    AC_ITEM_USE_UNLIMITED         = 1u << 19, // bool 63 set: uses remaining Unlimited
    AC_ITEM_USE_STRUCTURE         = 1u << 20, // structure: int 92, uses remaining
    AC_ITEM_USE_UNKNOWN_USES      = 1u << 21, // a failed appraisal of a healer or lockpick: uses remaining Unknown
    AC_ITEM_USE_CRAFTSMAN         = 1u << 22, // craftsman: string 25, unless bool 85 or 94 is set
    AC_ITEM_USE_PORTAL            = 1u << 23, // v163: portal_bitmask: int 111 present on a TYPE_PORTAL weenie (AcPortalBitmask)
    AC_ITEM_USE_LIFESPAN          = 1u << 24, // v163: remaining_lifespan: int 268 seconds, with ints 267 and 98 present
    AC_ITEM_USE_READ              = 1u << 31, // the record was filled from the appraisal (absent bits: no such line)
};
typedef struct AcItemUseRecord {
    uint32_t iid;
    uint32_t player_epoch;
    uint32_t detail_generation;
    uint32_t present;   // AcItemUsePresent
    uint32_t truncated; // the same bits, for a bounded string cut short
    int32_t  min_level;
    int32_t  max_level;
    int32_t  use_level;
    int32_t  use_skill;
    int32_t  use_skill_level;
    int32_t  specialized_skill;
    int32_t  booster_vital;       // 2 Health, 4 Stamina, 6 Mana
    int32_t  boost_value;         // negative depletes
    int32_t  restoration_percent; // truncated, as retail prints it
    int32_t  items_capacity;
    int32_t  containers_capacity;
    int32_t  pages_used;
    int32_t  pages_max;
    int32_t  locked;
    int32_t  lock_resistance;
    int32_t  lockpick_chance;     // 0..100
    int32_t  stored_mana;
    int32_t  efficiency_percent;  // truncated
    int32_t  destroy_percent;     // truncated
    int32_t  keys;
    int32_t  structure;
    uint32_t portal_bitmask;      // v163 (was _reserved[0]): AcPortalBitmask, with AC_ITEM_USE_PORTAL
    int32_t  remaining_lifespan;  // v163 (was _reserved[1]): seconds when appraised, negative while it disintegrates
    char     use_text[AC_ITEM_USE_TEXT_MAX];
    char     destination[AC_ITEM_USE_NAME_MAX];
    char     craftsman[AC_ITEM_USE_NAME_MAX];
    char     use_skill_name[AC_ITEM_USE_NAME_MAX];         // the client's SkillSystem::InqSkillName, else "Unknown Skill"
    char     specialized_skill_name[AC_ITEM_USE_NAME_MAX];
} AcItemUseRecord;
typedef struct AcItemUseTail {
    AcItemUseRecord records[AC_ITEM_DETAIL_MAX];
} AcItemUseTail;
// v163: a portal's PortalBitmask (STypeInt 111). Retail's examine panel prints the PK, NoPKLite, NoNPK,
// NoRecall and NoSummon bits, in that order; the server also enforces the rest. Undef (0) bars every player.
enum AcPortalBitmask {
    AC_PORTAL_UNRESTRICTED   = 0x001u,
    AC_PORTAL_NO_PK          = 0x002u,  // "Player Killers may not use this portal."
    AC_PORTAL_NO_PK_LITE     = 0x004u,  // "Lite Player Killers may not use this portal."
    AC_PORTAL_NO_NPK         = 0x008u,  // "Non-Player Killers may not use this portal."
    AC_PORTAL_NO_SUMMON      = 0x010u,  // "This portal cannot be summoned."
    AC_PORTAL_NO_RECALL      = 0x020u,  // "This portal cannot be recalled nor linked to."
    AC_PORTAL_ONLY_OLTHOI    = 0x040u,
    AC_PORTAL_NO_OLTHOI      = 0x080u,
    AC_PORTAL_NO_VITAE       = 0x100u,
    AC_PORTAL_NO_NEW_ACCOUNT = 0x200u,
};

// v161 (#4010): an item's inscription as retail's examine panel holds it, beside the v117 examine record and the
// v157 use record under the same slots, identity and seqlock (ItemExamineUI::SetInscription 0x4AE670 and
// SetInscriptionEditableState 0x4ACAA0; re/offsets/item-examine-panel.md "Inscription"). The inscription's text is
// the detail record's text.
#define AC_ITEM_INSCRIPTION_NAME_MAX 64u
enum AcItemInscriptionFlags {
    AC_ITEM_INSCRIPTION_READ             = 1u << 0,  // the record was filled from the appraisal
    AC_ITEM_INSCRIPTION_INSCRIBABLE      = 1u << 1,  // PublicWeenieDesc._bitfield BF_INSCRIBABLE (0x2)
    AC_ITEM_INSCRIPTION_EDITABLE         = 1u << 2,  // inscribable, owned by the player, and no scribe or the
                                                     // player is the scribe (retail's rule, less its PSR case)
    AC_ITEM_INSCRIPTION_SCRIBE_TRUNCATED = 1u << 3,  // scribe_name was cut short
    AC_ITEM_INSCRIPTION_SCRIBE_IS_PLAYER = 1u << 4,  // the scribe is this player (_stricmp, as retail compares),
                                                     // whether or not the player carried it when appraised
};
typedef struct AcItemInscriptionRecord {
    uint32_t iid;
    uint32_t player_epoch;
    uint32_t detail_generation;
    uint32_t flags;                                  // AcItemInscriptionFlags
    char     scribe_name[AC_ITEM_INSCRIPTION_NAME_MAX];  // string 8, UTF-8; empty = nobody has inscribed it
} AcItemInscriptionRecord;
typedef struct AcItemInscriptionTail {
    AcItemInscriptionRecord records[AC_ITEM_DETAIL_MAX];
} AcItemInscriptionTail;

// v164 (#4641): the rest of retail's item examine lines, beside the v117 examine, v157 use and v161 inscription
// records under the same slots, identity and seqlock (re/offsets/item-examine-panel.md "The v164 lines"). A
// present bit means the panel would print the line; the values are raw, and a reader words them as the panel does.
#define AC_ITEM_LINES_NAME_MAX 64u
enum AcItemLinesPresent {
    AC_ITEM_LINES_EQUIP              = 1u << 0,  // valid_locations, ammo_type: the weenie's (ACCWeenieObject +0xC0, +0xE8)
    AC_ITEM_LINES_RANGE              = 1u << 1,  // max_velocity, velocity_estimated: a missile weapon's profile (+0x30, +0x40)
    AC_ITEM_LINES_ELEMENTAL_BONUS    = 1u << 2,  // elemental_damage_bonus: int 204 > 0
    AC_ITEM_LINES_SALVAGED           = 1u << 3,  // salvaged_count: int 170, with int 105 present
    AC_ITEM_LINES_CLOAK              = 1u << 4,  // int 352 == 2 ("a chance to reduce an incoming attack by 200")
    AC_ITEM_LINES_ALLEGIANCE_RANK    = 1u << 5,  // allegiance_rank: int 110 >= 1
    AC_ITEM_LINES_HERITAGE           = 1u << 6,  // heritage, heritage_name: int 188 nonzero, named by the client
    AC_ITEM_LINES_ATTRIBUTE          = 1u << 7,  // attribute, attribute_level, attribute_name: ints 257 and 258 > 0
    AC_ITEM_LINES_VITAL              = 1u << 8,  // vital, vital_level, vital_name: ints 259 and 260 > 0
    AC_ITEM_LINES_ALLOWED_WIELDER    = 1u << 9,  // bool 85 == 1: "Wield requires " + allowed_name
    AC_ITEM_LINES_ALLOWED_ACTIVATOR  = 1u << 10, // bool 94 == 1: "This item can only be activated by " + allowed_name
    AC_ITEM_LINES_ALLOWED_NAME       = 1u << 11, // allowed_name: string 25 (absent: "the original owner")
    AC_ITEM_LINES_READ               = 1u << 31, // the record was filled from the appraisal (absent bits: no such line)
};
typedef struct AcItemLinesRecord {
    uint32_t iid;
    uint32_t player_epoch;
    uint32_t detail_generation;
    uint32_t present;                 // AcItemLinesPresent
    uint32_t truncated;               // the same bits, for a bounded name cut short
    uint32_t valid_locations;         // EquipMask: 0x200000 shield, 0x400000 missile weapon, 0x800000 ammunition
    int32_t  ammo_type;               // 1 arrows, 2 quarrels, 4 atlatl darts
    int32_t  elemental_damage_bonus;  // int 204
    int32_t  salvaged_count;          // int 170 (the salvage's workmanship is int 105 / this)
    int32_t  allegiance_rank;         // int 110
    int32_t  heritage;                // int 188
    int32_t  attribute;               // int 257
    int32_t  attribute_level;         // int 258
    int32_t  vital;                   // int 259
    int32_t  vital_level;             // int 260
    int32_t  velocity_estimated;      // nonzero: the range is "based on STRENGTH 100"
    double   max_velocity;            // the weapon profile's, in m/s
    char     heritage_name[AC_ITEM_LINES_NAME_MAX];   // the client's heritage name (0x5B57C0)
    char     attribute_name[AC_ITEM_LINES_NAME_MAX];  // the client's attribute name (0x5C97E0)
    char     vital_name[AC_ITEM_LINES_NAME_MAX];      // the client's vital name (0x5C9880)
    char     allowed_name[AC_ITEM_LINES_NAME_MAX];    // string 25, the client's bytes as the examine names copy them
} AcItemLinesRecord;
typedef struct AcItemLinesTail {
    AcItemLinesRecord records[AC_ITEM_DETAIL_MAX];
} AcItemLinesTail;

// v128 nameplate roster (#2340). The creatures the client keeps loaded near the player, for
// floating nameplates that reach past the radar's 75 m (outdoors; 25 m inside). Source: the
// world walk's own object table (AC_OBJ_IS_CREATURE, never the local player), restricted to
// what retail would put on the radar (ACCWeenieObject::InqShowableOnRadar: PublicWeenieDesc
// radar behavior 2, 3 or 4 -- this drops forges, markers and other creature-typed props), with
// the distance from SmartBox::convert_to_player_space (meters, 3D, the radar's conversion).
// The nearest AC_NAMEPLATE_MAX_ENTRIES inside AC_NAMEPLATE_MAX_RANGE_METERS are published,
// sorted by distance; candidate_count says how many were in range (TRUNCATED when more).
// How far the client keeps objects is the SERVER's choice: on ACE outdoors everything within
// about 96 m (four landcells) is loaded and objects up to about 120 m often are; indoors it is
// the visible cells. A reader slider past ~100 m therefore shows only what happens to be loaded.
//
// Relation, per entry, is the client's own: ATTACKABLE is ClientCombatSystem::ObjectIsAttackable
// (RVA 0x16B340 -- what retail's toolbar uses to decide to query health), PLAYER is the
// PublicWeenieDesc player bit ACCWeenieObject::IsPlayer returns (pwd._bitfield bit 3). Readers
// classify: hostile = ATTACKABLE; player = PLAYER and not ATTACKABLE; NPC = neither. The two
// are only meaningful with RELATION_VALID; a fault clears it for that entry alone. Fellowship
// membership is not here: the social snapshot carries the fellow iids at any range.
// The two frames share the matching world buffer's seqlock and active index, exactly like the
// attachment frames; frame_index must equal the paired AcFrameHeader::frame_index.
#define AC_NAMEPLATE_MAX_ENTRIES     64u
#define AC_NAMEPLATE_NAME_MAX        64u
#define AC_NAMEPLATE_MAX_RANGE_METERS 150.0f
enum AcNameplateFrameFlags {
    AC_NAMEPLATE_FRAME_VALID     = 1u << 0, // the roster was gathered this frame (in world)
    AC_NAMEPLATE_FRAME_TRUNCATED = 1u << 1, // more candidates in range than entries
};
enum AcNameplateEntryFlags {
    AC_NAMEPLATE_RELATION_VALID = 1u << 0, // ATTACKABLE and PLAYER were read this frame
    AC_NAMEPLATE_ATTACKABLE     = 1u << 1, // ClientCombatSystem::ObjectIsAttackable
    AC_NAMEPLATE_PLAYER         = 1u << 2, // PublicWeenieDesc player bit (IsPlayer)
    AC_NAMEPLATE_NAME_VALID     = 1u << 3, // name holds GetObjectName(0, 0)
};
typedef struct AcNameplateEntry {
    uint32_t object_id;
    uint32_t flags;          // AcNameplateEntryFlags
    float    distance;       // meters from the player, 3D, client player space
    uint32_t _reserved;
    char     name[AC_NAMEPLATE_NAME_MAX]; // UTF-8 display name, NUL-terminated (empty without NAME_VALID)
} AcNameplateEntry;
typedef struct AcNameplateFrame {
    uint64_t frame_index;     // must equal the paired AcFrameHeader::frame_index
    uint32_t count;           // valid entries[], nearest first
    uint32_t flags;           // AcNameplateFrameFlags
    uint32_t candidate_count; // showable creatures within max_range before the cap
    float    max_range;       // AC_NAMEPLATE_MAX_RANGE_METERS (meters) the roster was cut at
    uint32_t _reserved[2];
    AcNameplateEntry entries[AC_NAMEPLATE_MAX_ENTRIES];
} AcNameplateFrame;

// Play-script-type events (v134, #2345 S2): every GameMessageScript (0xF755) the client handled,
// as SmartBox::HandlePlayScriptType (RVA 0x520B0) saw it -- the object, the PScriptType and the
// speed (a landed spell's TargetEffect plays with the speed of its formula's first scarab:
// I 0.05, II 0.2, III 0.4, IV 0.5, V 0.6, VI-VIII 1.0; re/offsets/chat.md "Estimated effects").
// The v20 AcScriptEvents ring carries only the resolved script DID, which does not map back to a
// spell; this one carries the type. Recorded after the original returns; a NETBLOB_QUEUED (4)
// return is skipped (the object was not known yet, and the client replays the blob once it is,
// so the same script would otherwise arrive twice).
//
// SYNC: exactly AcScriptEvents' contract -- single writer (the client's main thread, at the
// publish tick), the slot stored FIRST and then published by incrementing `seq`; a reader keeps
// its own last-seen seq, consumes [last, seq), resynchronizes to seq - MAX on a lap and, after
// copying, re-reads `seq` to drop any slot the writer may have overwritten meanwhile.
#define AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS 128u

typedef struct AcScriptTypeEvent {
    uint32_t object_id;   // the object the script played on (never 0)
    uint32_t script_type; // PScriptType (e.g. 44 Fire Vulnerability's TargetEffect, 146 PS_DispelLife)
    float    speed;       // the message's speed (a spell's: its first scarab's scale)
    uint32_t client_ms;   // GetTickCount() when the client handled it
} AcScriptTypeEvent;

typedef struct AcScriptTypeEvents {
    uint32_t seq;         // total events ever written; event i lives at events[i % MAX]
    uint32_t _reserved[3];
    AcScriptTypeEvent events[AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS];
} AcScriptTypeEvents;

// Active item cooldowns (v135, #2679): the player's running item cooldown groups, from the
// enchantment registry's cooldown list (CACQualities +0x70 -> CEnchantmentRegistry +0x0C; a record
// whose enchant id is 0x18000 | cooldown_id, cooldown_id below 0x8000; re/offsets/item-shortcuts.md).
// An item is cooling down while its node's cooldown_id (AC_INVENTORY_META_COOLDOWN) is listed here;
// every item of the group shares the one entry, as retail's UIElement_UIItem::UpdateCooldownDisplay
// asks the registry by the item's _cooldown_id. Gathered every publish tick with the item shortcuts.
//
// SYNC: SINGLE-buffered with its own seqlock like AcVitals (odd = write in progress); the bridge
// republishes only when a value changes, so while a cooldown runs it bumps every tick (remaining
// falls). A cleared AC_ITEM_COOLDOWNS_VALID means unknown (no player, a fault), not "none running".
#define AC_ITEM_COOLDOWN_MAX 32u

enum AcItemCooldownsFlags {
    AC_ITEM_COOLDOWNS_NONE = 0,
    AC_ITEM_COOLDOWNS_VALID = 1u << 0,     // the registry was read in full this tick
    AC_ITEM_COOLDOWNS_TRUNCATED = 1u << 1, // more than AC_ITEM_COOLDOWN_MAX groups were running
};

typedef struct AcItemCooldown {
    uint32_t cooldown_id; // the group (1..0x7FFF); never 0
    float    duration;    // the running cooldown's whole length, seconds (> 0)
    float    remaining;   // seconds left at the gather, in (0, duration]
    uint32_t _reserved;
} AcItemCooldown;

typedef struct AcItemCooldowns {
    uint32_t seq;        // seqlock (odd = write in progress); bumps only on change
    uint32_t flags;      // AcItemCooldownsFlags
    uint32_t player_iid; // the player whose registry was read (0 = no player)
    uint32_t count;      // valid entries in cooldowns[], each cooldown_id once
    AcItemCooldown cooldowns[AC_ITEM_COOLDOWN_MAX];
} AcItemCooldowns;

// The size UE presents the hidden client's frames at (v136, #2836): UE's game viewport in
// physical pixels, 0 x 0 for no request. In world the bridge forces the client to a
// resolution of the same aspect that fits both frame transports (AC_LEGACY_FRAME_MAX_* and
// AC_OVERLAY_MAX_*), so Original View and the Decal overlay fill the viewport rather than
// letterboxing the player's retail resolution (bridge/src/client_display_policy.h).
// UE is the sole writer, seqlocked (odd = write in progress); it republishes every tick.
typedef struct AcClientDisplayRequest {
    uint32_t seq;
    uint32_t width;
    uint32_t height;
    uint32_t _reserved;
} AcClientDisplayRequest;

// The server's dialogs (v138, #2902): its OK popups (Communication_PopUpString: the welcome
// line, the Training Academy's hints) and its yes/no questions (Character_ConfirmationRequest
// type 7, which ACE's InqYesNo emote sends: a barber's "no refund" offer; v150, #3327: also types 2, 3
// and 6, asked before a skill, attribute or augmentation change, worded as retail's with " Continue?"
// after the server's text; no layout change, same kind). v149: also the
// client's own yes/no questions (KIND_CLIENT_YES_NO), each published while the client shows it and
// closed when it stops showing it (answered here or in the client, or closed by its owner). The client still
// shows its own dialog (in the hidden window); the bridge also publishes each one here, in four
// slots each naming its serial (a reader orders them by it): a new one takes an empty slot, else
// the oldest that is not an OPEN yes/no, so popups never push out a question. A yes/no stays OPEN until
// it is answered, the server withdraws it (ConfirmationDone, its 30 s expiry) or the player
// leaves the world. UE answers through the response: the bridge acks it (accepted_seq =
// publish_seq) and, for an OPEN yes/no of its own epoch, sends the answer through the
// client's ConfirmationResponse(server_type, server_context, yes) on the game thread (a client
// question: presses the shown dialog's own Yes or No); sent, the question closes; refused, it stays
// OPEN and its answer_refusals count rises, so the reader asks again.
// The bridge is the only writer of the snapshot (seqlocked, odd = write in progress); UE
// writes the response under the input mutex.
#define AC_SERVER_DIALOG_SCHEMA 1u
#define AC_SERVER_DIALOG_TEXT_MAX 512u
#define AC_SERVER_DIALOG_MAX 4u

enum AcServerDialogFlags {
    AC_SERVER_DIALOG_NONE  = 0,
    AC_SERVER_DIALOG_VALID = 1u << 0,   // the bridge publishes dialogs (its hooks are installed)
};

enum AcServerDialogKind {
    AC_SERVER_DIALOG_KIND_NONE   = 0,
    AC_SERVER_DIALOG_KIND_NOTICE = 1,   // text and OK; nothing goes back to the server
    AC_SERVER_DIALOG_KIND_YES_NO = 2,   // text, Yes and No; the answer goes back
    // v149: the client's own yes/no (DialogFactory::MakeCallbackDialogInCurrentUI); server_type 0,
    // server_context the client's dialog context; the answer presses that dialog's Yes or No.
    AC_SERVER_DIALOG_KIND_CLIENT_YES_NO = 3,
};

enum AcServerDialogEntryFlags {
    AC_SERVER_DIALOG_ENTRY_OPEN           = 1u << 0, // a yes/no still waiting for its answer
    AC_SERVER_DIALOG_ENTRY_TEXT_TRUNCATED = 1u << 1, // the server's text was longer than text[]
};

enum AcServerDialogDecision {
    AC_SERVER_DIALOG_DECISION_NONE = 0,
    AC_SERVER_DIALOG_DECISION_YES  = 1,
    AC_SERVER_DIALOG_DECISION_NO   = 2,
};

typedef struct AcServerDialogEntry {
    uint32_t serial;          // this bridge's count of dialogs, from 1; 0 = an empty slot
    uint32_t kind;            // AcServerDialogKind
    uint32_t flags;           // AcServerDialogEntryFlags
    uint32_t server_type;     // a yes/no's confirmation type (7; v150, #3327: also 2, 3 and 6: a skill, attribute or
                              // augmentation change); 0 for a notice or a client question
    uint32_t server_context;  // the server's id for a yes/no, sent back with the answer; a client question's dialog context
    uint32_t text_length;     // bytes excluding the terminator
    uint32_t answer_refusals; // answers the client refused to send; the question is still OPEN
    uint32_t _reserved;
    char text[AC_SERVER_DIALOG_TEXT_MAX]; // NUL-terminated, as the client received it
} AcServerDialogEntry;

typedef struct AcServerDialogSnapshot {
    uint32_t seq;             // seqlock
    uint32_t schema;          // AC_SERVER_DIALOG_SCHEMA
    uint32_t flags;           // AcServerDialogFlags
    uint32_t bridge_epoch;    // the publishing bridge (inventory_extension.header.bridge_epoch)
    uint32_t latest_serial;   // the newest entry's serial; 0 = none yet; a reinjected bridge numbers on
    uint32_t _reserved[3];
    AcServerDialogEntry entries[AC_SERVER_DIALOG_MAX];
} AcServerDialogSnapshot;

typedef struct AcServerDialogResponse {
    uint32_t publish_seq;     // UE bumps it once the fields below are written
    uint32_t accepted_seq;    // the bridge copies publish_seq when it takes the answer
    uint32_t schema;          // AC_SERVER_DIALOG_SCHEMA (the bridge sets it)
    uint32_t bridge_epoch;    // the snapshot's epoch the answer is for
    uint32_t serial;          // the yes/no answered
    uint32_t decision;        // AcServerDialogDecision
    uint32_t _reserved[2];
} AcServerDialogResponse;

typedef struct AcServerDialogTransport {
    AcServerDialogSnapshot snapshot; // bridge -> reader
    AcServerDialogResponse response; // reader (UE) -> bridge
} AcServerDialogTransport;

// The barber (v139, #2903): retail's own barber page (gmBarberUI), opened by the server's
// StartBarber, driven by UE. Retail's barber is its character creator again (the same
// CharGenState, CharGen DAT lists and preview; re/offsets/barber.md), so while the page is open
// the bridge publishes it through the creation channels above, flagged
// AC_PREWORLD_CREATION_CATALOG_BARBER / AC_PREWORLD_CREATION_STATE_BARBER: the catalog as in
// creation; the state's echo carries heritage_key, gender_key and the appearance fields (eyes,
// nose, mouth, hair colour, eye colour, hair style, skin and hair shade; every other field zero),
// and its preview arrays the page's own preview figure. This block carries the session and UE's
// edits. Each request is applied on the game thread through retail's own barber calls, so the
// page, its preview and Apply's FinishBarber stay retail's: Apply sends the server the look the
// state shows; Cancel hides the page and sends nothing (retail's). The bridge is the session's only
// writer (seqlocked); UE writes the request under the input mutex.
#define AC_BARBER_SCHEMA 1u
#define AC_BARBER_OPTION_MAX 3u

enum AcBarberSessionFlags {
    AC_BARBER_SESSION_NONE  = 0,
    AC_BARBER_SESSION_VALID = 1u << 0,  // the bridge drives the barber (its hooks are installed)
    AC_BARBER_SESSION_OPEN  = 1u << 1,  // retail's barber page is open now
};

enum AcBarberOperation {
    AC_BARBER_OP_NONE   = 0,
    AC_BARBER_OP_CHOOSE = 1,  // target: AcPreWorldCreationOptionKind (EYES, NOSE, MOUTH, HAIR_STYLE,
                              // HAIR_COLOR, EYE_COLOR); value: the option's native index
    AC_BARBER_OP_SHADE  = 2,  // target: AcBarberShadeTarget; shade: 0..1 as the state's shades
    AC_BARBER_OP_OPTION = 3,  // target: the body option, 0..AC_BARBER_OPTION_MAX-1; value: 1 on, 0 off
    AC_BARBER_OP_APPLY  = 4,  // retail's Apply: FinishBarber with the look shown, then the page hides
    AC_BARBER_OP_CANCEL = 5,  // retail's Cancel: the page hides; nothing is sent
};

enum AcBarberShadeTarget {
    AC_BARBER_SHADE_SKIN = 1,
    AC_BARBER_SHADE_HAIR = 2,
};

enum AcBarberResult {
    AC_BARBER_RESULT_NONE    = 0,
    AC_BARBER_RESULT_APPLIED = 1,  // retail took it (the state shows the result)
    AC_BARBER_RESULT_REFUSED = 2,  // stale session, page closed, unknown target or out of range
};

typedef struct AcBarberSession {
    uint32_t seq;                 // seqlock
    uint32_t schema;              // AC_BARBER_SCHEMA
    uint32_t flags;               // AcBarberSessionFlags
    uint32_t bridge_epoch;
    uint32_t session_generation;  // bumps each time the page opens; 0 = never opened
    uint32_t heritage_key;        // the character's heritage and gender (fixed for the session)
    uint32_t gender_key;
    uint32_t option_mask;         // bit i: retail offers body option i for this character
    uint32_t option_state;        // bit i: body option i is on
    uint32_t last_request_seq;    // the request publish_seq the bridge last took
    uint32_t last_result;         // AcBarberResult for it
    uint32_t _reserved[5];
} AcBarberSession;

typedef struct AcBarberRequest {
    uint32_t publish_seq;         // UE bumps it once the fields below are written
    uint32_t accepted_seq;        // the bridge copies publish_seq when it takes the request
    uint32_t schema;              // AC_BARBER_SCHEMA (the bridge sets it)
    uint32_t bridge_epoch;        // the session's epoch the request is for
    uint32_t session_generation;  // the session the request is for
    uint32_t operation;           // AcBarberOperation
    uint32_t target;              // per operation
    int32_t value;                // per operation
    float shade;                  // AC_BARBER_OP_SHADE
    uint32_t _reserved[7];
} AcBarberRequest;

typedef struct AcBarberExtension {
    AcBarberSession session;      // bridge -> reader
    AcBarberRequest request;      // reader (UE) -> bridge
} AcBarberExtension;

// The retail camera override (v142, #2892 P3; re/offsets/camera.md "Viewer pose override"). UE
// publishes the cinematic camera's pose in AC terms every tick it wants the hidden client to
// frame the same picture, so Original View revealed mid-shot shows the same view, old and new.
// The bridge swaps that pose into SmartBox::set_viewer's per-frame calls (also_sought == 0;
// teleports and resets pass through) and sets SmartBox.m_fGameFOV so the retail projection's
// vertical FOV matches, restoring the client's value afterwards. It lets go when ENABLED clears,
// when the request's seq has not moved for AC_RETAIL_CAMERA_STALE_MS (a stopped editor cannot
// leave the pose stuck), or on eject; the client's chase camera then eases back by itself.
// Indoors (v143): portal rendering starts from SmartBox.viewer_cell, which the client derives from
// its own camera, so while the player is in an EnvCell the bridge resolves the cell holding the
// pose each frame with the client's CPhysicsObj::AdjustPosition, searching from the player's cell
// (the request's cell stays the outdoor landcell under the point; its origin is moved into the
// player's landblock), shows the pose in that cell and sets viewer_cell to it; a frame whose pose
// is in no cell (inside a wall) is left to the client's camera. A v142 bridge refused indoors
// (REFUSED_INDOOR); a v143 bridge reports that only when its update_viewer hook is not installed.
#define AC_RETAIL_CAMERA_STALE_MS 500u

enum AcRetailCameraFlags {
    AC_RETAIL_CAMERA_ENABLED = 1u << 0,  // UE wants the override; clear to let the client go
};

enum AcRetailCameraState {
    AC_RETAIL_CAMERA_STATE_IDLE           = 0,  // no live request; the client's own camera
    AC_RETAIL_CAMERA_STATE_HOLDING        = 1,  // the requested pose is on screen
    AC_RETAIL_CAMERA_STATE_REFUSED_POSE   = 2,  // not an outdoor landcell, or a non-finite value
    AC_RETAIL_CAMERA_STATE_REFUSED_INDOOR = 3,  // the player is in an EnvCell and the bridge cannot follow (v142 always)
    AC_RETAIL_CAMERA_STATE_UNAVAILABLE    = 4,  // the set_viewer hook is not installed
};

// UE is the sole writer, seqlocked (odd = write in progress); every write bumps seq, which is
// also the heartbeat.
typedef struct AcRetailCameraRequest {
    uint32_t seq;
    uint32_t flags;         // AcRetailCameraFlags
    uint32_t objcell_id;    // outdoor landcell: landblock x and y in the top bytes, index 1-64
    float    origin[3];     // metres, local to that landblock (x and y in [0, 192))
    float    rotation[4];   // the frame quaternion w, x, y, z
    float    vertical_fov;  // radians; 0 keeps the client's own FOV
    uint32_t _reserved;
} AcRetailCameraRequest;

// The bridge is the sole writer, seqlocked.
typedef struct AcRetailCameraStatus {
    uint32_t seq;
    uint32_t state;         // AcRetailCameraState
    uint32_t request_seq;   // the request seq the state is for
    uint32_t held_frames;   // set_viewer calls the pose replaced (wraps)
} AcRetailCameraStatus;

typedef struct AcRetailCameraOverride {
    AcRetailCameraRequest request;  // reader (UE) -> bridge
    AcRetailCameraStatus status;    // bridge -> reader
} AcRetailCameraOverride;

// Secure trade (v144, #3019; re/offsets/trade.md). Retail's ClientTradeSystem (the singleton at
// 0x0087174C) owns one Trade: our list and the partner's, both acceptance flags. The server opens a
// trade with RegisterTrade (no question first; ACE enforces Ignore Trade Requests) and every change
// arrives as its echo, which the client applies to the Trade and to its own (hidden) trade window.
// The bridge publishes the session each frame from ClientTradeSystem.m_iidTradePartner (+0x18; the
// Trade keeps a stale partner and status after a close, so it never says whether one is open) and
// both lists as inventory nodes, and applies UE's request through ClientTradeSystem's own calls, so
// the server stays the authority and the client's window follows the same echoes. Retail has no
// request that takes back one item: RESET clears both lists. The bridge is the session's only
// writer (seqlocked); UE writes the request under the input mutex.
#define AC_TRADE_SCHEMA 1u
#define AC_TRADE_MAX_ITEMS 128u

enum AcTradeSessionFlags {
    AC_TRADE_SESSION_NONE             = 0,
    AC_TRADE_SESSION_VALID            = 1u << 0,  // the bridge drives trade (its calls passed their prologue checks)
    AC_TRADE_SESSION_OPEN             = 1u << 1,  // a partner is registered (ClientTradeSystem +0x18 != 0)
    AC_TRADE_SESSION_INITIATOR        = 1u << 2,  // you opened it
    AC_TRADE_SESSION_ACCEPTED         = 1u << 3,  // you accepted the trade as it stands
    AC_TRADE_SESSION_PARTNER_ACCEPTED = 1u << 4,  // your partner did
    AC_TRADE_SESSION_SELF_OVERFLOW    = 1u << 5,  // your list holds more than AC_TRADE_MAX_ITEMS
    AC_TRADE_SESSION_PARTNER_OVERFLOW = 1u << 6,  // the partner's does
};

enum AcTradeOperation {
    AC_TRADE_OP_NONE    = 0,
    AC_TRADE_OP_OPEN    = 1,  // target_iid: the player to trade with (AttemptToOpenTradeNegotiations); no trade open
    AC_TRADE_OP_ADD     = 2,  // target_iid: an item you carry, added to your list (AddItemToSelfTradeList)
    AC_TRADE_OP_ACCEPT  = 3,  // accept the trade as it stands (AcceptTrade)
    AC_TRADE_OP_DECLINE = 4,  // take back your acceptance (DeclineTrade)
    AC_TRADE_OP_RESET   = 5,  // clear both lists (ResetTrade)
    AC_TRADE_OP_CLOSE   = 6,  // end the trade (CloseTradeNegotiations)
};

enum AcTradeResult {
    AC_TRADE_RESULT_NONE    = 0,
    AC_TRADE_RESULT_SENT    = 1,  // the client sent it; the server's echo changes the session
    AC_TRADE_RESULT_REFUSED = 2,  // nothing was sent; last_refusal says why
};

enum AcTradeRefusal {
    AC_TRADE_REFUSAL_NONE            = 0,
    AC_TRADE_REFUSAL_STALE           = 1,  // another bridge or another trade than the request names
    AC_TRADE_REFUSAL_UNAVAILABLE     = 2,  // the bridge does not drive trade, or no player
    AC_TRADE_REFUSAL_NOT_TRADING     = 3,  // no trade is open
    AC_TRADE_REFUSAL_ALREADY_TRADING = 4,  // OPEN while a trade is open
    AC_TRADE_REFUSAL_NOT_PEACE       = 5,  // OPEN outside peace mode (the client says so as retail's)
    AC_TRADE_REFUSAL_BAD_TARGET      = 6,  // no such player or item, or it is you
    AC_TRADE_REFUSAL_NOT_CARRIED     = 7,  // ADD of an item you do not carry
    AC_TRADE_REFUSAL_ALREADY_ADDED   = 8,  // ADD of an item already on either list
    AC_TRADE_REFUSAL_LIST_FULL       = 9,  // ADD past AC_TRADE_MAX_ITEMS
    AC_TRADE_REFUSAL_UNKNOWN_OP      = 10,
    AC_TRADE_REFUSAL_OVERFLOW        = 11,  // ACCEPT while a list holds more than AC_TRADE_MAX_ITEMS (never
                                            // accept items no reader can see)
};

typedef struct AcTradeSession {
    uint32_t seq;                 // seqlock
    uint32_t schema;              // AC_TRADE_SCHEMA
    uint32_t flags;               // AcTradeSessionFlags
    uint32_t bridge_epoch;
    uint32_t session_generation;  // bumps each time a trade opens; 0 = none yet
    uint32_t partner_iid;         // 0 while no trade is open
    uint32_t self_count;          // entries in self_items
    uint32_t partner_count;       // entries in partner_items
    uint32_t last_request_seq;    // the request publish_seq the bridge last took
    uint32_t last_result;         // AcTradeResult for it
    uint32_t last_refusal;        // AcTradeRefusal when it was REFUSED
    uint32_t _reserved[5];
    char partner_name[AC_INVENTORY_NAME_MAX];
    AcInventoryNode self_items[AC_TRADE_MAX_ITEMS];     // your list, in the Trade's order
    AcInventoryNode partner_items[AC_TRADE_MAX_ITEMS];  // the partner's, in the Trade's order
} AcTradeSession;

typedef struct AcTradeRequest {
    uint32_t publish_seq;         // UE bumps it once the fields below are written
    uint32_t accepted_seq;        // the bridge copies publish_seq when it takes the request
    uint32_t schema;              // AC_TRADE_SCHEMA (the bridge sets it)
    uint32_t bridge_epoch;        // the session's epoch the request is for
    uint32_t session_generation;  // the trade the request is for (ignored by OPEN)
    uint32_t operation;           // AcTradeOperation
    uint32_t target_iid;          // OPEN: the player; ADD: the item
    uint32_t _reserved[9];
} AcTradeRequest;

typedef struct AcTradeExtension {
    AcTradeSession session;       // bridge -> reader
    AcTradeRequest request;       // reader (UE) -> bridge
} AcTradeExtension;

// Spell-bar endowment (v146, #3209; re/offsets/action-bar.md "Endowment"). Retail's spell bar
// (gmSpellcastingUI) shows one more icon beside the open tab's favorites while the player wields a
// caster whose Use casts a spell (the held-slot item's PublicWeenieDesc._spellID): the endowment.
// Retail keeps it up to date itself (UpdateEndowmentIcon: m_endowmentItemID +0x620,
// m_endowmentSpellID +0x624) and each SpellCastSubMenu remembers whether it is the tab's selection
// (m_endowmentSelected +0x18; a favorite's SetSelected clears it). Retail casts it with
// ItemHolder::UseObject(item, 1, 1): its targeted spell goes at the selected object and the worn
// item stays wielded (the double-click's Use takes a worn item off instead). The bridge publishes
// the endowment with the spell's metadata each frame (seqlocked) and applies UE's request: SELECT
// makes it the open tab's selection as retail's click does, CAST uses it as retail's Cast does.
#define AC_SPELL_ENDOWMENT_SCHEMA 1u

enum AcSpellEndowmentFlags {
    AC_SPELL_ENDOWMENT_NONE    = 0,
    AC_SPELL_ENDOWMENT_VALID   = 1u << 0,  // the bridge read retail's spell bar this frame
    AC_SPELL_ENDOWMENT_PRESENT = 1u << 1,  // a wielded caster's spell (item_iid and spell are set)
};

enum AcSpellEndowmentOperation {
    AC_SPELL_ENDOWMENT_OP_NONE   = 0,
    AC_SPELL_ENDOWMENT_OP_SELECT = 1,  // make it tab's selection; tab must be the open tab
    AC_SPELL_ENDOWMENT_OP_CAST   = 2,  // use item_iid as retail's Cast does (no tab)
};

enum AcSpellEndowmentResult {
    AC_SPELL_ENDOWMENT_RESULT_NONE    = 0,
    AC_SPELL_ENDOWMENT_RESULT_SENT    = 1,  // the client made the call
    AC_SPELL_ENDOWMENT_RESULT_REFUSED = 2,  // nothing was called; last_refusal says why
};

enum AcSpellEndowmentRefusal {
    AC_SPELL_ENDOWMENT_REFUSAL_NONE         = 0,
    AC_SPELL_ENDOWMENT_REFUSAL_STALE        = 1,  // another bridge, or not the endowment item now
    AC_SPELL_ENDOWMENT_REFUSAL_UNAVAILABLE  = 2,  // no spell bar (not in magic stance) or the calls failed checks
    AC_SPELL_ENDOWMENT_REFUSAL_NOT_OPEN_TAB = 3,  // SELECT on a tab that is not open
    AC_SPELL_ENDOWMENT_REFUSAL_UNKNOWN_OP   = 4,
};

typedef struct AcSpellEndowmentState {
    uint32_t seq;               // seqlock
    uint32_t schema;            // AC_SPELL_ENDOWMENT_SCHEMA
    uint32_t flags;             // AcSpellEndowmentFlags
    uint32_t bridge_epoch;
    uint32_t item_iid;          // the caster (m_endowmentItemID); 0 without PRESENT
    uint32_t selected_tabs;     // bit n: tab n's selection is the endowment (m_endowmentSelected)
    uint32_t last_request_seq;  // the request publish_seq the bridge last took
    uint32_t last_result;       // AcSpellEndowmentResult for it
    uint32_t last_refusal;      // AcSpellEndowmentRefusal when it was REFUSED
    uint32_t _reserved[3];
    AcActionBarSpell spell;     // m_endowmentSpellID with a favorite's metadata; zero without PRESENT
} AcSpellEndowmentState;

typedef struct AcSpellEndowmentRequest {
    uint32_t publish_seq;   // UE bumps it once the fields below are written
    uint32_t accepted_seq;  // the bridge copies publish_seq when it takes the request
    uint32_t schema;        // AC_SPELL_ENDOWMENT_SCHEMA (the bridge sets it)
    uint32_t bridge_epoch;  // the state's epoch the request is for
    uint32_t operation;     // AcSpellEndowmentOperation
    uint32_t tab;           // SELECT: the tab (0..7)
    uint32_t item_iid;      // the endowment item the request is for
    uint32_t _reserved;
} AcSpellEndowmentRequest;

typedef struct AcSpellEndowmentExtension {
    AcSpellEndowmentState state;      // bridge -> reader
    AcSpellEndowmentRequest request;  // reader (UE) -> bridge
} AcSpellEndowmentExtension;

// The chess board (v147, #3225; re/offsets/minigame.md). Using a game board in the world opens retail's
// mini-game window (gmMiniGameUI, its board a GameBoardGrid over the client's own chess rules,
// CChessLogic) and joins its game; the server answers each join, move and game end through the client's
// ClientMiniGameSystem notices, which keep that window's state and board current. The bridge publishes
// that state each frame (the window found through the global event handler's BeginGame listeners, no
// detour) and applies UE's request through the window's own calls: a move goes through the same path a
// click on its board takes (the client's rules check it and move the piece, a pawn reaching the last rank
// becomes a queen, then CM_Game::Event_Move sends it), and the server's answer confirms it or puts the
// pieces back. One leaf detour, on the window's GameOver notice, records who won before the window forgets
// the game. The bridge is the session's only writer (seqlocked); UE writes the request under the input
// mutex.
#define AC_MINIGAME_SCHEMA 1u
#define AC_MINIGAME_BOARD_SQUARES 64u
#define AC_MINIGAME_PIECE_ICONS 12u

enum AcMiniGameSessionFlags {
    AC_MINIGAME_SESSION_NONE              = 0,
    AC_MINIGAME_SESSION_VALID             = 1u << 0,  // the bridge found retail's window (its calls passed their prologue checks)
    AC_MINIGAME_SESSION_SHOWN             = 1u << 1,  // retail's window is shown (UIElement::IsVisible)
    AC_MINIGAME_SESSION_IN_GAME           = 1u << 2,  // the window has a game (game_id != 0)
    AC_MINIGAME_SESSION_STALEMATE_OFFERED = 1u << 3,  // you have offered a stalemate (gmMiniGameUI.m_fStalemate)
    AC_MINIGAME_SESSION_CHECK             = 1u << 4,  // the last move put the side to move in check
};

// gmMiniGameUI's state (retail's GS_* values).
enum AcMiniGameState {
    AC_MINIGAME_STATE_NOT_PLAYING      = 0,
    AC_MINIGAME_STATE_JOINING          = 1,  // join sent, waiting for the server
    AC_MINIGAME_STATE_WAITING_TO_START = 2,  // joined, waiting for the other player
    AC_MINIGAME_STATE_MY_TURN          = 3,
    AC_MINIGAME_STATE_MOVING           = 4,  // your move sent, waiting for the server to confirm it
    AC_MINIGAME_STATE_OPPONENT_TURN    = 5,
};

// A board square holds 0 (empty) or a piece: its kind | AC_MINIGAME_PIECE_TEAM_ONE when team 1 owns it.
// Squares are [x * 8 + y], CChessLogic's m_Board[x][y]: x the file, y the rank, team 0 starting on y 0-1.
enum AcMiniGamePiece {
    AC_MINIGAME_PIECE_EMPTY    = 0,
    AC_MINIGAME_PIECE_PAWN     = 1,
    AC_MINIGAME_PIECE_ROOK     = 2,
    AC_MINIGAME_PIECE_KNIGHT   = 3,
    AC_MINIGAME_PIECE_BISHOP   = 4,
    AC_MINIGAME_PIECE_QUEEN    = 5,
    AC_MINIGAME_PIECE_KING     = 6,
    AC_MINIGAME_PIECE_KIND_MASK = 7,
    AC_MINIGAME_PIECE_TEAM_ONE = 8,
};

enum AcMiniGameOperation {
    AC_MINIGAME_OP_NONE      = 0,
    AC_MINIGAME_OP_MOVE      = 1,  // from_x/from_y -> to_x/to_y, your piece on your turn
    AC_MINIGAME_OP_STALEMATE = 2,  // stalemate: 1 offers a stalemate, 0 takes the offer back (CM_Game::Event_Stalemate)
    AC_MINIGAME_OP_RESIGN    = 3,  // leave the game, recorded as your loss when one is in progress (retail's Resign, confirmed)
    AC_MINIGAME_OP_CLOSE     = 4,  // hide retail's window; a game goes on (using the board again shows it)
};

enum AcMiniGameResult {
    AC_MINIGAME_RESULT_NONE    = 0,
    AC_MINIGAME_RESULT_SENT    = 1,  // the client did it; the server's answer changes the session
    AC_MINIGAME_RESULT_REFUSED = 2,  // nothing was sent; last_refusal says why
};

enum AcMiniGameRefusal {
    AC_MINIGAME_REFUSAL_NONE           = 0,
    AC_MINIGAME_REFUSAL_STALE          = 1,  // another bridge or another game than the request names
    AC_MINIGAME_REFUSAL_UNAVAILABLE    = 2,  // the bridge has not found retail's window
    AC_MINIGAME_REFUSAL_NOT_PLAYING    = 3,  // no game in progress
    AC_MINIGAME_REFUSAL_NOT_YOUR_TURN  = 4,
    AC_MINIGAME_REFUSAL_OFF_BOARD      = 5,  // a square outside 0-7
    AC_MINIGAME_REFUSAL_NOT_YOUR_PIECE = 6,  // the from square is empty or the opponent's
    AC_MINIGAME_REFUSAL_ILLEGAL_MOVE   = 7,  // the client's rules refused it: last_move_code is retail's reason
    AC_MINIGAME_REFUSAL_UNKNOWN_OP     = 8,
};

// How the last game the window played ended.
enum AcMiniGameOutcome {
    AC_MINIGAME_OUTCOME_NONE         = 0,
    AC_MINIGAME_OUTCOME_WON          = 1,
    AC_MINIGAME_OUTCOME_LOST         = 2,
    AC_MINIGAME_OUTCOME_STALEMATE    = 3,  // both agreed a stalemate (the server's winner -1)
    AC_MINIGAME_OUTCOME_ENDED        = 4,  // the server ended it with no result (its winner -2)
    AC_MINIGAME_OUTCOME_RESIGNED     = 5,  // you resigned
    AC_MINIGAME_OUTCOME_JOIN_REFUSED = 6,  // the server refused the join
};

typedef struct AcMiniGameSession {
    uint32_t seq;                 // seqlock
    uint32_t schema;              // AC_MINIGAME_SCHEMA
    uint32_t flags;               // AcMiniGameSessionFlags
    uint32_t bridge_epoch;
    uint32_t game_id;             // gmMiniGameUI.m_idCurrentGame: the board's object id; 0 = no game
    uint32_t state;               // AcMiniGameState
    int32_t  team;                // 0 or 1 (team 0 moves first); -1 until the server seats you
    int32_t  side_to_move;        // CChessLogic.m_CurPlayer
    uint32_t game_generation;     // bumps each time a game starts (a join); requests name it
    uint32_t last_request_seq;    // the request publish_seq the bridge last took
    uint32_t last_result;         // AcMiniGameResult for it
    uint32_t last_refusal;        // AcMiniGameRefusal when it was REFUSED
    int32_t  last_move_code;      // the client's ChessMoveResult for the last MOVE (> 0 moved; < 0 retail's reason)
    uint32_t outcome;             // AcMiniGameOutcome of the last game that ended
    uint32_t outcome_game_id;     // that game's board
    uint32_t outcome_generation;  // bumps each time a game ends; 0 = none yet
    // Retail's piece art (GameBoardGrid's m_did* icons): [team * 6 + kind - 1], 0 until the window loaded them.
    uint32_t piece_icons[AC_MINIGAME_PIECE_ICONS];
    uint32_t _reserved[4];        // -> 128 bytes
    uint8_t  board[AC_MINIGAME_BOARD_SQUARES]; // AcMiniGamePiece per square, [x * 8 + y]
} AcMiniGameSession;

typedef struct AcMiniGameRequest {
    uint32_t publish_seq;         // UE bumps it once the fields below are written
    uint32_t accepted_seq;        // the bridge copies publish_seq when it takes the request
    uint32_t schema;              // AC_MINIGAME_SCHEMA (the bridge sets it)
    uint32_t bridge_epoch;        // the session's epoch the request is for
    uint32_t game_generation;     // the game the request is for (CLOSE ignores it)
    uint32_t operation;           // AcMiniGameOperation
    uint32_t from_x;              // MOVE
    uint32_t from_y;
    uint32_t to_x;
    uint32_t to_y;
    uint32_t stalemate;           // STALEMATE: 1 offer, 0 take back
    uint32_t _reserved[5];        // -> 64 bytes
} AcMiniGameRequest;

typedef struct AcMiniGameExtension {
    AcMiniGameSession session;    // bridge -> reader
    AcMiniGameRequest request;    // reader (UE) -> bridge
} AcMiniGameExtension;

// ----------------------------------------------------------------------------
// The book being read (v159, #3987; re/offsets/book.md). Using a book, note, letter or journal makes the
// server send it whole (CM_Writing::SendNotice_OpenBook: the page limits and every page's author and, as a
// rule, its text), and retail's book window (gmBookUI) keeps it: the book's iid, its PageDataList and the
// page it shows. Between frames the bridge finds that window among the global event handler's OpenBook
// listeners (no detour), publishes the book, and applies UE's request through the window's own calls: a page
// turn is gmBookUI::SetCurPage (which asks the server for a page whose text did not come, as retail's does),
// a close hides the window (UIElement::SetVisible(false)), whose own visibility handler closes the book.
// Retail's close saves a page the player may edit (their own, or a blank book's) back to the server with the
// text its window holds, as retail's does; a prewritten page sends nothing. Writing (v160) is retail's too: UE
// puts the player's text into retail's page field (SET_PAGE_TEXT, UIElement_Text::SetText), and retail's own
// page turn or close saves it (or deletes the player's own page left empty); a page turn past the last page,
// while the book has room, adds a page (SetCurPage asks the server for it). The bridge is the session's only
// writer (seqlocked); UE writes the request, and the text with it, under the input mutex.
// Sized for any book the world data holds: at most 100 pages (blank books), 2,000 characters a page (the
// longest page written is 1,024); a longer page or book is cut and flagged, never dropped.
#define AC_BOOK_SCHEMA 1u
#define AC_BOOK_MAX_PAGES 100u
#define AC_BOOK_PAGE_TEXT_MAX 2048u   // bytes with the NUL
#define AC_BOOK_AUTHOR_MAX 64u        // bytes with the NUL (the longest in the world data is 54)
#define AC_BOOK_TITLE_MAX 128u        // bytes with the NUL

enum AcBookFlags {
    AC_BOOK_NONE        = 0,
    AC_BOOK_VALID       = 1u << 0,  // the bridge found retail's window (its calls passed their prologue checks)
    AC_BOOK_OPEN        = 1u << 1,  // a book is open (gmBookUI's bookID and PageDataList are set)
    AC_BOOK_SHOWN       = 1u << 2,  // retail's window is shown (UIElement::IsVisible)
    AC_BOOK_TRUNCATED   = 1u << 3,  // the book has more pages than AC_BOOK_MAX_PAGES; page_count holds the first
    AC_BOOK_REQUEST_PENDING = 1u << 4,  // the window waits on the server (gmBookUI.requestPending)
};

enum AcBookPageFlags {
    AC_BOOK_PAGE_NONE             = 0,
    AC_BOOK_PAGE_TEXT_INCLUDED    = 1u << 0,  // the page's text has come (PageData.textIncluded); else text is empty
    AC_BOOK_PAGE_EDITABLE         = 1u << 1,  // the player may edit it (their own page, or ignoreAuthor), as retail decides
    AC_BOOK_PAGE_TEXT_TRUNCATED   = 1u << 2,
    AC_BOOK_PAGE_AUTHOR_TRUNCATED = 1u << 3,
};

// One page. Text and names are the client's single-byte strings (AC1Legacy::PStringBase<char>) as it holds
// them, NUL-terminated; readers decode them as they decode the client's other text.
typedef struct AcBookPage {
    uint32_t flags;               // AcBookPageFlags
    uint32_t author_id;           // PageData.authorID (0xFFFFFFFF for a prewritten page)
    uint32_t text_length;         // bytes of text before its NUL (the copied length when truncated)
    uint32_t _reserved;
    char     author[AC_BOOK_AUTHOR_MAX];   // PageData.authorName
    char     text[AC_BOOK_PAGE_TEXT_MAX];  // PageData.pageText
} AcBookPage;

enum AcBookOperation {
    AC_BOOK_OP_NONE      = 0,
    AC_BOOK_OP_SHOW_PAGE = 1,  // page: show it in retail's window (gmBookUI::SetCurPage), fetching its text if needed;
                               // page == source_page_count while the book has room adds a page (v160)
    AC_BOOK_OP_CLOSE     = 2,  // hide retail's window; its visibility handler closes the book
    AC_BOOK_OP_SET_PAGE_TEXT = 3,  // v160: page (the one shown, editable, nothing pending): put book_text into
                                   // retail's page field; the next page turn or close saves it
};

enum AcBookResult {
    AC_BOOK_RESULT_NONE    = 0,
    AC_BOOK_RESULT_DONE    = 1,  // the client did it; the session shows the result
    AC_BOOK_RESULT_REFUSED = 2,  // nothing was done; last_refusal says why
};

enum AcBookRefusal {
    AC_BOOK_REFUSAL_NONE        = 0,
    AC_BOOK_REFUSAL_STALE       = 1,  // another bridge or another book than the request names
    AC_BOOK_REFUSAL_UNAVAILABLE = 2,  // the bridge has not found retail's window
    AC_BOOK_REFUSAL_NOT_OPEN    = 3,  // no book is open
    AC_BOOK_REFUSAL_NO_PAGE     = 4,  // the page is outside the book
    AC_BOOK_REFUSAL_UNKNOWN_OP  = 5,
    AC_BOOK_REFUSAL_NOT_EDITABLE = 6,  // v160: the player may not change that page
    AC_BOOK_REFUSAL_NOT_SHOWN   = 7,  // v160: SET_PAGE_TEXT names a page retail's window is not showing
    AC_BOOK_REFUSAL_PENDING     = 8,  // v160: the window waits on the server (requestPending)
    AC_BOOK_REFUSAL_BAD_TEXT    = 9,  // v160: book_text's length is past its buffer, or it holds a NUL
};

typedef struct AcBookSession {
    uint32_t seq;                 // seqlock
    uint32_t schema;              // AC_BOOK_SCHEMA
    uint32_t flags;               // AcBookFlags
    uint32_t bridge_epoch;
    uint32_t book_iid;            // gmBookUI.bookID; 0 = no book
    uint32_t book_generation;     // bumps each time a book opens (another book, or the same one again); requests name it
    uint32_t max_pages;           // gmBookUI.maxNumPages: the most pages the book may hold
    uint32_t max_chars_per_page;  // PageDataList.maxNumCharsPerPage
    uint32_t source_page_count;   // PageDataList.numPages
    uint32_t page_count;          // pages published (<= AC_BOOK_MAX_PAGES)
    int32_t  current_page;        // gmBookUI.curPage: the page retail's window shows; -1 = none
    uint32_t scribe_id;           // gmBookUI.scribeID: who inscribed it; 0 = none
    uint32_t last_request_seq;    // the request publish_seq the bridge last took
    uint32_t last_result;         // AcBookResult for it
    uint32_t last_refusal;        // AcBookRefusal when it was REFUSED
    uint32_t _reserved;           // -> 64 bytes
    char     title[AC_BOOK_TITLE_MAX];  // retail's window title: the inscription when scribe_id != 0, else the object's name
    char     scribe_name[AC_BOOK_AUTHOR_MAX];  // gmBookUI.scribeName
    AcBookPage pages[AC_BOOK_MAX_PAGES];       // [0, page_count) in book order
} AcBookSession;

typedef struct AcBookRequest {
    uint32_t publish_seq;         // UE bumps it once the fields below are written
    uint32_t accepted_seq;        // the bridge copies publish_seq when it takes the request
    uint32_t schema;              // AC_BOOK_SCHEMA (the bridge sets it)
    uint32_t bridge_epoch;        // the session's epoch the request is for
    uint32_t book_generation;     // the book the request is for
    uint32_t operation;           // AcBookOperation
    int32_t  page;                // SHOW_PAGE
    uint32_t _reserved;           // -> 32 bytes
} AcBookRequest;

typedef struct AcBookExtension {
    AcBookSession session;        // bridge -> reader
    AcBookRequest request;        // reader (UE) -> bridge
} AcBookExtension;

// v160 (#3987): the text a SET_PAGE_TEXT request carries, written by UE with the request under the input mutex
// (before it bumps publish_seq) and read by the bridge as it takes the request. The client's single-byte text
// (Windows-1252), not NUL-terminated by contract: text_length bytes of text, then zeros.
typedef struct AcBookText {
    uint32_t text_length;         // bytes of text (< AC_BOOK_PAGE_TEXT_MAX)
    uint32_t _reserved[3];        // -> 16 bytes
    char     text[AC_BOOK_PAGE_TEXT_MAX];
} AcBookText;

// v161 (#4010): UE's inscription for an item the player may inscribe, sent through the client's own
// CM_Writing::Event_SetInscription (opcode 0xBF), as retail's examine panel sends it when its inscription field
// loses focus. The server stays the authority and answers nothing: SENT means the client sent it, and a reader
// appraises the item again to see what the server kept. Empty text erases the inscription and its scribe. UE writes
// the request half under the input mutex and bumps publish_seq last; the bridge writes the answer half, answered_seq
// last.
#define AC_INSCRIPTION_TEXT_MAX AC_ITEM_DETAIL_TEXT_MAX  // so the text reads back whole in the detail record
enum AcInscriptionResult {
    AC_INSCRIPTION_RESULT_NONE    = 0,
    AC_INSCRIPTION_RESULT_SENT    = 1,  // the client sent it to the server
    AC_INSCRIPTION_RESULT_REFUSED = 2,  // nothing was sent; refusal says why
};
enum AcInscriptionRefusal {
    AC_INSCRIPTION_REFUSAL_NONE            = 0,
    AC_INSCRIPTION_REFUSAL_STALE           = 1,  // the request names another bridge
    AC_INSCRIPTION_REFUSAL_UNAVAILABLE     = 2,  // the client's call is not there, or it faulted
    AC_INSCRIPTION_REFUSAL_NO_ITEM         = 3,  // the client knows no such item
    AC_INSCRIPTION_REFUSAL_NOT_INSCRIBABLE = 4,  // the item takes no inscription
    AC_INSCRIPTION_REFUSAL_NOT_OWNED       = 5,  // the player does not carry it
    AC_INSCRIPTION_REFUSAL_OTHER_SCRIBE    = 6,  // someone else inscribed it (its last appraisal says so)
    AC_INSCRIPTION_REFUSAL_BAD_TEXT        = 7,  // text_length is past the buffer, or the text holds a NUL
    AC_INSCRIPTION_REFUSAL_NOT_SENT        = 8,  // the client did not send it (Event_SetInscription returned false)
};
typedef struct AcInscriptionTransport {
    // reader (UE) -> bridge
    uint32_t publish_seq;         // UE bumps it once the fields below are written
    uint32_t bridge_epoch;        // the inventory bridge_epoch the request is for
    uint32_t iid;                 // the item
    uint32_t text_length;         // bytes of text (< AC_INSCRIPTION_TEXT_MAX); 0 erases
    char     text[AC_INSCRIPTION_TEXT_MAX];  // Windows-1252, text_length bytes then zeros
    // bridge -> reader
    uint32_t answered_seq;        // the publish_seq answered last (written after the fields below)
    uint32_t result;              // AcInscriptionResult
    uint32_t refusal;             // AcInscriptionRefusal when REFUSED
    uint32_t answered_iid;        // the iid that request named
} AcInscriptionTransport;

// ----------------------------------------------------------------------------
// The local player's move-to (v151, #3449; re/offsets/move-to.md). A use, a pick-up or a melee
// approach makes the server send a MoveToObject, and the client's MoveToManager walks the
// player there in a straight line. Retail counts the frames that make no progress
// (fail_progress_count) but never acts on them, and the server's move has no fail distance,
// so a move-to blocked by a wall or a closed door runs in place until a key press. The
// bridge cancels one that has made no progress for AC_PLAYER_MOVE_TO_STALL_MS while the
// player stood in place (a chase of a target that keeps pace is never cancelled) through
// the client's own CPhysicsObj::cancel_moveto (what a movement key does; the server has
// given up by then), and publishes the move-to in flight and how the last one ended, so a
// reader can tell "walked there" from "blocked" instead of guessing from the animation.
// The client keeps no per-move key: a new move-to toward the same object (a second use)
// continues the record of the one in flight rather than ending it as REPLACED.
#define AC_PLAYER_MOVE_TO_SCHEMA 1u
#define AC_PLAYER_MOVE_TO_STALL_MS 3000u

enum AcPlayerMoveToFlags {
    AC_PLAYER_MOVE_TO_NONE   = 0,
    AC_PLAYER_MOVE_TO_VALID  = 1u << 0,  // the bridge read the player's MoveToManager this frame
    AC_PLAYER_MOVE_TO_ACTIVE = 1u << 1,  // a move-to is in flight (movement_type != 0)
};

// Why the last move-to ended. The client keeps no reason, so ENDED covers arriving and
// anything else that stopped it (a movement key, another command, a teleport).
enum AcPlayerMoveToEnd {
    AC_PLAYER_MOVE_TO_END_NONE     = 0,
    AC_PLAYER_MOVE_TO_END_ENDED    = 1,  // the client ended it
    AC_PLAYER_MOVE_TO_END_BLOCKED  = 2,  // the bridge cancelled it: no progress for the stall time
    AC_PLAYER_MOVE_TO_END_REPLACED = 3,  // a move-to toward another target took over
};

typedef struct AcPlayerMoveTo {
    uint32_t seq;                 // seqlock
    uint32_t schema;              // AC_PLAYER_MOVE_TO_SCHEMA
    uint32_t flags;               // AcPlayerMoveToFlags
    uint32_t bridge_epoch;
    uint32_t movement_type;       // retail MovementTypes of the move-to in flight (6 MoveToObject, 7 MoveToPosition, ...)
    uint32_t object_id;           // the object it seeks (0 for a position)
    uint32_t stalled_ms;          // time since it last made progress (Timer::cur_time)
    uint32_t fail_progress_count; // the client's own count of frames without progress
    uint32_t end_generation;      // bumps each time a move-to ends; 0 = none yet
    uint32_t end_reason;          // AcPlayerMoveToEnd of the last one that ended
    uint32_t end_object_id;       // the object it sought
    uint32_t end_movement_type;   // its movement type
    uint32_t still_ms;            // time the player has stood within half a metre during the move-to in flight
    uint32_t _reserved[3];        // -> 64 bytes
} AcPlayerMoveTo;

typedef struct AcBridgeShared {
    AcBridgeControl control;
    AcBridgeFrame   buffers[2];
    AcInput         input;      // reader (UE) -> client
    AcDebugControl  debug;      // reader (UE) -> client (v13; appended so all prior
                                // offsets are byte-identical to v12)
    AcOverlay       overlay;    // client -> reader (UE) captured 2D overlay (v15; appended
                                // so all prior offsets are byte-identical to v14)
    AcMarkers       markers;    // client -> reader (UE) D3DService world markers (v17; appended
                                // so all prior offsets are byte-identical to v16)
    AcScriptEvents  script_events; // client -> reader (UE) play_script events (v20; appended
                                   // so all prior offsets are byte-identical to v19)
    AcInventory     inventory;     // client -> reader player inventory (v22; appended so
                                   // all prior offsets are byte-identical to v21)
    AcVitals        vitals;        // client -> reader player vitals (v23; appended so
                                   // all prior offsets are byte-identical to v22)
    AcTeleport      teleport;      // client -> reader teleport/load-handshake state (v27;
                                   // appended so all prior offsets are byte-identical to v26)
    AcSelection     selection;     // client -> reader current target selection (v28, ADR 0013;
                                   // appended so all prior offsets are byte-identical to v27;
                                   // the v97 selection_indicator tail carries its world markers)
    AcUiEvents      ui_events;     // client -> reader semantic UI events (v28; structured appraisal
                                   // payload expanded in v29, ADR 0013)
    AcActionBar     action_bar;    // client -> reader mutually exclusive action bar (v33, ADR 0013 A1;
                                   // appended so every v32 offset remains byte-identical)
    AcInventoryExtension inventory_extension; // v41, ADR 0017 P0; every v40 offset unchanged
    AcCharacterExtension character_extension; // introduced v47; follows the v48 inventory extension
    AcPreWorldExtension preworld_extension; // v49, ADR 0020 P1; every v48 offset unchanged
    AcItemShortcutExtension item_shortcut_extension; // v52, ADR 0017 P8; every v51 offset unchanged
    AcLegacyView legacy_view; // v55, ADR 0022 P1; small control/descriptor only
    AcPlayerOptionExtension player_option_extension; // v56, ADR 0021 P4; every v55 offset unchanged
    AcLegacyInput legacy_input; // v57, ADR 0022 P2; ordered event/result rings
    AcCursorState cursor_state; // v59, ADR 0023 P1; completed final-application commit
    AcUseSeqStatus use_seq_status; // v60, ADR 0017 P9b1; bridge echo for AcInput::use_seq
    AcSoundEvents  sound_events;   // v61, ADR 0025 P2; client -> reader sound-event ring
    AcAudioRequest audio_request;  // v61, ADR 0025 P2; reader (UE) -> bridge mode request
    AcAudioControl audio_control;  // v61, ADR 0025 P2; bridge -> reader (UE) audio readiness
    AcMapPlayerSnapshot map_player; // v63, ADR 0026 P3; retail map marker/coordinate truth
    AcSocialExtension social_extension; // v65, ADR 0034 P0; Fellowship snapshot/actions
    AcMagicExtension magic_extension; // v69, ADR 0035 P0; learned spells + active effects
    AcJournalExtension journal_extension; // v70, ADR 0037 P1; retained Contracts rows
    AcTitleExtension title_extension; // v71, ADR 0036; current/earned title ids + selection
    AcContractActionExtension contract_action_extension; // v72, ADR 0037; Abandon mailbox
    AcHousingExtension housing_extension; // v73/v74, ADR 0038; owned summary + contextual actions
    AcLinkStatusSnapshot link_status; // v80, ADR 0039; client-owned connection/loss/latency
    AcCraftingSessionSnapshot crafting_session; // v81, ADR 0040; passive UST session
    AcCraftingOperationTransport crafting_operation; // v83, ADR 0040; salvage mutation/result
    AcCraftingConfirmationTransport crafting_confirmation; // v84, ADR 0040; use-on prompts
    AcParticleEvents particle_events; // v85: actual executed create/stop/destroy/retirement operations
    AcActionExtension action_extension; // v90, ADR 0043; MCP-owned in-world action mailbox (appended
                                        // so every v89 offset remains byte-identical)
    AcAnimationPartFrame animation_parts[2]; // v91; every v90 offset remains byte-identical
    AcTranslucencyFrame translucency[2];     // v93; every v92 offset remains byte-identical
    AcAttachmentFrame attachments[2];        // v95 append; v96 AcObject expansion moves preceding channels
    AcSelectionIndicator selection_indicator; // v97 append; every v96 offset remains byte-identical
    AcAppraisalRequest appraisal_request;     // v98 append (ADR 0046 P3-14b); reader (UE) -> bridge
    AcAppraisalAck     appraisal_ack;         // v98 append; bridge -> reader
    AcCharacterBuffSplit character_buff_split; // v107 append (#1926); bridge -> reader
    AcSpellFavoriteRequest spell_favorite_request; // v112 append (#2191); reader (UE) -> bridge
    AcSpellFavoriteAck     spell_favorite_ack;     // v112 append; bridge -> reader
    AcWorldNameRequest     world_name_request;     // v115 append (#2199); reader (UE) -> bridge
    AcWorldNameAck         world_name_ack;         // v115 append; bridge -> reader
    AcItemExamineTail item_examine; // v117; paired with inventory_extension.details under its seqlock
    AcNameplateFrame nameplates[2]; // v128 append (#2340); paired to buffers[i] like attachments
    AcScriptTypeEvents script_type_events; // v134 append (#2345 S2); client -> reader ring
    AcItemCooldowns item_cooldowns; // v135 append (#2679); client -> reader active item cooldowns
    AcClientDisplayRequest client_display; // v136 append (#2836); reader (UE) -> bridge
    AcServerDialogTransport server_dialogs; // v138 append (#2902); popups + yes/no questions
    AcBarberExtension barber; // v139 append (#2903); retail's barber page, driven by UE
    AcRetailCameraOverride retail_camera; // v142 append (#2892 P3); reader (UE) -> bridge + status
    AcTradeExtension trade; // v144 append (#3019); the secure trade session, driven by UE
    AcSpellEndowmentExtension spell_endowment; // v146 append (#3209); a wielded caster's spell on the spell bar
    AcMiniGameExtension minigame; // v147 append (#3225); retail's chess board, driven by UE
    AcPlayerMoveTo player_move_to; // v151 append (#3449); the player's move-to and how the last one ended
    AcWorldNameArt world_name_art; // v152 append (#3490); the world-name answer's icon
    AcRetailActionTransport retail_actions; // v154 append (#3698); reader (UE) -> bridge retail input actions
    AcItemUseTail item_use; // v157 append (#3832); paired with inventory_extension.details under its seqlock
    AcBookExtension book; // v159 append (#3987); retail's book window, read in UE
    AcBookText book_text; // v160 append (#3987); reader (UE) -> bridge, a SET_PAGE_TEXT request's text
    AcItemInscriptionTail item_inscription; // v161 append (#4010); paired with inventory_extension.details under its seqlock
    AcInscriptionTransport inscription;     // v161 append (#4010); UE's inscription for an item, and the answer
    AcItemLinesTail item_lines;             // v164 append (#4641); paired with inventory_extension.details under its seqlock
    AcOriginalViewSky original_view_sky[2]; // v172 append; protected by the matching world frame seqlock
    AcOriginalViewEntityFrame original_view_entities[2]; // v174 append; same seqlock
    AcOriginalViewSkyParticleFrame original_view_sky_particles[2]; // v179 append; same seqlock
    AcOriginalViewActorRoomFrame original_view_actor_rooms[2]; // v180 append; same seqlock
    volatile uint32_t original_view_landscape_radius; // v181 append; one live client preference, 0 unavailable
    AcRetailUiExtension retail_ui; // v182 append (#5387); the layout under its own seqlock, the window request
    AcSelectionUse selection_use; // v183 append (#5453); paired with selection under its seqlock
    AcSpellbookExtension spellbook; // v185 append (#5535); live settings and one sequenced request
    AcSelectionMana selection_mana; // v186 append (#5403); paired with selection under its seqlock
    AcRetailChatHistory retail_chat_history; // v190 append (#5362); login-scoped display state
    AcRetailChatFilters retail_chat_filters; // v192 append (#5362); paired with retail_ui.layout
    AcRetailSpellFormulaSeed retail_spell_formula_seed; // v193 append (#5698); paired with retail_ui.layout
    AcRetailUiWindowDisplay retail_ui_display; // v195 append (#5387); paired with retail_ui.layout
} AcBridgeShared;

// Compile-time guarantees that the layout is what we think it is. If any of
// these fire, the contract changed and every consumer must be rechecked.
// MSVC keeps __cplusplus at 199711L unless /Zc:__cplusplus is passed (UE passes
// it; the bridge projects and the CI `cl /std:c++17` contract job do NOT), so
// also accept _MSVC_LANG -- otherwise this whole block silently compiles OUT on
// exactly the builds the contract test exists to protect (found when a stale
// assert built clean on x86 but failed in the UE build).
#if defined(__cplusplus) && (__cplusplus >= 201103L || (defined(_MSVC_LANG) && _MSVC_LANG >= 201103L))
static_assert(sizeof(AcVec3) == 12,        "AcVec3 must be 12 bytes");
static_assert(sizeof(AcQuat) == 16,        "AcQuat must be 16 bytes");
static_assert(sizeof(AcObject) == 128,     "AcObject must be 128 bytes");
static_assert(offsetof(AcObject, playback_anim_id) == 88, "AcObject playback_anim_id offset mismatch");
static_assert(offsetof(AcObject, playback_frame) == 92, "AcObject playback_frame offset mismatch");
static_assert(offsetof(AcObject, playback_framerate) == 96, "AcObject playback_framerate offset mismatch");
static_assert(offsetof(AcObject, playback_low_frame) == 100, "AcObject playback_low_frame offset mismatch");
static_assert(offsetof(AcObject, playback_high_frame) == 104, "AcObject playback_high_frame offset mismatch");
static_assert(offsetof(AcObject, playback_seq) == 108, "AcObject playback_seq offset mismatch");
static_assert(offsetof(AcObject, playback_flags) == 112, "AcObject playback_flags offset mismatch");
static_assert(offsetof(AcObject, item_material_type) == 116, "AcObject item_material_type offset mismatch");
static_assert(offsetof(AcObject, material_flags) == 120, "AcObject material_flags offset mismatch");
static_assert(sizeof(AcTextureOverride) == 12, "AcTextureOverride must be 12 bytes");
static_assert(sizeof(AcPartSwap) == 24,    "AcPartSwap must be 24 bytes");
static_assert(sizeof(AcPalShift) == 12,    "AcPalShift must be 12 bytes");
static_assert(sizeof(AcPalette) == 8 + 4 * AC_PALETTE_MAX_COLORS, "AcPalette size mismatch");
static_assert(sizeof(AcCamera) == 40,      "AcCamera must be 40 bytes");
static_assert(sizeof(AcLighting) == 48,    "AcLighting must be 48 bytes");
static_assert(sizeof(AcFrameHeader) == 128, "AcFrameHeader must be 128 bytes");
static_assert(sizeof(AcBridgeControl) == 32, "AcBridgeControl must be 32 bytes");
static_assert(sizeof(AcParticlePose) == 76, "AcParticlePose must be 76 bytes");
static_assert(offsetof(AcParticlePose, origin) == 16 &&
              offsetof(AcParticlePose, rotation) == 28 &&
              offsetof(AcParticlePose, scale) == 44 &&
              offsetof(AcParticlePose, part_origin) == 48 &&
              offsetof(AcParticlePose, part_rotation) == 60,
              "AcParticlePose field offsets mismatch");
static_assert(sizeof(AcParticleRenderPolicy) == 20,
              "AcParticleRenderPolicy must be 20 bytes");
static_assert(sizeof(AcParticleEmitterState) == 184,
              "AcParticleEmitterState must be 184 bytes");
static_assert(offsetof(AcParticleEmitterState, creation_time) == 40 &&
              offsetof(AcParticleEmitterState, last_update_time) == 48 &&
              offsetof(AcParticleEmitterState, last_emit_time) == 56 &&
              offsetof(AcParticleEmitterState, last_emit_origin) == 64 &&
              offsetof(AcParticleEmitterState, hook_rotation) == 80 &&
              offsetof(AcParticleEmitterState, hook_origin) == 96 &&
              offsetof(AcParticleEmitterState, pose) == 108,
              "AcParticleEmitterState field offsets mismatch");
static_assert(sizeof(AcParticleOwnerState) == 20,
              "AcParticleOwnerState must be 20 bytes");
static_assert(sizeof(AcParticleFrame) == 72 + 20 * AC_BRIDGE_MAX_OBJECTS
              + 184 * AC_BRIDGE_MAX_PARTICLE_EMITTERS,
              "AcParticleFrame bounded array size mismatch");
static_assert(sizeof(AcParticleFrame) == 540744,
              "AcParticleFrame must be 540,744 bytes");
static_assert(offsetof(AcParticleFrame, timer_time) == 16 &&
              offsetof(AcParticleFrame, physics_time) == 24 &&
              offsetof(AcParticleFrame, render_policy) == 32 &&
              offsetof(AcParticleFrame, dropped) == 52 &&
              offsetof(AcParticleFrame, faults) == 56 &&
              offsetof(AcParticleFrame, registry_overflow) == 60 &&
              offsetof(AcParticleFrame, thread_mismatch) == 64 &&
              offsetof(AcParticleFrame, owners) == 72 &&
              offsetof(AcParticleFrame, emitters) == 163912,
              "AcParticleFrame field offsets mismatch");
static_assert(offsetof(AcBridgeFrame, particles) == 3522768,
              "particle census must follow weather inside each world frame");
static_assert(sizeof(AcParticleVisualState) == 72 &&
              offsetof(AcParticleVisualState, origin) == 16 &&
              offsetof(AcParticleVisualState, rotation) == 28 &&
              offsetof(AcParticleVisualState, scale) == 44 &&
              offsetof(AcParticleVisualState, material_alpha) == 56 &&
              offsetof(AcParticleVisualState, root_sort_center) == 60,
              "AcParticleVisualState layout mismatch");
static_assert(sizeof(AcParticleVisualRange) == 28 &&
              offsetof(AcParticleVisualRange, child_origin) == 16,
              "AcParticleVisualRange layout mismatch");
static_assert(sizeof(AcParticleVisualFrame) == 2416664 &&
              offsetof(AcParticleVisualFrame, ranges) == 24 &&
              offsetof(AcParticleVisualFrame, states) == 57368 &&
              offsetof(AcBridgeFrame, particle_visuals) == 4063512,
              "AcParticleVisualFrame layout mismatch");
static_assert(sizeof(AcParticleEvent) == 160, "AcParticleEvent must be 160 bytes");
static_assert(offsetof(AcParticleEvent, timer_time) == 40 &&
              offsetof(AcParticleEvent, physics_time) == 48 &&
              offsetof(AcParticleEvent, hook_rotation) == 56 &&
              offsetof(AcParticleEvent, hook_origin) == 72 &&
              offsetof(AcParticleEvent, pose) == 84,
              "AcParticleEvent field offsets mismatch");
static_assert(sizeof(AcParticleEvents) == 32 + 160 * AC_BRIDGE_MAX_PARTICLE_EVENTS,
              "AcParticleEvents bounded ring size mismatch");
static_assert(sizeof(AcParticleEvents) == 81952 &&
              offsetof(AcParticleEvents, events) == 32,
              "AcParticleEvents layout mismatch");
static_assert(sizeof(AcParticleCellState) == 8 && sizeof(AcParticleCellFrame) == 65552 &&
              offsetof(AcParticleCellFrame, cells) == 16 &&
              offsetof(AcBridgeFrame, particle_cells) == 6480176,
              "AcParticleCellFrame layout mismatch");
static_assert(offsetof(AcBridgeShared, particle_events) == 26302000,
              "particle events must follow crafting confirmation");
static_assert(offsetof(AcBridgeFrame, particles) % 8 == 0 &&
              offsetof(AcBridgeShared, particle_events) % 8 == 0,
              "particle channels must be 8-byte aligned");
static_assert(sizeof(AcInput) == 2152,     "AcInput must be 2152 bytes (v110)");
static_assert(sizeof(((AcInput*)0)->chat_command) == AC_CHAT_COMMAND_MAX,
              "the typed chat command is AC_CHAT_COMMAND_MAX bytes");
static_assert(offsetof(AcInput, desired_attack_power) == 2136 &&
              offsetof(AcInput, desired_attack_power) % 8 == 0,
              "the attack-power pair must stay one aligned 64-bit word");
static_assert(offsetof(AcInput, spell_id) % 8 == 0, "cast request must be 8-byte aligned");
static_assert(offsetof(AcInput, cast_seq) == offsetof(AcInput, spell_id) + 4,
              "cast sequence must immediately follow its payload");
static_assert(offsetof(AcInput, selected_spell_id) % 8 == 0,
              "selection request must be 8-byte aligned");
static_assert(offsetof(AcInput, select_spell_seq) == offsetof(AcInput, selected_spell_id) + 4,
              "selection sequence must immediately follow its payload");
static_assert(offsetof(AcInput, favorite_cast_spell_id) % 8 == 0,
              "favorite-cast request must be 8-byte aligned");
static_assert(offsetof(AcInput, favorite_cast_seq) ==
              offsetof(AcInput, favorite_cast_spell_id) + 4,
              "favorite-cast sequence must immediately follow its payload");
static_assert(offsetof(AcInput, desired_attack_power) % 8 == 0,
              "attack-power request must be 8-byte aligned");
static_assert(offsetof(AcInput, desired_attack_power_seq) ==
              offsetof(AcInput, desired_attack_power) + 4,
              "attack-power sequence must immediately follow its payload");
static_assert(offsetof(AcInput, logoff_seq) % 4 == 0,
              "logoff sequence must be 4-byte aligned for the interlocked bump");
static_assert(offsetof(AcBridgeShared, input) % 8 == 0,
              "AcInput must remain 8-byte aligned in shared memory");
static_assert(sizeof(AcDebugControl) == 96, "AcDebugControl must be 96 bytes");
static_assert(sizeof(AcOverlay) == 32 + AC_OVERLAY_MAX_BYTES, "AcOverlay size mismatch");
static_assert(sizeof(AcLegacyViewControl) == 16, "AcLegacyViewControl size mismatch");
static_assert(sizeof(AcLegacyFrameDescriptor) == 64, "AcLegacyFrameDescriptor size mismatch");
static_assert(sizeof(AcLegacyView) == 80, "AcLegacyView size mismatch");
static_assert(sizeof(AcLegacyInputEvent) == 128, "AcLegacyInputEvent size mismatch");
static_assert(sizeof(AcLegacyInputResult) == 32, "AcLegacyInputResult size mismatch");
static_assert(sizeof(AcLegacyInput) == 10272, "AcLegacyInput size mismatch");
static_assert(sizeof(AcCursorState) == 64, "AcCursorState must be exactly 64 bytes");
// ADR 0024 cursor-conformance journal (a separate runner mapping; not in AcBridgeShared).
static_assert(sizeof(AcCursorCertEvent) == 192, "AcCursorCertEvent must be exactly 192 bytes");
static_assert(offsetof(AcCursorCertEvent, timestamp_ns) % 8 == 0,
              "AcCursorCertEvent 64-bit fields must stay 8-byte aligned");
static_assert(offsetof(AcCursorCertEvent, handle_id) % 8 == 0,
              "AcCursorCertEvent handle_id must stay 8-byte aligned");
static_assert(sizeof(AcCursorCertControl) == 64, "AcCursorCertControl must be exactly 64 bytes");
static_assert(sizeof(AcCursorCertRing) ==
              32 + AC_CURSOR_CERT_RING_CAPACITY * sizeof(AcCursorCertEvent),
              "AcCursorCertRing size mismatch");
static_assert(sizeof(AcCursorCertCostStats) == 72, "AcCursorCertCostStats must be exactly 72 bytes");
static_assert(offsetof(AcCursorCertCostStats, frames) % 8 == 0,
              "AcCursorCertCostStats 64-bit accumulators must stay 8-byte aligned");
static_assert(sizeof(AcCursorCertJournal) ==
              sizeof(AcCursorCertControl) +
              AC_CURSOR_CERT_PRODUCER_COUNT * sizeof(AcCursorCertRing) +
              AC_CURSOR_CERT_PRODUCER_COUNT * sizeof(AcCursorCertCostStats),
              "AcCursorCertJournal size mismatch");
static_assert(sizeof(AcLegacyFrameControl) == 32, "AcLegacyFrameControl size mismatch");
static_assert(sizeof(AcLegacyFrameSlot) == 32 + AC_LEGACY_FRAME_MAX_BYTES,
              "AcLegacyFrameSlot size mismatch");
static_assert(sizeof(AcLegacyFrameShared) == 32 + AC_LEGACY_FRAME_SLOT_COUNT *
              (32 + AC_LEGACY_FRAME_MAX_BYTES), "AcLegacyFrameShared size mismatch");
static_assert(sizeof(AcMarker) == 152, "AcMarker must be 152 bytes");
static_assert(sizeof(AcMarkers) == 16 + 152 * AC_BRIDGE_MAX_MARKERS, "AcMarkers size mismatch");
static_assert(sizeof(AcScriptEvent) == 8, "AcScriptEvent must be 8 bytes");
static_assert(sizeof(AcScriptEvents) == 16 + 8 * AC_BRIDGE_MAX_SCRIPT_EVENTS,
              "AcScriptEvents size mismatch");
static_assert(sizeof(AcInventoryItem) == 16, "AcInventoryItem must be 16 bytes");
static_assert(sizeof(AcInventory) == 16 + 16 * AC_BRIDGE_MAX_INVENTORY,
              "AcInventory size mismatch");
static_assert(sizeof(AcVitalPair) == 8, "AcVitalPair must be 8 bytes");
static_assert(sizeof(AcVitals) == 16 + 3 * 8, "AcVitals must be 40 bytes");
static_assert(sizeof(AcTeleport) == 32, "AcTeleport must be 32 bytes");
static_assert(sizeof(AcSelection) == 80, "AcSelection must be 80 bytes");
static_assert(sizeof(AcUiCombat) == 2112, "AcUiCombat must be 2112 bytes");
static_assert(offsetof(AcUiCombat, attack_conditions) == 20,
              "the v110 attack conditions reuse the v109 reserved word");
static_assert(AC_UI_ARMOR_MOD_COUNT == 8, "AcUiAppraisal must carry eight armor modifiers");
static_assert(sizeof(AcUiAppraisal) == 2100, "AcUiAppraisal must be 2100 bytes");
static_assert(offsetof(AcUiAppraisal, creature_level) == 208, "v145 level must follow the v121 attributes");
static_assert(offsetof(AcUiAppraisal, examine_count) == 212 && offsetof(AcUiAppraisal, examine_text) == 220,
              "v156 examine text must follow the level");
static_assert(sizeof(AcUiAppraisal) <= 2112, "AcUiAppraisal must fit the UI-event union");
static_assert(offsetof(AcUiAppraisal, creature_strength) == 184, "v121 attributes must follow the original appraisal");
static_assert(sizeof(AcUiChat) == 2104, "AcUiChat must be 2104 bytes");
static_assert(sizeof(AcUiSystemText) == 2104, "AcUiSystemText must be 2104 bytes (v118)");
static_assert(offsetof(AcUiSystemText, chat_type) == 0 && offsetof(AcUiSystemText, text) == 8,
              "v105 AcUiSystemText layout");
static_assert(offsetof(AcUiSystemText, speaker_iid) == 2056 && offsetof(AcUiSystemText, speaker_offset) == 2060 &&
              offsetof(AcUiSystemText, speaker_length) == 2062 && offsetof(AcUiSystemText, speaker_name) == 2064,
              "v118 AcUiSystemText speaker layout");
static_assert(sizeof(AcUiSystemText) <= 2112, "AcUiSystemText must stay inside the AcUiEvent union");
static_assert(AC_UI_SYSTEM_TEXT_SPEAKER == 2u, "v118 speaker flag bit");
static_assert(sizeof(AcUiVitalChange) == 48, "AcUiVitalChange must be 48 bytes (v126)");
static_assert(offsetof(AcUiVitalChange, vital) == 0 && offsetof(AcUiVitalChange, amount) == 4 &&
              offsetof(AcUiVitalChange, name) == 8, "v126 AcUiVitalChange layout");
static_assert(sizeof(AcUiVitalChange) <= 2112, "AcUiVitalChange must stay inside the AcUiEvent union");
static_assert(AC_UI_EVENT_VITAL_CHANGE == 5, "v126 vital-change event type");
static_assert(AC_UI_COMBAT_STAMINA == 16u && AC_UI_COMBAT_MANA == 32u, "v126 drained-vital combat flag bits");
static_assert(offsetof(AcUiEvent, u) == 8, "AcUiEvent payload offset");
static_assert(sizeof(AcUiEvent) == 2120, "AcUiEvent must be 2120 bytes");
static_assert(sizeof(AcUiEvents) == 16 + 2120 * AC_BRIDGE_MAX_UI_EVENTS,
              "AcUiEvents size mismatch");
static_assert(sizeof(AcRadarContact) == 108, "AcRadarContact must be 108 bytes");
static_assert(sizeof(AcRadarFrame) == 32 + 108 * AC_BRIDGE_MAX_RADAR_CONTACTS,
              "AcRadarFrame size mismatch");
static_assert(sizeof(AcWeather) == 48, "AcWeather must be 48 bytes");
static_assert(sizeof(AcCelestialBody) == 16, "AcCelestialBody must be 16 bytes");
static_assert(sizeof(AcSky) == 16 + 16 * AC_BRIDGE_MAX_CELESTIAL_BODIES,
              "AcSky size mismatch");
static_assert(sizeof(AcOriginalViewSky) == 24, "Original View sky frame size mismatch");
static_assert(sizeof(AcOriginalViewSkyParticle) == 88, "Original View sky particle size mismatch");
static_assert(sizeof(AcOriginalViewSkyParticleFrame) == 16 + 88 * AC_ORIGINAL_VIEW_MAX_SKY_PARTICLES,
              "Original View sky particle frame size mismatch");
static_assert(offsetof(AcBridgeShared, original_view_sky_particles) ==
              offsetof(AcBridgeShared, original_view_entities) + 2 * sizeof(AcOriginalViewEntityFrame),
              "Original View sky particles must append after the previous shared layout");
static_assert(sizeof(AcOriginalViewActorRoom) == 8, "Original View actor room size mismatch");
static_assert(sizeof(AcOriginalViewActorRoomFrame) == 8 + 8 * AC_ORIGINAL_VIEW_MAX_ACTOR_ROOMS,
              "Original View actor room frame size mismatch");
static_assert(offsetof(AcBridgeShared, original_view_actor_rooms) ==
              offsetof(AcBridgeShared, original_view_sky_particles) + 2 * sizeof(AcOriginalViewSkyParticleFrame),
              "Original View actor rooms must append after the previous shared layout");
static_assert(offsetof(AcBridgeShared, original_view_landscape_radius) ==
              offsetof(AcBridgeShared, original_view_actor_rooms) + 2 * sizeof(AcOriginalViewActorRoomFrame),
              "Original View landscape radius must append after the previous shared layout");
static_assert(sizeof(AcRetailUiWindowOptions) == 32, "retail UI window options size mismatch");
static_assert(sizeof(AcRetailUiLayout) == 16 + 2 * AC_RETAIL_UI_WORLD_NAME_MAX + 32 * AC_RETAIL_UI_WINDOW_COUNT,
              "retail UI layout size mismatch");
static_assert(sizeof(AcRetailUiWindowRequest) == 32, "retail UI window request size mismatch");
static_assert(sizeof(AcRetailUiExtension) == sizeof(AcRetailUiLayout) + sizeof(AcRetailUiWindowRequest),
              "retail UI extension size mismatch");
static_assert(offsetof(AcBridgeShared, retail_ui) ==
              offsetof(AcBridgeShared, original_view_landscape_radius) + sizeof(uint32_t),
              "retail UI must append after the previous shared layout");
static_assert(sizeof(AcSelectionUse) == 16 && offsetof(AcSelectionUse, combat_use) == 12,
               "selection use metadata layout mismatch");
static_assert(offsetof(AcBridgeShared, selection_use) ==
               offsetof(AcBridgeShared, retail_ui) + sizeof(AcRetailUiExtension),
               "selection use metadata must append after the retail UI extension");
static_assert(sizeof(AcSelectionMana) == 16 && offsetof(AcSelectionMana, mana_fraction) == 8,
               "selection mana layout mismatch");
static_assert(offsetof(AcBridgeShared, selection_mana) ==
               offsetof(AcBridgeShared, spellbook) + sizeof(AcSpellbookExtension),
               "selection mana must append after the spellbook extension");
static_assert(sizeof(AcRetailChatGlyph) == 8 && offsetof(AcRetailChatGlyph, argb) == 4,
              "retail chat glyph layout mismatch");
static_assert(offsetof(AcRetailChatSnapshot, windows) == 24 &&
              sizeof(AcRetailChatWindowHistory) == 4 + 8 * AC_RETAIL_CHAT_MAX_GLYPHS &&
              sizeof(AcRetailChatHistory) == 400048,
              "retail chat history layout mismatch");
static_assert(sizeof(AcRetailChatFilters) == 56 && offsetof(AcRetailChatFilters, masks) == 16,
              "retail chat filter layout mismatch");
static_assert(sizeof(AcOriginalViewEntityPart) == 76, "Original View entity part size mismatch");
static_assert(sizeof(AcOriginalViewEntityTexture) == 8, "Original View entity texture size mismatch");
static_assert(sizeof(AcOriginalViewDoorRoom) == 8, "Original View door room size mismatch");
static_assert(sizeof(AcOriginalViewEntityFog) == 16, "Original View entity fog size mismatch");
static_assert(sizeof(AcOriginalViewEntityFrame) == 24 + 76 * AC_ORIGINAL_VIEW_MAX_ENTITY_PARTS
    + 8 * AC_ORIGINAL_VIEW_MAX_ENTITY_TEXTURES + 8 + 8 * AC_ORIGINAL_VIEW_MAX_DOOR_ROOMS + 16,
    "Original View entity frame size mismatch");
static_assert(offsetof(AcBridgeShared, original_view_entities) ==
              offsetof(AcBridgeShared, original_view_sky) + 2 * sizeof(AcOriginalViewSky),
              "Original View entities must append after the previous shared layout");
static_assert(offsetof(AcBridgeShared, original_view_sky) ==
              offsetof(AcBridgeShared, item_lines) + sizeof(AcItemLinesTail),
              "Original View sky must append after the previous shared layout");
static_assert(sizeof(AcCombatBar) == 32, "AcCombatBar must be 32 bytes");
static_assert(sizeof(AcActionBarTab) == 16, "AcActionBarTab must be 16 bytes");
static_assert(sizeof(AcActionBarSpell) == 312, "AcActionBarSpell must be 312 bytes");
static_assert(sizeof(AcActionBar) == 64 + 16 * AC_ACTION_BAR_TAB_COUNT
              + 312 * AC_ACTION_BAR_MAX_SPELLS, "AcActionBar size mismatch");
static_assert(sizeof(AcInventoryNode) == 192, "AcInventoryNode must be 192 bytes");
static_assert(offsetof(AcInventoryNode, slot_kind) == 108
              && offsetof(AcInventoryNode, structure) == 112
              && offsetof(AcInventoryNode, max_structure) == 116
              && offsetof(AcInventoryNode, cooldown_id) == 120
              && offsetof(AcInventoryNode, clothing_priority) == 124
              && offsetof(AcInventoryNode, name) == 128,
              "v104 structure/max_structure and v135 cooldown_id take the first three reserved node words");
static_assert(sizeof(AcInventorySnapshotHeader) == 128,
              "AcInventorySnapshotHeader must be 128 bytes");
static_assert(offsetof(AcInventorySnapshotHeader, root_iid) == 88
              && offsetof(AcInventorySnapshotHeader, heritage_group) == 92
              && offsetof(AcInventorySnapshotHeader, aetheria_bitfield) == 96
              && offsetof(AcInventorySnapshotHeader, gender) == 100
              && offsetof(AcInventorySnapshotHeader, player_killer_status) == 104
              && offsetof(AcInventorySnapshotHeader, _reserved) == 108,
              "v102 heritage/aetheria and v199 gender/PK status take the first four reserved header words");
static_assert(sizeof(AcInventorySnapshot) == 128 + 192 * AC_INVENTORY_MAX_NODES,
              "AcInventorySnapshot size mismatch");
static_assert(sizeof(AcExternalContainerSnapshotHeader) == 192,
              "AcExternalContainerSnapshotHeader must be 192 bytes");
static_assert(sizeof(AcExternalContainerSnapshot) == 192 + 192 * AC_EXTERNAL_MAX_NODES,
              "AcExternalContainerSnapshot size mismatch");
static_assert(sizeof(AcVendorItem) == 132, "AcVendorItem must be 132 bytes");
static_assert(sizeof(AcVendorSnapshotHeader) == 256,
              "AcVendorSnapshotHeader must be 256 bytes");
static_assert(sizeof(AcVendorSnapshot) == 256 + 132 * AC_VENDOR_MAX_ITEMS,
              "AcVendorSnapshot size mismatch");
static_assert(sizeof(AcItemDetailRecord) == 1024, "AcItemDetailRecord must be 1024 bytes");
static_assert(sizeof(AcItemDetailSnapshot) == 64 + 1024 * AC_ITEM_DETAIL_MAX,
              "AcItemDetailSnapshot size mismatch");
// The v60 restructure is size-neutral, so the two assertions above cannot detect it.
// Pin the interior instead: without these, moving a member or resizing the slot map
// stays a same-size edit that every existing check waves through.
static_assert(AC_ITEM_DETAIL_VALUE_COUNT == 20, "values[] slot map is fixed at 20 entries");
static_assert(AC_ITEM_DETAIL_MAX_SPELLS == 64, "spell capacity is fixed at 64 entries");
static_assert(offsetof(AcItemDetailRecord, value_present_mask) == 48,
              "value_present_mask must precede the slot map");
static_assert(offsetof(AcItemDetailRecord, values) == 64, "values[] must start at 64");
static_assert(offsetof(AcItemDetailRecord, text) == 144, "text must follow the slot map");
static_assert(offsetof(AcItemDetailRecord, spells) == 656, "spells[] must follow text");
static_assert(offsetof(AcItemDetailRecord, enchant_state) == 912,
              "enchant_state must follow spells[]");
static_assert(offsetof(AcItemDetailRecord, armor_enchant_bits) == 916, "armor_enchant_bits");
static_assert(offsetof(AcItemDetailRecord, weapon_enchant_bits) == 920, "weapon_enchant_bits");
static_assert(offsetof(AcItemDetailRecord, resist_enchant_bits) == 924, "resist_enchant_bits");
// v107 (#1915): the former _reserved[24], field by field.
static_assert(offsetof(AcItemDetailRecord, extra_present_mask) == 928, "extra_present_mask");
static_assert(offsetof(AcItemDetailRecord, item_flags) == 932, "item_flags");
static_assert(offsetof(AcItemDetailRecord, rare_id) == 936, "rare_id");
static_assert(offsetof(AcItemDetailRecord, imbued_effects) == 940, "imbued_effects");
static_assert(sizeof(AcItemDetailWieldRequirement) == 8, "AcItemDetailWieldRequirement is 8 bytes");
static_assert(offsetof(AcItemDetailRecord, wield_requirements) == 944, "wield_requirements");
static_assert(offsetof(AcItemDetailRecord, missile_defense) == 968, "missile_defense");
static_assert(offsetof(AcItemDetailRecord, magic_defense) == 972, "magic_defense");
static_assert(offsetof(AcItemDetailRecord, mana_conversion) == 976, "mana_conversion");
static_assert(offsetof(AcItemDetailRecord, elemental_damage) == 980, "elemental_damage");
static_assert(offsetof(AcItemDetailRecord, rating_present_mask) == 984, "rating_present_mask");
static_assert(offsetof(AcItemDetailRecord, ratings) == 986, "ratings");
static_assert(offsetof(AcItemDetailRecord, item_level) == 1014, "item_level");
static_assert(offsetof(AcItemDetailRecord, item_max_level) == 1016, "item_max_level");
static_assert(offsetof(AcItemDetailRecord, caster_damage_type) == 1018, "caster_damage_type");
static_assert(offsetof(AcItemDetailRecord, _reserved) == 1020, "the record keeps 4 spare bytes");
static_assert(sizeof(((AcItemDetailRecord*)0)->values) == 4 * AC_ITEM_DETAIL_VALUE_COUNT,
              "values[] must be int32 -- ACE PropertyInt is signed");
static_assert(sizeof(AcUseSeqStatus) == 32, "AcUseSeqStatus must be 32 bytes");
// ADR 0025 P2 audio (v61). frame_index forces 8-alignment, so the 20-byte
// AcSoundEvents header is padded to 24 and each event is 56 (52 + 4 tail pad).
static_assert(sizeof(AcSoundEvent) == 56, "AcSoundEvent must be 56 bytes");
// Per-field offsets pin the layout against accidental reordering (a bare
// offsetof(frame_index)==0 only proves the first field is first). frame_index is the
// only 8-byte member and sits 8-aligned at offset 0.
static_assert(offsetof(AcSoundEvent, frame_index)  ==  0, "AcSoundEvent.frame_index");
static_assert(offsetof(AcSoundEvent, object_id)    ==  8, "AcSoundEvent.object_id");
static_assert(offsetof(AcSoundEvent, sound_id)     == 12, "AcSoundEvent.sound_id");
static_assert(offsetof(AcSoundEvent, sound_type)   == 16, "AcSoundEvent.sound_type");
static_assert(offsetof(AcSoundEvent, volume)       == 20, "AcSoundEvent.volume");
static_assert(offsetof(AcSoundEvent, priority)     == 24, "AcSoundEvent.priority");
static_assert(offsetof(AcSoundEvent, ring_priority)== 28, "AcSoundEvent.ring_priority");
static_assert(offsetof(AcSoundEvent, ring_slot)    == 32, "AcSoundEvent.ring_slot");
static_assert(offsetof(AcSoundEvent, client_pan)   == 36, "AcSoundEvent.client_pan");
static_assert(offsetof(AcSoundEvent, client_gain)  == 40, "AcSoundEvent.client_gain");
static_assert(offsetof(AcSoundEvent, flags)        == 44, "AcSoundEvent.flags");
static_assert(offsetof(AcSoundEvent, correlation)  == 48, "AcSoundEvent.correlation");
static_assert(offsetof(AcSoundEvents, epoch) == 0 && offsetof(AcSoundEvents, seq) == 4 &&
              offsetof(AcSoundEvents, dropped) == 8 && offsetof(AcSoundEvents, backstop_count) == 12 &&
              offsetof(AcSoundEvents, nested_count) == 16, "AcSoundEvents header field offsets");
static_assert(offsetof(AcAudioRequest, write_seq) == 0 && offsetof(AcAudioRequest, mode_gen) == 4 &&
              offsetof(AcAudioRequest, desired_mode) == 8, "AcAudioRequest field offsets");
static_assert(offsetof(AcAudioControl, write_seq) == 0 && offsetof(AcAudioControl, epoch) == 4 &&
              offsetof(AcAudioControl, generation) == 8 && offsetof(AcAudioControl, acked_mode_gen) == 12 &&
              offsetof(AcAudioControl, acked_mode) == 16 && offsetof(AcAudioControl, flags) == 20 &&
              offsetof(AcAudioControl, fault_code) == 24 &&
              offsetof(AcAudioControl, suppress_cutover_seq) == 28, "AcAudioControl field offsets");
static_assert(offsetof(AcSoundEvents, events) == 24,
              "AcSoundEvents events[] must start at offset 24 (header padded to 24)");
static_assert(sizeof(AcSoundEvents) == 24 + 56 * AC_BRIDGE_MAX_SOUND_EVENTS,
              "AcSoundEvents size mismatch");
static_assert(sizeof(AcSoundEvents) == 14360, "AcSoundEvents must be 14,360 bytes");
static_assert(sizeof(AcAudioRequest) == 16, "AcAudioRequest must be 16 bytes");
static_assert(sizeof(AcAudioControl) == 32, "AcAudioControl must be 32 bytes");
static_assert(sizeof(AcVendorTransactionLine) == 16,
              "AcVendorTransactionLine must be 16 bytes");
static_assert(offsetof(AcInventoryOperationMailbox, vendor_lines) == 256,
              "AcInventoryOperationMailbox header must be 256 bytes");
static_assert(sizeof(AcInventoryOperationMailbox) == 65792,
              "AcInventoryOperationMailbox size mismatch");
static_assert(sizeof(AcInventoryOperationResult) == 256,
              "AcInventoryOperationResult must be 256 bytes");
static_assert(offsetof(AcInventoryOperationResult, native_error) == 80
              && offsetof(AcInventoryOperationResult, _reserved) == 84,
              "v104 native_error takes the first reserved result word");
static_assert(sizeof(AcInventoryOperationResults) == 64 + 256 * AC_INVENTORY_RESULT_MAX,
              "AcInventoryOperationResults size mismatch");
static_assert(offsetof(AcInventoryOperationMailbox, target_query_seq) == 116
              && offsetof(AcInventoryOperationMailbox, _reserved) == 128,
              "v106 target query takes the first three reserved mailbox words");
static_assert(offsetof(AcInventoryOperationResults, target_query_seq) == 28
              && offsetof(AcInventoryOperationResults, _reserved) == 44,
              "v106 target query answer takes the first four reserved results-header words");
static_assert(sizeof(AcInventoryExtensionHeader) == 64,
              "AcInventoryExtensionHeader must be 64 bytes");
static_assert(offsetof(AcInventoryExtension, inventory) == 64,
              "inventory extension inventory offset mismatch");
static_assert(offsetof(AcInventoryExtension, external) == 442560,
              "inventory extension external offset mismatch");
static_assert(offsetof(AcInventoryExtension, vendor) == 1229184,
              "inventory extension vendor offset mismatch");
static_assert(offsetof(AcInventoryExtension, details) == 1770112,
              "inventory extension detail offset mismatch");
static_assert(offsetof(AcInventoryExtension, mailbox) == 2032320,
              "inventory extension mailbox offset mismatch");
static_assert(offsetof(AcInventoryExtension, results) == 2098112,
              "inventory extension results offset mismatch");
static_assert(offsetof(AcInventoryExtension, inventory) % 8 == 0 &&
              offsetof(AcInventoryExtension, external) % 8 == 0 &&
              offsetof(AcInventoryExtension, vendor) % 8 == 0 &&
              offsetof(AcInventoryExtension, details) % 8 == 0 &&
              offsetof(AcInventoryExtension, mailbox) % 8 == 0 &&
              offsetof(AcInventoryExtension, results) % 8 == 0,
              "inventory extension channels must be 8-byte aligned");
static_assert(sizeof(AcInventoryExtension) == 2114560,
              "AcInventoryExtension must be exactly 2,114,560 bytes");
static_assert(offsetof(AcBridgeShared, inventory_extension) == 22056512,
              "inventory extension offset must match the v85 frame contract");
static_assert(sizeof(AcCharacterSnapshotHeader) == 96,
              "AcCharacterSnapshotHeader must be 96 bytes");
static_assert(sizeof(AcCharacterStatRecord) == 48,
              "AcCharacterStatRecord must be 48 bytes");
static_assert(sizeof(AcCharacterSkillRecord) == 56,
              "AcCharacterSkillRecord must be 56 bytes");
static_assert(sizeof(AcCharacterAugmentationRecord) == 12,
              "AcCharacterAugmentationRecord must be 12 bytes");
static_assert(sizeof(AcCharacterSnapshot) == 5648,
              "AcCharacterSnapshot must be exactly 5,648 bytes");
static_assert(sizeof(AcCharacterOperationMailbox) == 80,
              "AcCharacterOperationMailbox must be 80 bytes");
static_assert(sizeof(AcCharacterOperationResultControl) == 32,
              "AcCharacterOperationResultControl must be 32 bytes");
static_assert(sizeof(AcCharacterOperationResult) == 96,
              "AcCharacterOperationResult must be 96 bytes");
static_assert(offsetof(AcCharacterExtension, snapshot) == 0,
              "character snapshot offset mismatch");
static_assert(offsetof(AcCharacterExtension, mailbox) == 5648,
              "character mailbox offset mismatch");
static_assert(offsetof(AcCharacterExtension, result_control) == 5728,
              "character result control offset mismatch");
static_assert(offsetof(AcCharacterExtension, result) == 5760,
              "character result offset mismatch");
static_assert(offsetof(AcCharacterExtension, snapshot) % 8 == 0 &&
              offsetof(AcCharacterExtension, mailbox) % 8 == 0 &&
              offsetof(AcCharacterExtension, result_control) % 8 == 0 &&
              offsetof(AcCharacterExtension, result) % 8 == 0,
              "character extension channels must be 8-byte aligned");
static_assert(sizeof(AcCharacterExtension) == 5856,
              "AcCharacterExtension must be exactly 5,856 bytes");
static_assert(offsetof(AcBridgeShared, character_extension) == 24171072,
              "character extension offset must match the v85 frame contract");
static_assert(sizeof(AcPreWorldIdentity) == 160,
              "AcPreWorldIdentity must be 160 bytes");
static_assert(sizeof(AcPreWorldSnapshotHeader) == 96,
              "AcPreWorldSnapshotHeader must be 96 bytes");
static_assert(sizeof(AcPreWorldSnapshot) == 5216,
              "AcPreWorldSnapshot must be 5,216 bytes");
static_assert(sizeof(AcPreWorldOperationMailbox) == 64,
              "AcPreWorldOperationMailbox must be 64 bytes");
static_assert(sizeof(AcPreWorldOperationResultControl) == 32,
              "AcPreWorldOperationResultControl must be 32 bytes");
static_assert(sizeof(AcPreWorldOperationResult) == 64,
              "AcPreWorldOperationResult must be 64 bytes");
static_assert(sizeof(AcPreWorldCreationOption) == 112,
              "AcPreWorldCreationOption must be 112 bytes");
static_assert(sizeof(AcPreWorldCreationCatalogHeader) == 128,
              "AcPreWorldCreationCatalogHeader must be 128 bytes");
static_assert(sizeof(AcPreWorldCreationCatalog) == 458880,
              "AcPreWorldCreationCatalog must be 458,880 bytes");
static_assert(sizeof(AcPreWorldCreationProposal) == 748,
              "AcPreWorldCreationProposal must be 748 bytes");
static_assert(sizeof(AcPreWorldCreationStateHeader) == 128,
              "AcPreWorldCreationStateHeader must be 128 bytes");
static_assert(sizeof(AcPreWorldCreationState) == 74156,
              "AcPreWorldCreationState must be 74,156 bytes");
static_assert(sizeof(AcPreWorldCreationRequest) == 764,
              "AcPreWorldCreationRequest must be 764 bytes");
static_assert(sizeof(AcPreWorldCreationResultDetail) == 96,
              "AcPreWorldCreationResultDetail must be 96 bytes");
static_assert(sizeof(AcPreWorldCreationExtensionHeader) == 64,
              "AcPreWorldCreationExtensionHeader must be 64 bytes");
static_assert(sizeof(AcPreWorldCreationExtension) == 533960,
              "AcPreWorldCreationExtension must be 533,960 bytes");
static_assert(sizeof(AcPreWorldDeletionRequest) == 80,
              "AcPreWorldDeletionRequest must be 80 bytes");
static_assert(sizeof(AcPreWorldExtensionHeader) == 48,
              "AcPreWorldExtensionHeader must be 48 bytes");
static_assert(offsetof(AcPreWorldExtension, snapshot) == 48 &&
              offsetof(AcPreWorldExtension, mailbox) == 5264 &&
              offsetof(AcPreWorldExtension, result_control) == 5328 &&
              offsetof(AcPreWorldExtension, result) == 5360 &&
              offsetof(AcPreWorldExtension, creation) == 5424 &&
              offsetof(AcPreWorldExtension, deletion_request) == 539384,
              "pre-world extension channel offsets mismatch");
static_assert(sizeof(AcPreWorldExtension) == 539464,
              "AcPreWorldExtension must be 539,464 bytes");
static_assert(offsetof(AcBridgeShared, preworld_extension) == 24176928,
              "pre-world extension offset must match the v85 frame contract");
static_assert(sizeof(AcItemShortcutSlot) == 32,
              "AcItemShortcutSlot must be 32 bytes");
static_assert(sizeof(AcItemShortcutSnapshot) == 640,
              "AcItemShortcutSnapshot must be exactly 640 bytes");
static_assert(sizeof(AcItemShortcutMailbox) == 80,
              "AcItemShortcutMailbox must be exactly 80 bytes");
static_assert(sizeof(AcItemShortcutResultControl) == 32,
              "AcItemShortcutResultControl must be exactly 32 bytes");
static_assert(sizeof(AcItemShortcutResult) == 64,
              "AcItemShortcutResult must be exactly 64 bytes");
static_assert(offsetof(AcItemShortcutExtension, snapshot) == 0,
              "item shortcut snapshot offset mismatch");
static_assert(offsetof(AcItemShortcutExtension, mailbox) == 640,
              "item shortcut mailbox offset mismatch");
static_assert(offsetof(AcItemShortcutExtension, result_control) == 720,
              "item shortcut result control offset mismatch");
static_assert(offsetof(AcItemShortcutExtension, result) == 752,
              "item shortcut result offset mismatch");
static_assert(sizeof(AcItemShortcutExtension) == 816,
              "AcItemShortcutExtension must be exactly 816 bytes");
static_assert(offsetof(AcBridgeShared, item_shortcut_extension) == 24716392,
              "item shortcut extension offset must match the v55 frame contract");
static_assert(offsetof(AcBridgeShared, legacy_view) == 24717208,
              "legacy view offset must append after every v54 field");
static_assert(sizeof(AcPlayerOptionSnapshot) == 80,
              "AcPlayerOptionSnapshot must be exactly 80 bytes");
static_assert(sizeof(AcPlayerOptionMailbox) == 80,
              "AcPlayerOptionMailbox must be exactly 80 bytes");
static_assert(sizeof(AcPlayerOptionResultControl) == 32,
              "AcPlayerOptionResultControl must be exactly 32 bytes");
static_assert(sizeof(AcPlayerOptionResult) == 96,
              "AcPlayerOptionResult must be exactly 96 bytes");
static_assert(offsetof(AcPlayerOptionExtension, snapshot) == 0 &&
              offsetof(AcPlayerOptionExtension, mailbox) == 80 &&
              offsetof(AcPlayerOptionExtension, result_control) == 160 &&
              offsetof(AcPlayerOptionExtension, result) == 192,
              "player option extension channel offsets mismatch");
static_assert(sizeof(AcPlayerOptionExtension) == 288,
              "AcPlayerOptionExtension must be exactly 288 bytes");
static_assert(offsetof(AcBridgeShared, player_option_extension) == 24717288,
               "player option extension must append after the v55 mapping");
static_assert(offsetof(AcBridgeShared, legacy_input) == 24717576,
              "legacy input offset must append after every v56 field");
static_assert(offsetof(AcBridgeShared, cursor_state) == 24727848,
              "cursor state must append after every v58 field");
static_assert(offsetof(AcBridgeShared, use_seq_status) == 24727912,
              "use_seq status must append after every v59 field");
// ADR 0025 P2 audio (v61): three blocks tail-appended after use_seq_status.
static_assert(offsetof(AcBridgeShared, sound_events) == 24727944,
              "sound_events must append after every v60 field");
static_assert(offsetof(AcBridgeShared, audio_request) == 24742304,
              "audio_request must follow sound_events");
static_assert(offsetof(AcBridgeShared, audio_control) == 24742320,
              "audio_control must follow audio_request");
static_assert(sizeof(AcMapPlayerSnapshot) == 56,
              "AcMapPlayerSnapshot must be exactly 56 bytes");
static_assert(offsetof(AcMapPlayerSnapshot, observed_frame) == 32 &&
              offsetof(AcMapPlayerSnapshot, coordinate_east_west) == 40 &&
              offsetof(AcMapPlayerSnapshot, coordinate_north_south) == 48,
              "AcMapPlayerSnapshot field offsets mismatch");
static_assert(offsetof(AcBridgeShared, map_player) == 24742352,
              "map_player must append after every v62 field");
static_assert(sizeof(AcFellowshipMember) == 112,
              "AcFellowshipMember must be exactly 112 bytes");
static_assert(offsetof(AcFellowshipMember, name) == 48,
              "AcFellowshipMember name offset mismatch");
static_assert(sizeof(AcSocialSnapshot) == 1200,
              "AcSocialSnapshot must be exactly 1,200 bytes");
static_assert(offsetof(AcSocialSnapshot, fellowship_name) == 64 &&
              offsetof(AcSocialSnapshot, pending_inviter_name) == 128 &&
              offsetof(AcSocialSnapshot, members) == 192,
              "AcSocialSnapshot field offsets mismatch");
static_assert(sizeof(AcSocialOperationMailbox) == 144,
              "AcSocialOperationMailbox must be exactly 144 bytes");
static_assert(sizeof(AcSocialOperationResultControl) == 32,
              "AcSocialOperationResultControl must be exactly 32 bytes");
static_assert(sizeof(AcSocialOperationResult) == 96,
              "AcSocialOperationResult must be exactly 96 bytes");
static_assert(offsetof(AcSocialOperationResult, server_error) == 84,
              "v130 server_error takes the first former _reserved word");
static_assert(sizeof(AcAllegianceMember) == 168,
              "AcAllegianceMember must be exactly 168 bytes");
static_assert(offsetof(AcAllegianceMember, name) == 40 &&
              offsetof(AcAllegianceMember, title) == 104,
              "AcAllegianceMember string offsets mismatch");
static_assert(sizeof(AcAllegianceSnapshot) == 6088,
              "AcAllegianceSnapshot must be exactly 6,088 bytes");
static_assert(offsetof(AcAllegianceSnapshot, allegiance_name) == 80 &&
              offsetof(AcAllegianceSnapshot, self) == 208 &&
               offsetof(AcAllegianceSnapshot, vassals) == 712,
              "AcAllegianceSnapshot field offsets mismatch");
static_assert(sizeof(AcFriendEntry) == 72,
              "AcFriendEntry must be exactly 72 bytes");
static_assert(sizeof(AcFriendsSnapshot) == 7264,
              "AcFriendsSnapshot must be exactly 7,264 bytes");
static_assert(offsetof(AcFriendsSnapshot, friend_count) == 44 &&
              offsetof(AcFriendsSnapshot, entries) == 64,
              "AcFriendsSnapshot field offsets mismatch");
static_assert(sizeof(AcSquelchEntry) == 68,
              "AcSquelchEntry must be exactly 68 bytes");
static_assert(sizeof(AcSquelchSnapshot) == 6864,
              "AcSquelchSnapshot must be exactly 6,864 bytes");
static_assert(offsetof(AcSquelchSnapshot, entry_count) == 44 &&
              offsetof(AcSquelchSnapshot, entries) == 64,
              "AcSquelchSnapshot field offsets mismatch");
static_assert(offsetof(AcSocialExtension, snapshot) == 0 &&
              offsetof(AcSocialExtension, mailbox) == 1200 &&
              offsetof(AcSocialExtension, result_control) == 1344 &&
              offsetof(AcSocialExtension, result) == 1376 &&
              offsetof(AcSocialExtension, allegiance) == 1472 &&
              offsetof(AcSocialExtension, friends) == 7560 &&
              offsetof(AcSocialExtension, squelch) == 14824,
              "social extension channel offsets mismatch");
static_assert(sizeof(AcSocialExtension) == 21688,
              "AcSocialExtension must be exactly 21,688 bytes");
static_assert(offsetof(AcBridgeShared, social_extension) == 24742408,
              "social extension must append after every v64 field");
static_assert(sizeof(AcMagicSpell) == 304,
              "AcMagicSpell must be exactly 304 bytes");
static_assert(offsetof(AcMagicSpell, name) == 44 &&
              offsetof(AcMagicSpell, scarab_level) == 300,
              "AcMagicSpell field offsets mismatch");
static_assert(sizeof(AcMagicEffect) == 48,
              "AcMagicEffect must be exactly 48 bytes");
static_assert(sizeof(AcMagicSnapshot) == 1425472,
              "AcMagicSnapshot must be exactly 1,425,472 bytes");
static_assert(offsetof(AcMagicSnapshot, spells) == 64 &&
              offsetof(AcMagicSnapshot, effects) == 1400896,
              "AcMagicSnapshot channel offsets mismatch");
static_assert(offsetof(AcBridgeShared, magic_extension) == 24764096,
              "magic extension must append after every v68 field");
static_assert(sizeof(AcJournalContract) == 952,
              "AcJournalContract must be exactly 952 bytes");
static_assert(offsetof(AcJournalContract, time_when_done) == 32 &&
              offsetof(AcJournalContract, name) == 56 &&
              offsetof(AcJournalContract, contact_end_name) == 824,
              "AcJournalContract field offsets mismatch");
static_assert(sizeof(AcJournalSnapshot) == 95264,
              "AcJournalSnapshot must be exactly 95,264 bytes");
static_assert(offsetof(AcJournalSnapshot, client_time) == 56 &&
              offsetof(AcJournalSnapshot, contracts) == 64,
              "AcJournalSnapshot channel offsets mismatch");
static_assert(offsetof(AcBridgeShared, journal_extension) == 26189568,
              "journal extension must append after every v69 field");
static_assert(sizeof(AcTitleSnapshot) == 4160,
              "AcTitleSnapshot must be exactly 4,160 bytes");
static_assert(offsetof(AcTitleSnapshot, title_ids) == 64,
              "AcTitleSnapshot title id offset mismatch");
static_assert(sizeof(AcTitleMailbox) == 80,
              "AcTitleMailbox must be exactly 80 bytes");
static_assert(sizeof(AcTitleExtension) == 4240,
              "AcTitleExtension must be exactly 4,240 bytes");
static_assert(offsetof(AcBridgeShared, title_extension) == 26284832,
              "title extension must append after every v70 field");
static_assert(sizeof(AcContractActionState) == 32,
              "AcContractActionState must be exactly 32 bytes");
static_assert(sizeof(AcContractActionMailbox) == 80,
              "AcContractActionMailbox must be exactly 80 bytes");
static_assert(sizeof(AcContractActionExtension) == 112,
              "AcContractActionExtension must be exactly 112 bytes");
static_assert(offsetof(AcBridgeShared, contract_action_extension) == 26289072,
              "contract action extension must append after every v71 field");
static_assert(sizeof(AcHousingPayment) == 144,
              "AcHousingPayment must be exactly 144 bytes");
static_assert(sizeof(AcHousingSnapshot) == 2400,
              "AcHousingSnapshot must be exactly 2,400 bytes");
static_assert(offsetof(AcHousingSnapshot, purchase) == 96 &&
              offsetof(AcHousingSnapshot, maintenance) == 1248,
              "housing payment arrays must follow the 96-byte header");
static_assert(sizeof(AcHousingProfileSnapshot) == 2464,
              "AcHousingProfileSnapshot must be exactly 2,464 bytes (v111 owner name)");
static_assert(offsetof(AcHousingProfileSnapshot, owner_name) == 2400,
              "the v111 owner name must follow the maintenance rows");
static_assert(offsetof(AcHousingProfileSnapshot, purchase) == 96 &&
              offsetof(AcHousingProfileSnapshot, maintenance) == 1248,
              "housing profile payment arrays must follow the 96-byte header");
static_assert(sizeof(AcHousingActionMailbox) == 256,
              "AcHousingActionMailbox must be exactly 256 bytes");
static_assert(sizeof(AcHousingActionResult) == 128,
              "AcHousingActionResult must be exactly 128 bytes");
static_assert(sizeof(AcHousingGuest) == 72,
              "AcHousingGuest must be exactly 72 bytes");
static_assert(sizeof(AcHousingAccessSnapshot) == 4672,
              "AcHousingAccessSnapshot must be exactly 4,672 bytes");
static_assert(offsetof(AcHousingAccessSnapshot, guests) == 64,
              "housing access rows must follow the 64-byte header");
static_assert(sizeof(AcHousingManagementMailbox) == 256,
              "AcHousingManagementMailbox must be exactly 256 bytes");
static_assert(sizeof(AcHousingManagementResult) == 128,
              "AcHousingManagementResult must be exactly 128 bytes");
static_assert(offsetof(AcHousingExtension, snapshot) == 0 &&
              offsetof(AcHousingExtension, profile) == 2400 &&
              offsetof(AcHousingExtension, mailbox) == 4864 &&
              offsetof(AcHousingExtension, result) == 5120 &&
              offsetof(AcHousingExtension, access) == 5248 &&
              offsetof(AcHousingExtension, management_mailbox) == 9920 &&
              offsetof(AcHousingExtension, management_result) == 10176,
              "housing extension channel offsets mismatch");
static_assert(sizeof(AcHousingExtension) == 10304,
              "AcHousingExtension must be exactly 10,304 bytes (v111)");
static_assert(offsetof(AcBridgeShared, housing_extension) == 26289184,
              "housing extension must append after every v72 field");
static_assert(sizeof(AcLinkStatusSnapshot) == 64,
              "AcLinkStatusSnapshot must be exactly 64 bytes");
static_assert(offsetof(AcBridgeShared, link_status) == 26299488,
              "link status must append after every v79 field");
static_assert(sizeof(AcCraftingSessionSnapshot) == 64,
              "AcCraftingSessionSnapshot must be exactly 64 bytes");
static_assert(offsetof(AcBridgeShared, crafting_session) == 26299552,
              "crafting session must append after every v80 field");
static_assert(sizeof(AcCraftingOperationMailbox) == 352,
              "AcCraftingOperationMailbox must be exactly 352 bytes");
static_assert(sizeof(AcCraftingResultRow) == 16,
              "AcCraftingResultRow must be exactly 16 bytes");
static_assert(sizeof(AcCraftingOperationResultControl) == 32,
              "AcCraftingOperationResultControl must be exactly 32 bytes");
static_assert(sizeof(AcCraftingOperationResult) == 1360,
              "AcCraftingOperationResult must be exactly 1,360 bytes");
static_assert(sizeof(AcCraftingOperationTransport) == 1744,
              "AcCraftingOperationTransport must be exactly 1,744 bytes");
static_assert(offsetof(AcBridgeShared, crafting_operation) == 26299616,
                "crafting operation must append after every v82 field");
static_assert(sizeof(AcCraftingConfirmationSnapshot) == 576,
              "AcCraftingConfirmationSnapshot must be exactly 576 bytes");
static_assert(sizeof(AcCraftingConfirmationResponse) == 64,
              "AcCraftingConfirmationResponse must be exactly 64 bytes");
static_assert(sizeof(AcCraftingConfirmationTransport) == 640,
              "AcCraftingConfirmationTransport must be exactly 640 bytes");
static_assert(offsetof(AcBridgeShared, crafting_confirmation) == 26301360,
              "crafting confirmation must append after every v83 field");
static_assert(sizeof(AcBridgeFrame) == 128 + 128 * AC_BRIDGE_MAX_OBJECTS
              + 12 * AC_BRIDGE_MAX_OVERRIDES + 24 * AC_BRIDGE_MAX_PART_SWAPS
              + 12 * AC_BRIDGE_MAX_PAL_SHIFTS
              + (8 + 4 * AC_PALETTE_MAX_COLORS) * AC_BRIDGE_MAX_PALETTES
              + (32 + 108 * AC_BRIDGE_MAX_RADAR_CONTACTS) + 48 + sizeof(AcParticleFrame)
              + sizeof(AcParticleVisualFrame) + sizeof(AcParticleCellFrame)
              + sizeof(AcSky),
              "AcBridgeFrame size mismatch");
static_assert(sizeof(AcBridgeShared) == 32
              + 2 * (128 + 128 * AC_BRIDGE_MAX_OBJECTS + 12 * AC_BRIDGE_MAX_OVERRIDES
                     + 24 * AC_BRIDGE_MAX_PART_SWAPS + 12 * AC_BRIDGE_MAX_PAL_SHIFTS
                     + (8 + 4 * AC_PALETTE_MAX_COLORS) * AC_BRIDGE_MAX_PALETTES
                     + (32 + 108 * AC_BRIDGE_MAX_RADAR_CONTACTS) + 48 + sizeof(AcParticleFrame)
                     + sizeof(AcParticleVisualFrame) + sizeof(AcParticleCellFrame)
                     + sizeof(AcSky))
              + 2152 + 96 + (32 + AC_OVERLAY_MAX_BYTES) // AcInput(2152, v110) + AcDebugControl(96)
              + (16 + 152 * AC_BRIDGE_MAX_MARKERS)
              + (16 + 8 * AC_BRIDGE_MAX_SCRIPT_EVENTS)
              + (16 + 16 * AC_BRIDGE_MAX_INVENTORY)
              + (16 + 3 * 8)                            // AcVitals(40)
              + 32                                      // AcTeleport(32)
              + 80                                      // AcSelection(80)
              + (16 + 2120 * AC_BRIDGE_MAX_UI_EVENTS)   // AcUiEvents (v109: 192 -> 2120 bytes)
              + (64 + 16 * AC_ACTION_BAR_TAB_COUNT
                 + 312 * AC_ACTION_BAR_MAX_SPELLS)      // AcActionBar
               + 2114560                                  // AcInventoryExtension (introduced v41)
               + 5856                                     // AcCharacterExtension (introduced v47)
                + 539464                                   // AcPreWorldExtension (expanded v51)
                + 816                                      // AcItemShortcutExtension (introduced v52)
                 + 80                                       // AcLegacyView (introduced v55)
                 + 288                                      // AcPlayerOptionExtension (introduced v56)
                 + 10272                                    // AcLegacyInput (introduced v57)
                 + 64                                       // AcCursorState (introduced v59)
                 + 32                                       // AcUseSeqStatus (introduced v60)
                 + 14360                                     // AcSoundEvents (introduced v61)
                 + 16                                        // AcAudioRequest (introduced v61)
               + 32                                        // AcAudioControl (introduced v61)
               + 56                                        // AcMapPlayerSnapshot (introduced v63)
                 + 21688                                     // AcSocialExtension (expanded v68)
                 + 1425472                                   // AcMagicExtension (introduced v69; v125 1425472)
                 + 95264                                     // AcJournalExtension (introduced v70)
                  + 4240                                      // AcTitleExtension (introduced v71)
                   + 112                                       // AcContractActionExtension (v72)
                     + 10304                                     // AcHousingExtension (expanded v76; v111 owner name)
                      + 64                                        // AcLinkStatusSnapshot (v80)
                       + 64                                        // AcCraftingSessionSnapshot (v81)
                        + 1744                                      // AcCraftingOperationTransport (v83)
                        + 640                                       // AcCraftingConfirmationTransport (v84)
                        + sizeof(AcParticleEvents)                  // v85 operation ring
                         + 2472                                      // AcActionExtension (introduced v90; v110 2472)
                         + 2 * sizeof(AcAnimationPartFrame)           // v91 world-paired part poses
                         + 2 * sizeof(AcTranslucencyFrame)            // v93 part translucency
                         + 2 * sizeof(AcAttachmentFrame)              // v95 child attachments
                         + 48                                         // v97 AcSelectionIndicator
                         + 16 + 32                                    // v98 appraisal request + ack
                         + 1528                                      // v107 AcCharacterBuffSplit
                         + 32 + 48                                   // v112 spell-favorite request + ack
                          + 16 + 96                                   // v115 world-name request + ack
                          + sizeof(AcItemExamineTail)                   // v117 examine tail
                          + 2 * sizeof(AcNameplateFrame)                // v128 nameplate roster
                          + sizeof(AcScriptTypeEvents)                  // v134 script-type ring
                          + sizeof(AcItemCooldowns)                     // v135 item cooldowns
                          + sizeof(AcClientDisplayRequest)              // v136 client display request
                          + sizeof(AcServerDialogTransport)             // v138 server dialogs
                          + sizeof(AcBarberExtension)                   // v139 barber
                          + sizeof(AcRetailCameraOverride)              // v142 retail camera override
                          + sizeof(AcTradeExtension)                    // v144 secure trade
                          + sizeof(AcSpellEndowmentExtension)           // v146 spell-bar endowment
                         + sizeof(AcMiniGameExtension)                 // v147 chess board
                         + sizeof(AcPlayerMoveTo)                      // v151 player move-to
                         + sizeof(AcWorldNameArt)                      // v152 world-name art
                         + sizeof(AcRetailActionTransport)             // v154 retail input actions
                         + sizeof(AcItemUseTail)                       // v157 item-use tail
                         + sizeof(AcBookExtension)                     // v159 book
                         + sizeof(AcBookText)                          // v160 book text
                         + sizeof(AcItemInscriptionTail)               // v161 item inscription tail
                         + sizeof(AcInscriptionTransport)              // v161 inscription request
                          + sizeof(AcItemLinesTail)                     // v164 item examine lines tail
                            + 2 * sizeof(AcOriginalViewSky)               // v172 Original View sky snapshots
                              + 2 * sizeof(AcOriginalViewEntityFrame)       // v174 Original View entities
                              + 2 * sizeof(AcOriginalViewSkyParticleFrame) // v179 Original View sky particles
                              + 2 * sizeof(AcOriginalViewActorRoomFrame)   // v180 Original View actor rooms
                              + sizeof(uint32_t)                           // v181 landscape radius
                              + sizeof(AcRetailUiExtension)                // v182 retail UI layout
                               + sizeof(AcSelectionUse)                     // v183 selection use metadata
                               + 4                                          // v184 alignment before spellbook
                               + sizeof(AcSpellbookExtension)               // v185 spellbook state and requests
                                + sizeof(AcSelectionMana)                    // v186 selected item's mana
                                + sizeof(AcRetailChatHistory)                // v190 retail chat history
                                + sizeof(AcRetailChatFilters)                // v192 retail chat filters
                                + sizeof(AcRetailSpellFormulaSeed)           // v193 retail spell formula seed
                                + sizeof(AcRetailUiWindowDisplay),           // v195 retail UI window display
                           "AcBridgeShared size mismatch");
static_assert(sizeof(AcSpellbookSnapshot) == 40 + 8 * AC_SPELLBOOK_COMPONENT_CAPACITY,
              "spellbook snapshot layout mismatch");
static_assert(sizeof(AcSpellbookRequest) == 40, "spellbook request layout mismatch");
static_assert(sizeof(AcSpellbookExtension) == sizeof(AcSpellbookSnapshot) + sizeof(AcSpellbookRequest),
              "spellbook extension layout mismatch");
static_assert(offsetof(AcBridgeShared, spellbook) ==
                  offsetof(AcBridgeShared, selection_use) + sizeof(AcSelectionUse) + 4,
              "spellbook must append after every v184 byte");
static_assert(sizeof(AcObjectTranslucency) == 20, "object translucency record must be 20 bytes");
static_assert(sizeof(AcTranslucencyFrame) == 16 + 20 * AC_TRANSLUCENCY_MAX_OBJECTS,
              "translucency frame size mismatch");
static_assert(offsetof(AcBridgeShared, translucency) ==
              offsetof(AcBridgeShared, animation_parts) + 2 * sizeof(AcAnimationPartFrame),
              "translucency frames must append after every v92 field");
static_assert(offsetof(AcBridgeShared, translucency) == 27172920,
              "every v92 byte must precede the translucency frames");
static_assert(sizeof(AcObjectAttachment) == 44, "object attachment record must be 44 bytes");
static_assert(sizeof(AcAttachmentFrame) == 16 + 44 * AC_ATTACHMENT_MAX_RECORDS,
              "attachment frame size mismatch");
static_assert(offsetof(AcBridgeShared, attachments) ==
              offsetof(AcBridgeShared, translucency) + 2 * sizeof(AcTranslucencyFrame),
              "attachment frames must append after every v94 field");
static_assert(offsetof(AcBridgeShared, attachments) == 27183192,
              "v96 attachment frames must follow the expanded preceding channels");
static_assert(sizeof(AcAnimationPartPose) == 32, "animation part pose must be 32 bytes");
static_assert(sizeof(AcAnimationPartRange) == 32, "animation part range must be 32 bytes");
static_assert(sizeof(AcAnimationPartFrame) == 32 + 32 * AC_BRIDGE_MAX_OBJECTS
              + 32 * AC_ANIMATION_MAX_POSES, "animation part frame size mismatch");
static_assert(offsetof(AcBridgeShared, animation_parts) ==
              offsetof(AcBridgeShared, action_extension) + sizeof(AcActionExtension),
              "animation parts must append after every v90 field");
static_assert(sizeof(AcActionOperationMailbox) == 2376,
              "AcActionOperationMailbox must be exactly 2376 bytes");
static_assert(offsetof(AcActionOperationMailbox, weather_day_group) == 60 &&
              offsetof(AcActionOperationMailbox, chat_command) == 64,
              "v137 weather_day_group must take the former _reserved[0] (stack/ac_actions.py mirrors 60)");
static_assert(sizeof(AcActionOperationResultControl) == 32,
              "AcActionOperationResultControl must be exactly 32 bytes");
static_assert(sizeof(AcActionOperationResult) == 64,
              "AcActionOperationResult must be exactly 64 bytes");
static_assert(sizeof(AcActionExtension) == 2472,
              "AcActionExtension must be exactly 2472 bytes");
static_assert(offsetof(AcActionExtension, mailbox) == 0 &&
              offsetof(AcActionExtension, result_control) == 2376 &&
              offsetof(AcActionExtension, result) == 2408,
              "AcActionExtension member offsets mismatch");
static_assert(offsetof(AcActionExtension, mailbox) % 8 == 0 &&
              offsetof(AcActionExtension, result_control) % 8 == 0 &&
              offsetof(AcActionExtension, result) % 8 == 0,
              "AcActionExtension members must stay 8-byte aligned");
static_assert(offsetof(AcBridgeShared, action_extension) == 26383952,
              "action extension must append after every v89 field");
static_assert(offsetof(AcBridgeShared, animation_parts) == 26386424,
              "every v90 byte must precede the animation part buffers");
static_assert(sizeof(AcSelectionIndicator) == 48, "AcSelectionIndicator must be 48 bytes");
static_assert(offsetof(AcSelectionIndicator, color_rgba) == 12 &&
              offsetof(AcSelectionIndicator, sphere_center) == 28 &&
              offsetof(AcSelectionIndicator, sphere_radius) == 40,
              "AcSelectionIndicator member offsets mismatch");
static_assert(offsetof(AcBridgeShared, selection_indicator) ==
              offsetof(AcBridgeShared, attachments) + 2 * sizeof(AcAttachmentFrame),
              "selection indicator must append after every v96 field");
static_assert(sizeof(AcAppraisalRequest) == 16, "AcAppraisalRequest must be 16 bytes");
static_assert(sizeof(AcAppraisalAck) == 32, "AcAppraisalAck must be 32 bytes");
static_assert(offsetof(AcBridgeShared, appraisal_request) ==
              offsetof(AcBridgeShared, selection_indicator) + sizeof(AcSelectionIndicator),
              "appraisal request must append after every v97 field");
static_assert(offsetof(AcBridgeShared, appraisal_request) % 8 == 0,
              "the {iid, seq} appraisal pair must be one aligned 64-bit word");
static_assert(offsetof(AcBridgeShared, appraisal_ack) ==
              offsetof(AcBridgeShared, appraisal_request) + sizeof(AcAppraisalRequest),
              "appraisal ack must follow the request");
static_assert(sizeof(AcCharacterBuffSplitRecord) == 20, "AcCharacterBuffSplitRecord must be 20 bytes");
static_assert(sizeof(AcCharacterBuffSplit) == 1528, "AcCharacterBuffSplit must be 1,528 bytes");
static_assert(offsetof(AcCharacterBuffSplit, flags) == 8 &&
              offsetof(AcCharacterBuffSplit, generation_lo) == 20 &&
              offsetof(AcCharacterBuffSplit, skill_count) == 36 &&
              offsetof(AcCharacterBuffSplit, sweep_microseconds) == 44 &&
              offsetof(AcCharacterBuffSplit, primaries) == 64 &&
              offsetof(AcCharacterBuffSplit, vitals) == 184 &&
              offsetof(AcCharacterBuffSplit, skills) == 244 &&
              offsetof(AcCharacterBuffSplit, _tail_reserved) == 1524,
              "AcCharacterBuffSplit member offsets mismatch");
static_assert(offsetof(AcCharacterBuffSplitRecord, neutral_value) == 8 &&
              offsetof(AcCharacterBuffSplitRecord, helpful_delta) == 12 &&
              offsetof(AcCharacterBuffSplitRecord, harmful_delta) == 16,
              "AcCharacterBuffSplitRecord member offsets mismatch");
static_assert(offsetof(AcBridgeShared, character_buff_split) ==
              offsetof(AcBridgeShared, appraisal_ack) + sizeof(AcAppraisalAck),
              "the buff split must append after every v106 field");
static_assert(offsetof(AcBridgeShared, character_buff_split) == 27205848,
              "every v106 byte must precede the buff split");
static_assert(sizeof(AcSpellFavoriteRequest) == 32, "AcSpellFavoriteRequest must be 32 bytes");
static_assert(sizeof(AcSpellFavoriteAck) == 48, "AcSpellFavoriteAck must be 48 bytes");
static_assert(offsetof(AcSpellFavoriteRequest, position) == 16 &&
              offsetof(AcSpellFavoriteRequest, expected_tab_count) == 20 &&
              offsetof(AcSpellFavoriteRequest, source_tab_plus_one) == 24,
              "AcSpellFavoriteRequest member offsets mismatch");
static_assert(offsetof(AcSpellFavoriteAck, result) == 28 &&
              offsetof(AcSpellFavoriteAck, observed_index) == 32 &&
              offsetof(AcSpellFavoriteAck, observed_count) == 36,
              "AcSpellFavoriteAck member offsets mismatch");
static_assert(offsetof(AcBridgeShared, spell_favorite_request) ==
              offsetof(AcBridgeShared, character_buff_split) + sizeof(AcCharacterBuffSplit),
              "the spell-favorite request must append after every v111 field");
static_assert(offsetof(AcBridgeShared, spell_favorite_request) == 27207376,
              "every v111 byte must precede the spell-favorite request");
static_assert(offsetof(AcBridgeShared, spell_favorite_request) % 8 == 0,
              "the spell-favorite request must start 8-aligned");
static_assert(offsetof(AcBridgeShared, spell_favorite_ack) ==
              offsetof(AcBridgeShared, spell_favorite_request) + sizeof(AcSpellFavoriteRequest),
              "the spell-favorite ack must follow the request");
static_assert(sizeof(AcWorldNameRequest) == 16, "AcWorldNameRequest must be 16 bytes");
static_assert(sizeof(AcWorldNameAck) == 96, "AcWorldNameAck must be 96 bytes");
static_assert(offsetof(AcWorldNameAck, result) == 16 &&
              offsetof(AcWorldNameAck, item_type) == 20 &&
              offsetof(AcWorldNameAck, name) == 32,
              "AcWorldNameAck member offsets mismatch");
static_assert(offsetof(AcBridgeShared, world_name_request) ==
              offsetof(AcBridgeShared, spell_favorite_ack) + sizeof(AcSpellFavoriteAck),
              "the world-name request must append after every v114 field");
static_assert(offsetof(AcBridgeShared, world_name_request) == 27207456,
              "every v114 byte must precede the world-name request");
static_assert(offsetof(AcBridgeShared, world_name_request) % 8 == 0,
              "the {iid, seq} world-name pair must be one aligned 64-bit word");
static_assert(offsetof(AcBridgeShared, world_name_ack) ==
              offsetof(AcBridgeShared, world_name_request) + sizeof(AcWorldNameRequest),
              "the world-name ack must follow the request");
static_assert(sizeof(AcItemExamineRecord) == 1544, "examine record size mismatch");
static_assert(offsetof(AcItemExamineRecord, total_xp) == 40 &&
              offsetof(AcItemExamineRecord, description) == 72, "examine offsets mismatch");
static_assert(offsetof(AcBridgeShared, item_examine) == 27207568, "examine tail must append");
static_assert(sizeof(AcNameplateEntry) == 80, "AcNameplateEntry must be 80 bytes");
static_assert(sizeof(AcNameplateFrame) == 32 + 80 * AC_NAMEPLATE_MAX_ENTRIES,
              "AcNameplateFrame size mismatch");
static_assert(offsetof(AcNameplateFrame, entries) == 32 && offsetof(AcNameplateEntry, name) == 16,
              "AcNameplateFrame member offsets mismatch");
static_assert(offsetof(AcBridgeShared, nameplates) ==
              offsetof(AcBridgeShared, item_examine) + sizeof(AcItemExamineTail),
              "the nameplate roster must append after every v127 field");
static_assert(offsetof(AcBridgeShared, nameplates) == 27602832,
              "every v127 byte must precede the nameplate roster");
static_assert(offsetof(AcBridgeShared, nameplates) % 8 == 0,
              "the nameplate frame_index must be 8-aligned");
static_assert(sizeof(AcScriptTypeEvent) == 16, "AcScriptTypeEvent must be 16 bytes");
static_assert(sizeof(AcScriptTypeEvents) == 16 + 16 * AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS,
              "AcScriptTypeEvents size mismatch");
static_assert(offsetof(AcBridgeShared, script_type_events) ==
              offsetof(AcBridgeShared, nameplates) + 2 * sizeof(AcNameplateFrame),
              "the script-type ring must append after every v133 field");
static_assert(offsetof(AcBridgeShared, script_type_events) == 27613136,
              "every v133 byte must precede the script-type ring");
static_assert(sizeof(AcItemCooldown) == 16, "AcItemCooldown must be 16 bytes");
static_assert(sizeof(AcItemCooldowns) == 16 + 16 * AC_ITEM_COOLDOWN_MAX, "AcItemCooldowns size mismatch");
static_assert(offsetof(AcBridgeShared, item_cooldowns) ==
              offsetof(AcBridgeShared, script_type_events) + sizeof(AcScriptTypeEvents),
              "the item cooldowns must append after every v134 field");
static_assert(offsetof(AcBridgeShared, item_cooldowns) == 27615200,
              "every v134 byte must precede the item cooldowns");
static_assert(sizeof(AcClientDisplayRequest) == 16, "AcClientDisplayRequest must be 16 bytes");
static_assert(offsetof(AcBridgeShared, client_display) ==
              offsetof(AcBridgeShared, item_cooldowns) + sizeof(AcItemCooldowns),
              "the client display request must append after every v135 field");
static_assert(offsetof(AcBridgeShared, client_display) == 27615728,
              "every v135 byte must precede the client display request");
static_assert(sizeof(AcServerDialogEntry) == 32 + AC_SERVER_DIALOG_TEXT_MAX, "AcServerDialogEntry size mismatch");
static_assert(sizeof(AcServerDialogSnapshot) == 32 + AC_SERVER_DIALOG_MAX * sizeof(AcServerDialogEntry),
              "AcServerDialogSnapshot size mismatch");
static_assert(sizeof(AcServerDialogResponse) == 32, "AcServerDialogResponse must be 32 bytes");
static_assert(sizeof(AcServerDialogTransport) == 2240, "AcServerDialogTransport must be 2240 bytes");
static_assert(offsetof(AcBridgeShared, server_dialogs) ==
              offsetof(AcBridgeShared, client_display) + sizeof(AcClientDisplayRequest),
              "the server dialogs must append after every v137 field");
static_assert(offsetof(AcBridgeShared, server_dialogs) == 27615744,
              "every v137 byte must precede the server dialogs");
static_assert(sizeof(AcBarberSession) == 64, "AcBarberSession must be 64 bytes");
static_assert(sizeof(AcBarberRequest) == 64, "AcBarberRequest must be 64 bytes");
static_assert(sizeof(AcBarberExtension) == 128, "AcBarberExtension must be 128 bytes");
static_assert(offsetof(AcBridgeShared, barber) ==
              offsetof(AcBridgeShared, server_dialogs) + sizeof(AcServerDialogTransport),
              "the barber must append after every v138 field");
static_assert(offsetof(AcBridgeShared, barber) == 27617984,
              "every v138 byte must precede the barber");
static_assert(sizeof(AcRetailCameraRequest) == 48, "AcRetailCameraRequest must be 48 bytes");
static_assert(sizeof(AcRetailCameraStatus) == 16, "AcRetailCameraStatus must be 16 bytes");
static_assert(sizeof(AcRetailCameraOverride) == 64, "AcRetailCameraOverride must be 64 bytes");
static_assert(offsetof(AcBridgeShared, retail_camera) ==
              offsetof(AcBridgeShared, barber) + sizeof(AcBarberExtension),
              "the retail camera override must append after every v141 field");
static_assert(offsetof(AcBridgeShared, retail_camera) == 27618112,
              "every v141 byte must precede the retail camera override");
static_assert(sizeof(AcTradeSession) == 128 + 2 * AC_TRADE_MAX_ITEMS * sizeof(AcInventoryNode),
              "AcTradeSession size mismatch");
static_assert(sizeof(AcTradeRequest) == 64, "AcTradeRequest must be 64 bytes");
static_assert(sizeof(AcTradeExtension) == 49344, "AcTradeExtension must be 49,344 bytes");
static_assert(offsetof(AcBridgeShared, trade) ==
              offsetof(AcBridgeShared, retail_camera) + sizeof(AcRetailCameraOverride),
              "the trade session must append after every v143 field");
static_assert(offsetof(AcBridgeShared, trade) == 27618176,
              "every v143 byte must precede the trade session");
static_assert(sizeof(AcSpellEndowmentState) == 48 + sizeof(AcActionBarSpell),
              "AcSpellEndowmentState size mismatch");
static_assert(sizeof(AcSpellEndowmentRequest) == 32, "AcSpellEndowmentRequest must be 32 bytes");
static_assert(sizeof(AcSpellEndowmentExtension) == 392, "AcSpellEndowmentExtension must be 392 bytes");
static_assert(offsetof(AcBridgeShared, spell_endowment) ==
              offsetof(AcBridgeShared, trade) + sizeof(AcTradeExtension),
              "the spell-bar endowment must append after every v145 field");
static_assert(offsetof(AcBridgeShared, spell_endowment) == 27667520,
              "every v145 byte must precede the spell-bar endowment");
static_assert(sizeof(AcMiniGameSession) == 192, "AcMiniGameSession must be 192 bytes");
static_assert(offsetof(AcMiniGameSession, piece_icons) == 64 && offsetof(AcMiniGameSession, board) == 128,
              "AcMiniGameSession member offsets mismatch");
static_assert(sizeof(AcMiniGameRequest) == 64, "AcMiniGameRequest must be 64 bytes");
static_assert(sizeof(AcMiniGameExtension) == 256, "AcMiniGameExtension must be 256 bytes");
static_assert(offsetof(AcBridgeShared, minigame) ==
              offsetof(AcBridgeShared, spell_endowment) + sizeof(AcSpellEndowmentExtension),
              "the chess board must append after every v146 field");
static_assert(offsetof(AcBridgeShared, minigame) == 27667912,
              "every v146 byte must precede the chess board");
static_assert(sizeof(AcPlayerMoveTo) == 64, "AcPlayerMoveTo must be 64 bytes");
static_assert(offsetof(AcBridgeShared, player_move_to) == 27668168,
              "every v150 byte must precede the player move-to");
static_assert(sizeof(AcWorldNameArt) == 32, "AcWorldNameArt must be 32 bytes");
static_assert(offsetof(AcBridgeShared, world_name_art) == 27668232,
              "every v151 byte must precede the world-name art");
static_assert(sizeof(AcRetailActionRequest) == 16, "AcRetailActionRequest must be 16 bytes");
static_assert(sizeof(AcRetailActionTransport) == 32 + 16 * AC_RETAIL_ACTION_RING,
              "AcRetailActionTransport must be 288 bytes");
static_assert(offsetof(AcBridgeShared, retail_actions) == 27668264,
              "every v153 byte must precede the retail input actions");
static_assert(sizeof(AcItemUseRecord) == 880 && offsetof(AcItemUseRecord, use_text) == 112,
              "AcItemUseRecord must be 880 bytes");
static_assert(offsetof(AcBridgeShared, item_use) == 27668552,
              "every v156 byte must precede the item-use tail");
static_assert(sizeof(AcBookPage) == 2128 && offsetof(AcBookPage, text) == 80, "AcBookPage must be 2128 bytes");
static_assert(offsetof(AcBookSession, title) == 64 && offsetof(AcBookSession, pages) == 256,
              "AcBookSession header must be 256 bytes");
static_assert(sizeof(AcBookSession) == 256 + 2128 * AC_BOOK_MAX_PAGES, "AcBookSession size mismatch");
static_assert(sizeof(AcBookRequest) == 32, "AcBookRequest must be 32 bytes");
static_assert(offsetof(AcBridgeShared, book) == 27893832,
              "every v158 byte must precede the book");
static_assert(sizeof(AcBookText) == 16 + AC_BOOK_PAGE_TEXT_MAX, "AcBookText must be 2064 bytes");
static_assert(offsetof(AcBridgeShared, book_text) == 28106920,
              "every v159 byte must precede the book text");
static_assert(sizeof(AcItemInscriptionRecord) == 80 && offsetof(AcItemInscriptionRecord, scribe_name) == 16,
              "AcItemInscriptionRecord must be 80 bytes");
static_assert(offsetof(AcBridgeShared, item_inscription) == 28108984,
              "every v160 byte must precede the item inscription tail");
static_assert(sizeof(AcInscriptionTransport) == 544 && offsetof(AcInscriptionTransport, answered_seq) == 528,
              "AcInscriptionTransport must be 544 bytes");
static_assert(offsetof(AcBridgeShared, inscription) == 28129464,
              "the inscription request must follow the item inscription tail");
static_assert(sizeof(AcItemLinesRecord) == 328 && offsetof(AcItemLinesRecord, max_velocity) == 64 &&
              offsetof(AcItemLinesRecord, allowed_name) == 264, "AcItemLinesRecord must be 328 bytes");
static_assert(offsetof(AcBridgeShared, item_lines) == 28130008,
              "every v163 byte must precede the item examine lines tail");
static_assert(offsetof(AcBridgeShared, spellbook) == 28930656,
               "all 28,930,656 v184 bytes must precede spellbook");
static_assert(offsetof(AcBridgeShared, selection_mana) == 28932784,
               "all 28,932,784 v185 bytes must precede selection_mana");
static_assert(offsetof(AcBridgeShared, retail_chat_history) == 28932800,
              "retail chat history must follow all previous shared data");
static_assert(offsetof(AcBridgeShared, retail_chat_filters) == 29332848,
              "retail chat filters must follow all previous shared data");
static_assert(sizeof(AcRetailSpellFormulaSeed) == 16 && offsetof(AcRetailSpellFormulaSeed, seed) == 8,
              "retail spell formula seed layout must match the readers");
static_assert(offsetof(AcBridgeShared, retail_spell_formula_seed) == 29332904,
              "retail spell formula seed must follow all previous shared data");
static_assert(sizeof(AcRetailUiWindowDisplayRow) == 28 && offsetof(AcRetailUiWindowDisplayRow, default_opacity) == 16 &&
              sizeof(AcRetailUiWindowDisplay) == 28 * AC_RETAIL_UI_WINDOW_COUNT,
              "retail UI window display layout must match the readers");
static_assert(offsetof(AcBridgeShared, retail_ui_display) == 29332920,
              "retail UI window display must follow all previous shared data");
static_assert(sizeof(AcBridgeShared) == 29333368,
               "protocol mapping must be exactly 29,333,368 bytes");
static_assert(sizeof(AcBridgeShared) <= AC_BRIDGE_MAX_BYTES,
              "protocol mapping exceeds the 32 MiB transport budget");
#endif

// ---------------------------------------------------------------------------
// Sync helpers (Windows, C++). These carry the memory barriers the double-buffer
// + seqlock protocol requires; x86/x64 are strongly ordered, so a compiler
// barrier suffices for the aligned word loads/stores, plus a full-fence
// Interlocked exchange for the buffer flip. Both processes are MSVC on Windows.
// ---------------------------------------------------------------------------
#if defined(__cplusplus) && defined(_WIN32)
#include <intrin.h>
#include <string.h>

// Writer: the buffer to fill this frame (the one NOT currently active).
static inline AcBridgeFrame* AcBridge_WriterBack(AcBridgeShared* s) {
    unsigned active = ((unsigned)s->control.active_index) & 1u;
    return &s->buffers[1u - active];
}

// Writer: call before writing the back buffer's payload.
static inline void AcBridge_PublishBegin(AcBridgeFrame* f) {
    _InterlockedIncrement((long volatile*)&f->header.seq); // even -> odd
    _ReadWriteBarrier();                                   // payload after seq
}

// Writer: call after the payload is written; publishes the buffer.
static inline void AcBridge_PublishEnd(AcBridgeShared* s, AcBridgeFrame* f) {
    _ReadWriteBarrier();                                   // payload before seq
    _InterlockedIncrement((long volatile*)&f->header.seq); // odd -> even
    long idx = (long)(f - &s->buffers[0]);                 // 0 or 1
    _InterlockedExchange((long volatile*)&s->control.active_index, idx); // flip (full fence)
}

// Reader: copy the active frame into `out`. Returns 1 on a consistent read,
// 0 if the reader was lapped mid-copy (caller should retry).
static inline int AcBridge_TryRead(const AcBridgeShared* s, AcBridgeFrame* out) {
    unsigned idx = ((unsigned)s->control.active_index) & 1u;
    const AcBridgeFrame* f = &s->buffers[idx];
    unsigned s0 = (unsigned)f->header.seq;
    if (s0 & 1u) return 0;                 // writer mid-update on this buffer
    _ReadWriteBarrier();
    memcpy(out, f, sizeof(AcBridgeFrame));
    _ReadWriteBarrier();
    return ((unsigned)f->header.seq == s0);// unchanged across copy => consistent
}

// Writer (UE, single writer on the input side): publish an input snapshot. Fields
// are written before `seq` is bumped so the bridge, after observing a new `seq`,
// sees a complete snapshot. `_ReadWriteBarrier` is a compiler barrier only; this
// relies on x86/x64 store-store ordering (TSO) for the field-stores-before-seq
// guarantee -- which holds since both processes are x86/x64 Windows. The bridge may
// also just read `buttons` directly (one atomic word) when it only needs the held
// state (the reserved float fields are not consumed yet, so a torn read is benign).
static inline void AcBridge_WriteInput(AcBridgeShared* s, uint32_t flags,
                                       uint32_t buttons, float turn_rate,
                                       float desired_heading, uint32_t attack_height) {
    s->input.flags = flags;
    s->input.buttons = buttons;
    s->input.turn_rate = turn_rate;
    s->input.desired_heading = desired_heading;
    s->input.attack_height = attack_height;
    _ReadWriteBarrier();                                  // fields before seq
    _InterlockedIncrement((long volatile*)&s->input.seq); // publish + heartbeat
}

// Writer (UE, single writer on the input side): issue a one-shot object command
// (`verb` = AcUseVerb) for `object_iid`. The iid+verb stores precede the use_seq
// bump (TSO, same contract as AcBridge_WriteInput), so the bridge -- which acts
// only on a use_seq CHANGE -- always reads the matching pair. Rapid re-issues just
// coalesce to the newest verb+iid with multiple seq bumps observed as one change;
// each observed change fires once.
static inline void AcBridge_RequestObjectCommand(AcBridgeShared* s, uint32_t verb,
                                                 uint32_t object_iid) {
    s->input.use_object_iid = object_iid;
    s->input.use_verb = verb;
    _ReadWriteBarrier();                                      // iid+verb before seq
    _InterlockedIncrement((long volatile*)&s->input.use_seq); // publish the command
}

// Returns 1 and publishes on a whitelisted one-shot KEY motion id; returns 0
// without changing the channel for unknown, stance, or holdable state commands.
static inline int AcBridge_RequestAnimationEmote(AcBridgeShared* s, uint32_t motion) {
    if (!AcBridge_IsValidAnimationEmote(motion)) return 0;
    s->input.animation_emote = motion;
    _ReadWriteBarrier();
    _InterlockedIncrement((long volatile*)&s->input.animation_emote_seq);
    return 1;
}

// One-shot native chat command (v30). Returns 0 without changing the channel for
// null, empty, or over-length input. UTF-8 validity is checked by the bridge when
// it converts the bounded payload to the client's UTF-16 PString.
static inline int AcBridge_RequestChatCommand(AcBridgeShared* s, const char* command) {
    if (!s || !command || !command[0]) return 0;
    size_t n = 0;
    while (n < sizeof(s->input.chat_command) && command[n]) ++n;
    if (n == sizeof(s->input.chat_command)) return 0;
    memcpy(s->input.chat_command, command, n + 1);
    _ReadWriteBarrier();
    _InterlockedIncrement((long volatile*)&s->input.chat_command_seq);
    return 1;
}

// One-shot client desired-power slider intent (v35). Publish the float bits and
// monotonically incremented sequence as one aligned 64-bit pair. The bridge consumes the
// edge on the client thread and the subsequent AcCombatBar capture is the authority.
static inline int AcBridge_RequestAttackPower(AcBridgeShared* s, float power) {
    if (!s || !(power >= 0.0f && power <= 1.0f)) return 0; // also rejects NaN
    uint32_t bits = 0;
    memcpy(&bits, &power, sizeof(bits));
    __int64 volatile* slot = (__int64 volatile*)&s->input.desired_attack_power;
    __int64 observed = _InterlockedCompareExchange64(slot, 0, 0);
    for (;;) {
        uint32_t next_seq = (uint32_t)(((uint64_t)observed >> 32) + 1u);
        __int64 desired = (__int64)(((uint64_t)next_seq << 32) | bits);
        __int64 prior = _InterlockedCompareExchange64(slot, desired, observed);
        if (prior == observed) return 1;
        observed = prior;
    }
}

// One-shot session logoff (v54). Payload-free: the incremented sequence IS the request,
// so there is no pair to publish atomically and no value the bridge could observe torn.
// The bridge mirrors the client's own deferred idle-timeout logoff exactly once per
// observed change (see the logoff_seq comment on AcInput).
static inline int AcBridge_RequestLogoff(AcBridgeShared* s) {
    if (!s) return 0;
    _ReadWriteBarrier();
    _InterlockedIncrement((long volatile*)&s->input.logoff_seq);
    return 1;
}

// Atomically publish an aligned {payload, sequence} request pair. All supported Windows
// targets are little-endian, so the low 32 bits map to the first uint32 field and the
// high 32 bits map to the adjacent sequence. The compare/exchange loop prevents either
// the x86 bridge or x64 UE reader from observing a torn pair.
static inline void AcBridge_PublishSpellRequest(uint32_t* payload_field, uint32_t payload) {
    __int64 volatile* slot = (__int64 volatile*)payload_field;
    __int64 observed = _InterlockedCompareExchange64(slot, 0, 0);
    for (;;) {
        uint32_t next_seq = (uint32_t)(((uint64_t)observed >> 32) + 1u);
        __int64 desired = (__int64)(((uint64_t)next_seq << 32) | payload);
        __int64 prior = _InterlockedCompareExchange64(slot, desired, observed);
        if (prior == observed) return;
        observed = prior;
    }
}

// One-shot spell cast (v26, atomically paired in v34). Whether the nonzero id names a
// real spell is left to the client (CastSpell silently no-ops on an unknown id).
static inline int AcBridge_RequestSpellCast(AcBridgeShared* s, uint32_t spell_id) {
    if (spell_id == 0) return 0;
    AcBridge_PublishSpellRequest(&s->input.spell_id, spell_id);
    return 1;
}

// One-shot client-authoritative favorite selection (v34). The bridge validates
// active-tab membership before calling the retail UI handler; zero never mutates
// the channel. This is intentionally independent of the cast channel so a player
// can preselect the next spell while the current cast animation is still running.
static inline int AcBridge_RequestSpellSelection(AcBridgeShared* s, uint32_t spell_id) {
    if (spell_id == 0) return 0;
    AcBridge_PublishSpellRequest(&s->input.selected_spell_id, spell_id);
    return 1;
}

// Correlated favorite select+cast (v34). The bridge owns the native validation and only
// dispatches CastSpell when SetSelected succeeds for this same favorite id.
static inline int AcBridge_RequestFavoriteSpellCast(AcBridgeShared* s, uint32_t spell_id) {
    if (spell_id == 0) return 0;
    AcBridge_PublishSpellRequest(&s->input.favorite_cast_spell_id, spell_id);
    return 1;
}

// Writer (UE): publish that UE has finished streaming `landblock` (the teleport
// destination), releasing the bridge's withheld load-complete ack once it matches
// AcTeleport.dest_landblock (v27, ADR 0012). The landblock store precedes the
// ue_ready_seq bump (TSO fields-before-seq), so the bridge always reads the matching
// landblock for a given seq bump.
static inline void AcBridge_PublishReady(AcBridgeShared* s, uint32_t landblock) {
    s->input.ue_ready_landblock = landblock;
    _ReadWriteBarrier();                                          // landblock before seq
    _InterlockedIncrement((long volatile*)&s->input.ue_ready_seq);
}

// Writer (UE): hold the v167 fast-portal level (AcInput.ue_fast_portal). The bridge reads it each tick, so
// there is no sequence; a write the writer misses is repeated on its next tick.
static inline void AcBridge_SetFastPortal(AcBridgeShared* s, int enabled) {
    s->input.ue_fast_portal = enabled ? 1u : 0u;
}

// Writer (UE, single writer on the debug side): publish a debug-control snapshot.
// Same TSO fields-before-seq contract as AcBridge_WriteInput. The bridge only acts
// on a snapshot after observing a fresh `seq`, and tolerates the (benign) case of
// reading a torn multi-field state for one frame -- lighting is re-applied every
// frame, so a one-frame glitch self-heals.
static inline void AcBridge_WriteDebugControl(AcBridgeShared* s, uint32_t flags,
                                              AcVec3 sun_direction, AcVec3 sun_color,
                                              AcVec3 ambient_color) {
    s->debug.flags = flags;
    s->debug.sun_direction = sun_direction;
    s->debug.sun_color = sun_color;
    s->debug.ambient_color = ambient_color;
    _ReadWriteBarrier();                                  // fields before seq
    _InterlockedIncrement((long volatile*)&s->debug.seq); // publish + heartbeat
}

// Writer (bridge): overlay seqlock. Call Begin, write width/height/pitch/format/flags +
// pixels, then End. The reader (UE) samples seq (must be even), copies height*pitch
// bytes, and re-checks seq -- retrying only on the rare lap. Single writer (render
// thread), so no CAS on the payload is needed beyond the seq fences.
static inline void AcBridge_OverlayBegin(AcOverlay* o) {
    _InterlockedIncrement((long volatile*)&o->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_OverlayEnd(AcOverlay* o) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&o->seq); // odd -> even
}

// UE writer: the control flags. A request needs a ready consumer and a nonzero request_seq; the
// v155 client-UI hide rides only on a request, so it never outlives the Original View it asked for.
static inline uint32_t AcBridge_LegacyControlFlags(int consumer_ready, int requested,
                                                   uint32_t request_seq, int hide_client_ui) {
    if (!consumer_ready) return AC_LEGACY_CONTROL_NONE;
    if (!requested || request_seq == 0u) return AC_LEGACY_CONTROL_CONSUMER_READY;
    return AC_LEGACY_CONTROL_CONSUMER_READY | AC_LEGACY_CONTROL_REQUESTED |
           (hide_client_ui ? (uint32_t)AC_LEGACY_CONTROL_HIDE_CLIENT_UI : 0u);
}

// UE writer: one coherent consumer-ready/request heartbeat.
static inline void AcBridge_WriteLegacyControl(AcLegacyViewControl* c,
                                               uint32_t flags,
                                               uint32_t request_seq,
                                               uint32_t heartbeat_ms) {
    _InterlockedIncrement((long volatile*)&c->seq); // even -> odd
    _ReadWriteBarrier();
    c->flags = flags;
    c->request_seq = request_seq;
    c->heartbeat_ms = heartbeat_ms;
    _ReadWriteBarrier();
    _InterlockedIncrement((long volatile*)&c->seq); // odd -> even
}

// UE writer of the v136 display request. Normalizes the base to even first so a writer that
// died mid-write cannot leave the word odd forever.
static inline void AcBridge_WriteClientDisplayRequest(AcClientDisplayRequest* r,
                                                      uint32_t width, uint32_t height) {
    const uint32_t base = r->seq & ~1u;
    r->seq = base + 1u; // odd: update in progress
    _ReadWriteBarrier();
    r->width = width;
    r->height = height;
    r->_reserved = 0u;
    _ReadWriteBarrier();
    r->seq = base + 2u; // even: published
}

// Bridge reader: 1 with a coherent snapshot, 0 while UE is mid-write or lapped it.
static inline int AcBridge_ReadClientDisplayRequest(const AcClientDisplayRequest* r,
                                                    uint32_t* out_width,
                                                    uint32_t* out_height) {
    const uint32_t seq0 = r->seq;
    if ((seq0 & 1u) != 0u) return 0;
    _ReadBarrier();
    const uint32_t width = r->width;
    const uint32_t height = r->height;
    _ReadBarrier();
    if (r->seq != seq0) return 0;
    *out_width = width;
    *out_height = height;
    return 1;
}

// UE writer of the v142 retail camera request; every call bumps seq (the heartbeat). Normalizes
// the base to even first so a writer that died mid-write cannot leave the word odd forever.
static inline void AcBridge_WriteRetailCameraRequest(AcRetailCameraRequest* r, uint32_t flags,
                                                     uint32_t objcell_id, const float origin[3],
                                                     const float rotation[4], float vertical_fov) {
    const uint32_t base = r->seq & ~1u;
    r->seq = base + 1u; // odd: update in progress
    _ReadWriteBarrier();
    r->flags = flags;
    r->objcell_id = objcell_id;
    memcpy(r->origin, origin, sizeof(r->origin));
    memcpy(r->rotation, rotation, sizeof(r->rotation));
    r->vertical_fov = vertical_fov;
    r->_reserved = 0u;
    _ReadWriteBarrier();
    r->seq = base + 2u; // even: published
}

// Bridge reader: 1 with a coherent copy (seq included), 0 while UE is mid-write or lapped it.
static inline int AcBridge_ReadRetailCameraRequest(const AcRetailCameraRequest* r,
                                                   AcRetailCameraRequest* out) {
    const uint32_t seq0 = r->seq;
    if ((seq0 & 1u) != 0u) return 0;
    _ReadBarrier();
    memcpy(out, (const void*)r, sizeof(*out));
    _ReadBarrier();
    if (r->seq != seq0) return 0;
    out->seq = seq0;
    return 1;
}

// Bridge writer of the v142 status.
static inline void AcBridge_WriteRetailCameraStatus(AcRetailCameraStatus* s, uint32_t state,
                                                    uint32_t request_seq, uint32_t held_frames) {
    const uint32_t base = s->seq & ~1u;
    s->seq = base + 1u;
    _ReadWriteBarrier();
    s->state = state;
    s->request_seq = request_seq;
    s->held_frames = held_frames;
    _ReadWriteBarrier();
    s->seq = base + 2u;
}

// Reader of the v142 status: 1 with a coherent copy, 0 mid-write.
static inline int AcBridge_ReadRetailCameraStatus(const AcRetailCameraStatus* s,
                                                  AcRetailCameraStatus* out) {
    const uint32_t seq0 = s->seq;
    if ((seq0 & 1u) != 0u) return 0;
    _ReadBarrier();
    memcpy(out, (const void*)s, sizeof(*out));
    _ReadBarrier();
    if (s->seq != seq0) return 0;
    out->seq = seq0;
    return 1;
}

static inline void AcBridge_LegacyDescriptorBegin(AcLegacyFrameDescriptor* d) {
    _InterlockedIncrement((long volatile*)&d->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_LegacyDescriptorEnd(AcLegacyFrameDescriptor* d) {
    _ReadWriteBarrier();
    _InterlockedIncrement((long volatile*)&d->seq);
}
static inline void AcBridge_LegacySlotBegin(AcLegacyFrameSlot* s) {
    _InterlockedIncrement((long volatile*)&s->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_LegacySlotEnd(AcLegacyFrameSlot* s) {
    _ReadWriteBarrier();
    _InterlockedIncrement((long volatile*)&s->seq);
}

// Writer (bridge): marker-list seqlock. Same contract as the overlay: Begin, write count +
// markers[0..count), then End. The reader samples seq (even), copies `count` markers, re-checks.
static inline void AcBridge_MarkersBegin(AcMarkers* m) {
    _InterlockedIncrement((long volatile*)&m->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_MarkersEnd(AcMarkers* m) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&m->seq); // odd -> even
}

// Writer (bridge): inventory seqlock (v22). Same contract as the marker list; the
// bridge calls Begin/End only when the gathered set CHANGED, so readers can treat
// an unchanged seq as "nothing to re-read".
static inline void AcBridge_InventoryBegin(AcInventory* v) {
    _InterlockedIncrement((long volatile*)&v->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_InventoryEnd(AcInventory* v) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&v->seq); // odd -> even
}

// Writer (bridge): complete ADR 0017 player-inventory snapshot. The large POD
// is gathered in bridge-owned memory and copied only between this balanced pair.
static inline void AcBridge_InventorySnapshotBegin(AcInventorySnapshot* v) {
    _InterlockedIncrement((long volatile*)&v->header.seq); // even -> odd
    _ReadWriteBarrier();                                   // payload after seq
}
static inline void AcBridge_InventorySnapshotEnd(AcInventorySnapshot* v) {
    _ReadWriteBarrier();                                   // payload before seq
    _InterlockedIncrement((long volatile*)&v->header.seq); // odd -> even
}

// Writer (bridge): ADR 0018 character snapshot. The bridge gathers into a
// private POD and copies the complete bounded snapshot only between this pair.
static inline void AcBridge_CharacterSnapshotBegin(AcCharacterSnapshot* v) {
    _InterlockedIncrement((long volatile*)&v->header.seq); // even -> odd
    _ReadWriteBarrier();                                   // payload after seq
}
static inline void AcBridge_CharacterCompleteNonzeroEven(
        uint32_t volatile* seq) {
    const long next = _InterlockedIncrement((long volatile*)seq);
    if (next == 0) {
        _InterlockedExchange((long volatile*)seq, 2);
    }
}
static inline void AcBridge_CharacterSnapshotEnd(AcCharacterSnapshot* v) {
    _ReadWriteBarrier();                                   // payload before seq
    AcBridge_CharacterCompleteNonzeroEven(&v->header.seq); // odd -> nonzero even
}

// Writer (bridge): v107 buff-split tail. Same contract as the character snapshot.
static inline void AcBridge_CharacterBuffSplitBegin(AcCharacterBuffSplit* v) {
    _InterlockedIncrement((long volatile*)&v->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_CharacterBuffSplitEnd(AcCharacterBuffSplit* v) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&v->seq); // odd -> even
}

// Writer (bridge): retained ADR 0018 terminal result. The slot is filled before
// result_publish_seq and the stable even control sequence make it visible.
static inline void AcBridge_CharacterResultBegin(
        AcCharacterOperationResultControl* control) {
    _InterlockedIncrement((long volatile*)&control->seq); // even -> odd
    _ReadWriteBarrier();                                  // payload after seq
}
static inline void AcBridge_CharacterResultEnd(
        AcCharacterOperationResultControl* control) {
    _ReadWriteBarrier();                                  // payload before seq
    AcBridge_CharacterCompleteNonzeroEven(&control->seq); // odd -> nonzero even
}

// Writer (bridge): ADR 0020 pre-world roster and retained terminal result.
static inline void AcBridge_PreWorldSnapshotBegin(AcPreWorldSnapshot* v) {
    _InterlockedIncrement((long volatile*)&v->header.seq); // even -> odd
    _ReadWriteBarrier();
}
static inline void AcBridge_PreWorldSnapshotEnd(AcPreWorldSnapshot* v) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&v->header.seq);
}
static inline void AcBridge_PreWorldCreationCatalogBegin(
        AcPreWorldCreationCatalog* v) {
    _InterlockedIncrement((long volatile*)&v->header.seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_PreWorldCreationCatalogEnd(
        AcPreWorldCreationCatalog* v) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&v->header.seq);
}
static inline void AcBridge_PreWorldCreationStateBegin(
        AcPreWorldCreationState* v) {
    _InterlockedIncrement((long volatile*)&v->header.seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_PreWorldCreationStateEnd(
        AcPreWorldCreationState* v) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&v->header.seq);
}
static inline void AcBridge_PreWorldResultBegin(
        AcPreWorldOperationResultControl* control) {
    _InterlockedIncrement((long volatile*)&control->seq); // even -> odd
    _ReadWriteBarrier();
}
static inline void AcBridge_PreWorldResultEnd(
        AcPreWorldOperationResultControl* control) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&control->seq);
}

// Writer (bridge): ADR 0017 P8 item shortcut snapshot/result channels.
static inline void AcBridge_ItemShortcutSnapshotBegin(
        AcItemShortcutSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_ItemShortcutSnapshotEnd(
        AcItemShortcutSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_ItemShortcutResultBegin(
        AcItemShortcutResultControl* control) {
    _InterlockedIncrement((long volatile*)&control->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_ItemShortcutResultEnd(
        AcItemShortcutResultControl* control) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&control->seq);
}

// Writer (bridge): ADR 0021 P4 player-option snapshot/result channels.
static inline void AcBridge_PlayerOptionSnapshotBegin(
        AcPlayerOptionSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_PlayerOptionSnapshotEnd(
        AcPlayerOptionSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_PlayerOptionResultBegin(
        AcPlayerOptionResultControl* control) {
    _InterlockedIncrement((long volatile*)&control->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_PlayerOptionResultEnd(
        AcPlayerOptionResultControl* control) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&control->seq);
}

// Writer (bridge): ADR 0034 Social snapshot/result channels.
static inline void AcBridge_SocialSnapshotBegin(AcSocialSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_SocialSnapshotEnd(AcSocialSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_AllegianceSnapshotBegin(
        AcAllegianceSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_AllegianceSnapshotEnd(
        AcAllegianceSnapshot* snapshot) {
    _ReadWriteBarrier();
      AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_FriendsSnapshotBegin(AcFriendsSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_FriendsSnapshotEnd(AcFriendsSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_SquelchSnapshotBegin(AcSquelchSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_SquelchSnapshotEnd(AcSquelchSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_MagicSnapshotBegin(AcMagicSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_MagicSnapshotEnd(AcMagicSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
// v127 (#2370): Timer::cur_time (double seconds, the client master clock, about 3e8 in practice) as
// the low 32 bits of its whole milliseconds. Wraps every ~49.7 days, so only differences mean anything.
static inline uint32_t AcBridge_ClientClockMs(double client_seconds) {
    if (!(client_seconds >= 0.0) || client_seconds >= 1.0e15) return 0u;
    return (uint32_t)(uint64_t)(client_seconds * 1000.0);
}
// v127 (#2370): seconds from stamp_ms to now_ms on that clock: the signed 32-bit difference, so a stamp
// slightly newer than the reader's "now" (the frame it holds is older) reads as 0, never as ~49 days.
static inline double AcBridge_ClientClockAgeSeconds(uint32_t now_ms, uint32_t stamp_ms) {
    const int32_t delta = (int32_t)(now_ms - stamp_ms);
    return delta > 0 ? (double)delta / 1000.0 : 0.0;
}
static inline void AcBridge_JournalSnapshotBegin(AcJournalSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_JournalSnapshotEnd(AcJournalSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_TitleSnapshotBegin(AcTitleSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_TitleSnapshotEnd(AcTitleSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_HousingSnapshotBegin(AcHousingSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_HousingSnapshotEnd(AcHousingSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_HousingProfileBegin(AcHousingProfileSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_HousingProfileEnd(AcHousingProfileSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_HousingActionResultBegin(AcHousingActionResult* result) {
    _InterlockedIncrement((long volatile*)&result->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_HousingActionResultEnd(AcHousingActionResult* result) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&result->seq);
}
static inline void AcBridge_HousingAccessBegin(AcHousingAccessSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_HousingAccessEnd(AcHousingAccessSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_HousingManagementResultBegin(
        AcHousingManagementResult* result) {
    _InterlockedIncrement((long volatile*)&result->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_HousingManagementResultEnd(
        AcHousingManagementResult* result) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&result->seq);
}
static inline void AcBridge_LinkStatusBegin(AcLinkStatusSnapshot* snapshot) {
    _InterlockedIncrement((long volatile*)&snapshot->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_LinkStatusEnd(AcLinkStatusSnapshot* snapshot) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&snapshot->seq);
}
static inline void AcBridge_ContractActionStateBegin(AcContractActionState* state) {
    _InterlockedIncrement((long volatile*)&state->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_ContractActionStateEnd(AcContractActionState* state) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&state->seq);
}
static inline void AcBridge_SocialResultBegin(
        AcSocialOperationResultControl* control) {
    _InterlockedIncrement((long volatile*)&control->seq);
    _ReadWriteBarrier();
}
static inline void AcBridge_SocialResultEnd(
        AcSocialOperationResultControl* control) {
    _ReadWriteBarrier();
    AcBridge_CharacterCompleteNonzeroEven(&control->seq);
}

// Writer (bridge): ADR 0017 external-container snapshot. This channel has a
// dedicated header but uses the same publish-on-change seqlock contract.
static inline void AcBridge_ExternalContainerBegin(AcExternalContainerSnapshot* v) {
    _InterlockedIncrement((long volatile*)&v->header.seq); // even -> odd
    _ReadWriteBarrier();                                   // payload after seq
}
static inline void AcBridge_ExternalContainerEnd(AcExternalContainerSnapshot* v) {
    _ReadWriteBarrier();                                   // payload before seq
    _InterlockedIncrement((long volatile*)&v->header.seq); // odd -> even
}

// Writer (bridge): ADR 0017 vendor snapshot. The retail UI callbacks capture
// session/profile data; the render thread completes metadata and publishes here.
static inline void AcBridge_VendorBegin(AcVendorSnapshot* v) {
    _InterlockedIncrement((long volatile*)&v->header.seq); // even -> odd
    _ReadWriteBarrier();                                   // payload after seq
}
static inline void AcBridge_VendorEnd(AcVendorSnapshot* v) {
    _ReadWriteBarrier();                                   // payload before seq
    _InterlockedIncrement((long volatile*)&v->header.seq); // odd -> even
}

// Writer (bridge): vitals seqlock (v23). Same contract as the inventory list; the
// bridge calls Begin/End only when a vital value or the valid/player state CHANGED,
// so readers can treat an unchanged seq as "nothing to re-read".
static inline void AcBridge_VitalsBegin(AcVitals* v) {
    _InterlockedIncrement((long volatile*)&v->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_VitalsEnd(AcVitals* v) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&v->seq); // odd -> even
}

// Writer (bridge): teleport-state seqlock (v27). Same contract as the vitals/inventory
// lists; the bridge calls Begin/End only when the transition state CHANGES, so readers
// can treat an unchanged seq as "nothing to re-read".
static inline void AcBridge_TeleportBegin(AcTeleport* t) {
    _InterlockedIncrement((long volatile*)&t->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_TeleportEnd(AcTeleport* t) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&t->seq); // odd -> even
}

// Writer (bridge): selection seqlock (v28, ADR 0013). Same contract as vitals/teleport; the
// bridge calls Begin, writes flags/selected_iid/health_fraction/name, then End, only when the
// selection or its pushed health CHANGES -- so a reader can treat an unchanged seq as "nothing
// to re-read".
static inline void AcBridge_SelectionBegin(AcSelection* s) {
    _InterlockedIncrement((long volatile*)&s->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_SelectionEnd(AcSelection* s) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&s->seq); // odd -> even
}

// Writer (bridge): selection-indicator seqlock (v97). Same contract as AcSelection; the
// render-thread capture publishes only when the gathered payload changed.
static inline void AcBridge_SelectionIndicatorBegin(AcSelectionIndicator* s) {
    _InterlockedIncrement((long volatile*)&s->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_SelectionIndicatorEnd(AcSelectionIndicator* s) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&s->seq); // odd -> even
}

// Writer (UE): publish one background appraisal request (v98) as one atomic {iid, seq} pair and
// return the sequence it carries, or 0 without touching the channel for iid 0. The sequence
// skips 0 on wrap, so 0 always means "never published".
static inline uint32_t AcBridge_RequestAppraisal(AcBridgeShared* s, uint32_t iid) {
    if (!s || iid == 0) return 0;
    __int64 volatile* slot = (__int64 volatile*)&s->appraisal_request.iid;
    __int64 observed = _InterlockedCompareExchange64(slot, 0, 0);
    for (;;) {
        uint32_t next_seq = (uint32_t)(((uint64_t)observed >> 32) + 1u);
        if (next_seq == 0) next_seq = 1u;
        __int64 desired = (__int64)(((uint64_t)next_seq << 32) | iid);
        __int64 prior = _InterlockedCompareExchange64(slot, desired, observed);
        if (prior == observed) return next_seq;
        observed = prior;
    }
}

// Writer (bridge): appraisal-ack seqlock (v98). Same contract as AcSelection.
static inline void AcBridge_AppraisalAckBegin(AcAppraisalAck* a) {
    _InterlockedIncrement((long volatile*)&a->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_AppraisalAckEnd(AcAppraisalAck* a) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&a->seq); // odd -> even
}

// Writer (UE): publish one spell-favorite request (v112) under the request's seqlock and return
// its sequence (even, nonzero; skips 0 on wrap), or 0 without touching the channel for op NONE or
// spell 0 (SELECT_TAB, v116, takes no spell). The caller holds the input-writer mutex, so UE is the
// only writer. source_tab_plus_one is PLACE_IN_TAB's optional source (v133); pass 0 otherwise.
static inline uint32_t AcBridge_RequestSpellFavorite(AcBridgeShared* s, uint32_t op, uint32_t spell_id,
                                                     uint32_t tab, uint32_t position,
                                                     uint32_t expected_tab_count,
                                                     uint32_t source_tab_plus_one) {
    if (!s || op == AC_SPELL_FAVORITE_OP_NONE ||
        (spell_id == 0 && op != AC_SPELL_FAVORITE_OP_SELECT_TAB)) return 0;
    AcSpellFavoriteRequest* r = &s->spell_favorite_request;
    uint32_t next = (r->seq | 1u) + 1u; // the next even value after the current one
    if (next == 0) next = 2u;
    _InterlockedExchange((long volatile*)&r->seq, (long)(next - 1u)); // odd: write in progress
    _ReadWriteBarrier();
    r->op = op;
    r->spell_id = spell_id;
    r->tab = tab;
    r->position = position;
    r->expected_tab_count = expected_tab_count;
    r->source_tab_plus_one = op == AC_SPELL_FAVORITE_OP_PLACE_IN_TAB ? source_tab_plus_one : 0u;
    r->_reserved = 0;
    _ReadWriteBarrier();
    _InterlockedExchange((long volatile*)&r->seq, (long)next);        // even: published
    return next;
}

// Writer (bridge): spell-favorite ack seqlock (v112). Same contract as AcAppraisalAck.
static inline void AcBridge_SpellFavoriteAckBegin(AcSpellFavoriteAck* a) {
    _InterlockedIncrement((long volatile*)&a->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_SpellFavoriteAckEnd(AcSpellFavoriteAck* a) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&a->seq); // odd -> even
}

// Writer (UE): publish one world-name request (v115) as one atomic {iid, seq} update and return its
// sequence, or 0 without touching the channel for iid 0. A CAS clone of AcBridge_RequestAppraisal:
// seq skips 0 on wrap, so 0 always means "never published".
static inline uint32_t AcBridge_RequestWorldName(AcBridgeShared* s, uint32_t iid) {
    if (!s || iid == 0) return 0;
    __int64 volatile* slot = (__int64 volatile*)&s->world_name_request.iid;
    __int64 observed = _InterlockedCompareExchange64(slot, 0, 0);
    for (;;) {
        uint32_t next_seq = (uint32_t)(((uint64_t)observed >> 32) + 1u);
        if (next_seq == 0) next_seq = 1u;
        __int64 desired = (__int64)(((uint64_t)next_seq << 32) | iid);
        __int64 prior = _InterlockedCompareExchange64(slot, desired, observed);
        if (prior == observed) return next_seq;
        observed = prior;
    }
}

// Writer (UE): queue one retail input action (v154). Returns 0 when action is 0 or the ring holds
// AC_RETAIL_ACTION_RING requests the bridge has not run yet, else 1. The entry is written before
// write_seq advances; write_seq wraps, and RING divides 2^32, so the slot stays write_seq % RING.
static inline int AcBridge_QueueRetailAction(AcRetailActionTransport* t, uint32_t action,
                                             uint32_t input_map, uint32_t flags) {
    if (!t || action == 0u) return 0;
    const uint32_t write = *(volatile uint32_t*)&t->write_seq;
    const uint32_t read = *(volatile uint32_t*)&t->read_seq;
    if (write - read >= AC_RETAIL_ACTION_RING) return 0;
    AcRetailActionRequest* entry = &t->entries[write % AC_RETAIL_ACTION_RING];
    entry->action = action;
    entry->input_map = input_map;
    entry->flags = flags;
    entry->_reserved = 0u;
    _ReadWriteBarrier();                            // the entry before the seq
    _InterlockedExchange((long volatile*)&t->write_seq, (long)(write + 1u));
    return 1;
}

// Writer (bridge): world-name ack seqlock (v115). Same contract as AcAppraisalAck.
// Writer (bridge): world-name art seqlock (v152), the same as the ack's.
static inline void AcBridge_WorldNameArtBegin(AcWorldNameArt* a) {
    _InterlockedIncrement((long volatile*)&a->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_WorldNameArtEnd(AcWorldNameArt* a) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&a->seq); // odd -> even
}
static inline void AcBridge_WorldNameAckBegin(AcWorldNameAck* a) {
    _InterlockedIncrement((long volatile*)&a->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_WorldNameAckEnd(AcWorldNameAck* a) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&a->seq); // odd -> even
}

// Writer (bridge): action-bar seqlock (v33, ADR 0013 A1). The render-thread
// producer gathers into private POD scratch first, then copies the complete
// payload between Begin/End only when it changed.
static inline void AcBridge_ActionBarBegin(AcActionBar* a) {
    _InterlockedIncrement((long volatile*)&a->seq); // even -> odd
    _ReadWriteBarrier();                            // payload after seq
}
static inline void AcBridge_ActionBarEnd(AcActionBar* a) {
    _ReadWriteBarrier();                            // payload before seq
    _InterlockedIncrement((long volatile*)&a->seq); // odd -> even
}

// Writer (bridge): UI-event ring append (v28, ADR 0013). Same contract as the script-event ring:
// fill the slot at seq % MAX FIRST, then publish by incrementing seq (release). Single writer --
// the notification hooks capture into a bridge-local ring on the client's game thread, and this
// shared-ring append runs on the render-thread publish/drain tick (AcBridge_PublishUiEvents), so
// the store + barrier + increment is all the ordering the ring needs.
static inline void AcBridge_UiEventsPush(AcUiEvents* r, const AcUiEvent* ev) {
    uint32_t slot = r->seq % AC_BRIDGE_MAX_UI_EVENTS;
    r->events[slot] = *ev;
    _ReadWriteBarrier();                            // slot payload before the seq publish
    _InterlockedIncrement((long volatile*)&r->seq); // publish [.. , seq)
}
#endif // __cplusplus && _WIN32

#endif // AC_BRIDGE_PROTOCOL_H
