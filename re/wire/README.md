# re/wire -- game-message specifications for the native client core

Behavioural specifications of the game messages the retail client receives and sends,
written from the retail client's own unpack and dispatch routines (ADR 0059 section 7:
specification first, implementation from the notes and the tests). The native core's
decoders (`ue/Plugins/AcBridge/Source/AcClientCore/Private/AcCore/`) implement these notes; its
tests build their byte fixtures from them.

Every layout is little-endian and gives the retail routine (VA in the 2015 build) it was
read from. A layout is read from the routine's disassembly; where another reading of it (a
Ghidra listing, a reference note) disagrees, the disassembly wins and the note says so. Where retail does something odd (skips bytes, ignores a field, reads
without a bounds check), the note records what retail does and what the core does, so a
deliberate difference is named where it is made.

The player backend defaults to native for lobby and launcher logins. The
closed inbound audit covers 194 retail dispatch opcodes. The closed outbound
audit gives dispositions for 157 GameAction IDs and 14 top-level messages, with five
legacy movement sends still explicitly unverified. The local-command audit
separately inventories 130 registered names and tracks the remaining gaps.
The [bridge protocol](../../shared/include/ac_bridge_protocol.h) is v195,
including retail window visibility and live chat opacity.

| Note | Covers |
|---|---|
| [decal-observer.md](decal-observer.md) | Raw-ring delivery of F7C8 and F7DF and the corresponding Decal callback trace |
| [decal-typed-inbound-events.md](decal-typed-inbound-events.md) | Native typed `IMessage` layouts for inbound F7B0 game events, checked against the installed Adapter |
| [decal-classic-views.md](decal-classic-views.md) | Classic plugin launcher, view activation, controls, input and native overlay composition |
| [native-decal-actions.md](native-decal-actions.md) | Load Decal at character select and world entry, ThwargFilter roster entry, native requests and results, selection, chat delivery, and compacted replay after a ring wrap |
| [native-command-endpoint.md](native-command-endpoint.md) | The local pipe every native session opens, with or without Decal, through which a tool submits a typed line (the release rehearsal's teleports) |
| [decal-appraisal.md](decal-appraisal.md) | VTank Items Add equipable slots, Decal caller references, and appraisal data and callbacks |
| [decal-character-enchantments.md](decal-character-enchantments.md) | Decal CharacterStats enchantment order, indexed lookup, live registry updates and countdowns |
| [decal-selected-stack-count.md](decal-selected-stack-count.md) | Decal's local selected count, reset on selection change, maximum stack size and VTank's UseItem path |
| [decal-physics-projection.md](decal-physics-projection.md) | Decal actor physics pointers, live cell and origin, distance, actor lifetime and the sidecar's local-player physics projection |
| [native-decal-skill-receiver.md](native-decal-skill-receiver.md) | Sidecar-owned player receiver for VTank raw and effective skill queries, with token invalidation on session reset |
| [transport.md](transport.md) | UDP framing, checksums, ISAAC, fragments, reassembly, reliability, acknowledgment coalescing and standalone control timing |
| [outbound-actions.md](outbound-actions.md) | Client-to-server application queues, the GameAction census, the legacy friends request, and the 2015 support-button redirect |
| [Transport shutdown and reconnect](transport.md#shutdown-and-reconnect) | Client and server close controls, receive timeout, connection iteration changes and the active-character termination notice on orderly ACE restart |
| [Retail local UDP port](transport.md#retail-local-udp-port) | Retail socket bind, local port selection and socket options |
| [Provisional transport ACKs](transport.md#provisional-acknowledgments-during-login) | ACE's sequence-zero acknowledgments during the cookie handshake, and the retail launchers' sequenced-confirmation patch |
| [physics-messages.md](physics-messages.md) | SmartBox physics dispatch, DeleteObject, UpdatePosition, PositionPack, deferred movement, server visual scripts and object sounds |
| [physics-dat.md](physics-dat.md) | DAT container, collision geometry and BSPs, cell placement, terrain heights, and Setup collision shapes |
| [landscape-scenery-collision.md](landscape-scenery-collision.md) | Direct-DAT scenery placement, scale, rotation, slope and road exclusions, and resident collision order |
| [physics-shadow-observations.md](physics-shadow-observations.md) | Stage 3 bridge frames, playback refresh at recorded input edges, SmartBox event order, physics clocks, capture-start state, APSC v1 to v4, and writer leases |
| [physics-shadow-comparison.md](physics-shadow-comparison.md) | Stage 3 live physics comparison: native prediction, population and tolerances, local capture and replay cases |
| [local-player-update.md](local-player-update.md) | Local player movement, the world physics clock and the return from server-controlled movement |
| [local-interpreted-combat.md](local-interpreted-combat.md) | Local server-interpreted combat commands, forward actions, Run-hold changes and sticky targets |
| [remote-locomotion.md](remote-locomotion.md) | Remote movement, resolved target poses, style and action dispatch, stop completion, and walkability edges |
| [patrol-startup-movement.md](patrol-startup-movement.md) | Replay startup for an already resident actor following an accepted MoveToPosition waypoint |
| [missile-physics.md](missile-physics.md) | Missile entry, flight clock, first impact, collision scale from launch scripts, and the publication timing boundary |
| [create-object.md](create-object.md) | CreateObject (0xF745), including ObjDesc, PhysicsDesc and PublicWeenieDesc |
| [shadow-state.md](shadow-state.md) | UpdateObject, private quality updates and equal-stamp skill fields, and inventory, magic, friends and titles projection |
| [stored-state-shadow.md](stored-state-shadow.md) | Stage 1 housing, books, contracts, fellowship and allegiance comparison fields and sampling limits |
| [native-world-publication.md](native-world-publication.md) | Native session model, in-process world frames with palettes and part-specific texture remaps, and startup diagnostics |
| [native-object-palettes.md](native-object-palettes.md) | ObjDesc palette composition, per-part palette matching and publication, and local worn-material provenance |
| [native-held-objects.md](native-held-objects.md) | Setup holding locations, child placement fallback, local and remote world poses, paired attachments and held-item lifecycle |
| [world-overlay-anchors.md](world-overlay-anchors.md) | Stable primary-mesh reference bounds for Remastered nameplates and world combat text on both backends |
| [native-fixture-state.md](native-fixture-state.md) | Native fixture light registration, timed light hooks and static placement from pose stability |
| [native-region-lighting.md](native-region-lighting.md) | Region DAT and synchronized lighting, weather and sky, persistent /day lighting, Original View fog and cloud light, and capture holds for day group, phase and cloud UV |
| [admin-environs.md](admin-environs.md) | AdminEnvirons (0xEA60): the server's fog, light and sky blend, and its sounds |
| [game-time.md](game-time.md) | Server-synced game clock, region calendar records, and date and time-of-day formatting for the World map |
| [native-region-sky.md](native-region-sky.md) | Region sky-object schedules and keyframe replacements, native celestial publication, Original View dome and cloud scroll, and scripted sky particles |
| [native-remote-movement.md](native-remote-movement.md) | Native world-frame movement and playback from the shared remote predictor after SmartBox dispatch |
| [character-presentation.md](character-presentation.md) | Retail character source selection, derived UI values, and bridge fallback |
| [character-advancement.md](character-advancement.md) | Raise and train actions, DAT quotes for XP and skill credits, and server-confirmed native spends |
| [inventory-presentation.md](inventory-presentation.md) | Retail inventory source, UI projection, and bridge transaction metadata |
| [commerce-presentation.md](commerce-presentation.md) | Retail Vendor and Trade projections, item display names, action metadata and bridge fallback |
| [login-messages.md](login-messages.md) | Pre-world roster, guarded native character deletion and server-confirmed restore, world info, friends, MOTD, world entry and DAT negotiation |
| [account-notices.md](account-notices.md) | Account boot, ban and subscription messages, retained native lobby reasons and silent subscription handling |
| [character-creation.md](character-creation.md) | CharGen, skill and clothing tables, custom profession fitting, CharacterCreate (0xF656), and the native first-character lifecycle |
| [original-view-character-creation.md](original-view-character-creation.md) | Installed creator pages, stock navigation and confirmation behavior, and shared native draft presentation |
| [first-light.md](first-light.md) | Standalone and Unreal login queues, DAT negotiation, initial entry readiness, character creation and logoff |
| [UE native login](first-light.md#native-session-in-unreal) | Patch-free roster, player and containment readiness before LoginComplete, and graceful disconnect in Unreal |
| [native-launcher-login.md](native-launcher-login.md) | Native-by-default launcher arguments, one-shot private login pipe, optional roster selection, and the explicit retail override |
| [first-light-messages.md](first-light-messages.md) | CreatePlayer, private integer quality updates, character titles and chat room IDs |
| [quality-deltas.md](quality-deltas.md) | Public and private quality updates and removals, wire layouts and stamps, and native state application |
| [title-actions.md](title-actions.md) | Outbound SetDisplayCharacterTitle request and server confirmation of native title selections |
| [title-presentation.md](title-presentation.md) | Retail Titles source selection and mailbox generation pairing |
| [motion-messages.md](motion-messages.md) | UpdateMotion (0xF74C), position plus movement (0xF619), MovementData including MoveTo and TurnTo parameters, MoveToState, AutonomousPosition and both Jump actions |
| [move-to.md](move-to.md) | MoveTo and TurnTo command selection, arrival and final turns, steering, and target-owned notification cadence |
| [motion-interpretation.md](motion-interpretation.md) | Raw movement lane adjustment, hold-run and the player run rate |
| [motion-tables.md](motion-tables.md) | MotionTable DAT records, style and cycle links, action selection, and modifiers |
| [animation-sequence.md](animation-sequence.md) | Animation DAT records, signed cursor advance, native sound hooks, motion completion, and part fades that publish object NoDraw |
| [animation-playback-phase.md](animation-playback-phase.md) | World-entry cursor, compact motion lookup, clip transitions, and playback clock |
| [object-update.md](object-update.md) | Per-object motion, inertial integration, contact, remote correction, and sticky and distance constraints |
| [Collision feedback](object-update.md#collision-feedback) | Per-object sweep feedback, inertial response, and stationary-fall recovery |
| [destination-placement.md](destination-placement.md) | Resident landcell and EnvCell lookup, snap and teleport clearance, destination contact and walkability |
| [force-placement.md](force-placement.md) | Hook, storage and corpse classification and force-placement commit after resident destination lookup |
| [lost-cell-placement.md](lost-cell-placement.md) | Direct correction parking, replacement, deletion and reentry on collision residency |
| [sphere-transition.md](sphere-transition.md) | Single-sphere transition through dry terrain and cell BSPs, contact and slope rules, airborne portal recovery and rollback, and UpdatePosition velocity handling |
| [transition-terrain.md](transition-terrain.md) | Shoreline depth, wet contacts, step-down support, and cliff or precipice slides |
| [transition-bodies.md](transition-bodies.md) | Two-sphere moving bodies, collision order and step-down probe depth |
| [transition-portals.md](transition-portals.md) | Building entrances, EnvCell links, and outdoor candidate ordering |
| [transition-objects.md](transition-objects.md) | Static-object BSPs, Setup sphere and cylsphere collision, support, and exclusion of the mover's own resident geometry |
| [resident-object-collision.md](resident-object-collision.md) | DAT and live object residency, placement, eligibility, sampled BSP poses and shadow-list order |
| [native-player-movement.md](native-player-movement.md) | Local input, movement report cadence, jump and server corrections |
| [player-description.md](player-description.md) | PlayerDescription (0xF7B0 / 0x0013), including qualities, skills, spells, options and inventory |
| [PlayerDescription gameplay archive](player-description.md#gameplay-options-archive) | Versioned gameplay properties and the [non-player qualities](player-description.md#body-event-filters-creation-and-pages) carried by PlayerDescription |
| [communication-events.md](communication-events.md) | Speech, tells, group chat and squelch, legacy channel membership and speech, corpse permits, fixed and compound WeenieError text, local help and usage, AFK and emotes, portal-storm cues, and age and birth queries |
| [native-gameplay-input.md](native-gameplay-input.md) | UE gameplay routing, local location readout, chat and recalls, PK Lite and arena commands, Autorun and Stop, server movement takeover, postures and installed text-pose motions |
| [native-selection-keys.md](native-selection-keys.md) | Native keyboard target categories, distance ordering and cycling, last attacker, previous selection and fellowship cycling |
| [turbine-chat.md](turbine-chat.md) | Turbine Chat room IDs and membership, option changes, sends, broadcasts, receipts and refusals |
| [inventory-events.md](inventory-events.md) | Inventory, containers, vendor, salvage and trade events and actions, including partial-stack wield, bare Remove Item and Set Stack Size |
| [Inventory projection](shadow-state.md#inventory-trade-and-magic-projection) | Item ownership and placement used by the stored-state source switch |
| [native-inventory-actions.md](native-inventory-actions.md) | Retail pre-send checks and native world use, inventory transfers, house-hook furnishing placement and command completion |
| [item-inscription-actions.md](item-inscription-actions.md) | Native inscription writes and clearing from current appraisal and scribe authority, stock queue-3 encoding, and server re-appraisal |
| [native-external-container.md](native-external-container.md) | Native external container publication, transfer authorization, and open and close lifecycle |
| [native-combat-actions.md](native-combat-actions.md) | Native combat mode and manual attacks: retail mode, weapon, target, motion and attack power checks |
| [native-casting-actions.md](native-casting-actions.md) | Native learned-spell, formula, component and target checks |
| [native-vendor-trade-actions.md](native-vendor-trade-actions.md) | Native vendor quotes and orders, secure trade checks including world Use on a player, and server completion |
| [component-restock.md](component-restock.md) | Native vendor staging from persisted spellbook component targets, category and price limits, and clearing desired counts |
| [crafting.md](crafting.md) | Retail crafting targeting, salvage staging and submission, and tinkering confirmation |
| [chess.md](chess.md) | Chess wire messages, board rules, pending moves and game results |
| [social-actions.md](social-actions.md) | Fellowship, friends and allegiance actions, member/profile queries, hometown and house access, locks and approved vassals, ban lists and edits, and chat gag/ungag/kick |
| [player-state-actions.md](player-state-actions.md) | Outbound character options, shortcuts, spell favorites and deletion, live spellbook filters, and desired component levels by weenie class |
| [native-player-state-routing.md](native-player-state-routing.md) | Native Unreal routing for options, shortcuts and spellbook actions, plus the retail Settings projection |
| [native-crafting-chess-social.md](native-crafting-chess-social.md) | Native crafting, chess and social window routing and state projections, including native chess feedback |
| [spell-rules.md](spell-rules.md) | Spell and component DAT tables, formula variants and retail taper seed publication, target eligibility and Cast preflight, and mana and range appraisal |
| [magic-combat-events.md](magic-combat-events.md) | Spellbook and enchantment events, native hit and spell feedback, health queries, and outbound cast and attack actions |
| [selection-vital-queries.md](selection-vital-queries.md) | Selection health and owned-item mana requests and replies, native stop and restart rules, and toolbar publication |
| [qualities.md](qualities.md) | Enchantment state, stacking, vitae, cooldowns, attributes, vitals, skills and burden |
| [magic-presentation.md](magic-presentation.md) | Retail Magic and Action Bar core projections, favorite order, timing and bridge metadata |
| [confirmation-events.md](confirmation-events.md) | Confirmation requests, completion notices and yes/no responses |
| [native-server-dialogs.md](native-server-dialogs.md) | Native server popups and confirmations, and client-owned questions |
| [social-events.md](social-events.md) | Allegiance profiles, fellowship roster, member and departure events, and client-side even XP split recalculation |
| [native-social-roster.md](native-social-roster.md) | Native Allegiance rank titles and weighted Fellowship XP shares |
| [allegiance-presentation.md](allegiance-presentation.md) | Retail Allegiance hierarchy, action generations, presentation metadata and fallback |
| [fellowship-presentation.md](fellowship-presentation.md) | Retail Fellowship source selection, roster order, XP shares and action context |
| [friends-presentation.md](friends-presentation.md) | Retail Friends list source selection, generation pairing and action envelope |
| [contract-tracker-events.md](contract-tracker-events.md) | Contract tracker tables and incremental updates, native Abandon and v194 repeatability publication |
| [contract-presentation.md](contract-presentation.md) | Retail Contracts projection, catalog, client time and action metadata |
| [title-updates.md](title-updates.md) | Earned and displayed character title updates (0x002B) |
| [book-events.md](book-events.md) | Book contents, page data, and add and delete page responses, including the first page of an empty writable book |
| [book-actions.md](book-actions.md) | Outbound book contents, page data, modify, add and delete requests |
| [book-presentation.md](book-presentation.md) | Retail Books projection and fallback, native page requests and edits, and reply ownership across openings |
| [ui-book.md](ui-book.md) | Retail Book layout, page arrows and menu, blank-page rules and draft saves |
| [housing-events.md](housing-events.md) | House status, owned data, marker profiles, maintenance and access updates, and available-houses replies |
| [housing-actions.md](housing-actions.md) | House, marker and available-houses queries, payments, ownership, guest and all-guest storage grants, hook, boot, recall and abandonment actions |
| [housing-presentation.md](housing-presentation.md) | Retail Housing projections and native marker sessions, range checks, purchase and maintenance completion |
| [barber-events.md](barber-events.md) | Barber session lifecycle, appearance selection and application |
| [routine-callbacks.md](routine-callbacks.md) | IdentifyObject and appraisal profiles, silent AppraiseDone, item mana, ReturnPing, the retail-ignored 0x01C8 event, and appearance updates |
| [ui-layout-dat.md](ui-layout-dat.md) | UI layout, state, element, property and media DAT records, and bitmap font records |
| [ui-layout-state.md](ui-layout-state.md) | Gameplay window geometry, kept visibility, global chat opacity, UI lock, character saves, local layout commands and files, and per-window chat filter publication |
| [ui-art.md](ui-art.md) | UI element images, blit modes, bitmap fonts and glyph drawing |
| [ui-panels.md](ui-panels.md) | UI descriptor resolution, anchoring, draw order, template children, default-state button ghosting, multiline labels, and shared panels pages |
| [ui-options.md](ui-options.md) | Installed Options shell, F11, Gameplay buttons, and the stock Help/browser boundary |
| [ui-options-character.md](ui-options-character.md) | Character option rows, shared player-option authority, preview, Apply, Reset and Defaults, and unsupported rows |
| [ui-options-chat-config.md](ui-options-chat-config.md) | Chat filter masks, global opacity and login application, Config setting mappings and sound categories, and native backend support for the pending hosted tabs |
| [ui-strings.md](ui-strings.md) | UI string-table IDs, records, enum maps, count choices and line breaks in Character Information |
| [ui-items.md](ui-items.md) | Retail item icons (backdrop, underlay, icon, overlay, effect art) and item lists (slot templates, slot states and meters, list-box grid) |
| [ui-input.md](ui-input.md) | Retail UI pointer entry and capture, button and scrollbar input, item-slot drag marks and hover |
| [ui-paperdoll.md](ui-paperdoll.md) | The retail Inventory paper doll: cloned player and pose, per-heritage camera, lighting, drawing over the window art, Slots toggle, selection flash, clicks and drops |
| [ui-radar.md](ui-radar.md) | Retail radar geometry, compass, fog, blips, relation and threat precedence, and shared tooltip timing |
| [ui-chat.md](ui-chat.md) | Main and floating chat, Tab and floating-window keys, source-view /clear and popup /title, per-window filters, retained logs, timestamps, links, selection, fade and font-size rewrap |
| [ui-toolbar.md](ui-toolbar.md) | Retail toolbar, item-shortcut creation keys, shortcut drags and cooldowns, stack split key, slider and typing, split drops, target modes, and health and mana meters |
| [ui-tooltips.md](ui-tooltips.md) | Retail tooltip templates, timing and placement, item stack plurals, paper-doll hints, Cast help and hosted world hover names |
| [ui-screen-notices.md](ui-screen-notices.md) | Hosted transient screen notices, chat routing, row layout, stacking, expiry and layer order |
| [ui-item-cooldowns.md](ui-item-cooldowns.md) | Retail item cooldown stages and overlays on shortcuts, Inventory, loot, vendor sell, trade, Salvage and Slumlord slots |
| [ui-target-modes.md](ui-target-modes.md) | Retail use, examine and targeted-use mode entry, picks and cancellation, including native appraisal and spell examination |
| [ui-combat-panel.md](ui-combat-panel.md) | Retail combat controls and power bar, spell-list scrolling, formula tiers for spell icon backdrops, held-caster endowment and shared Cast eligibility |
| [ui-examination.md](ui-examination.md) | Retail floating examination window, appraisal and selection routing, and hosted item, creature, character and spell pages, including spell range and tapers |
| [ui-vitals.md](ui-vitals.md) | Retail stacked and side-by-side vitals, meters and labels, and the live swap on player option 19 with separate saved placement |
| [ui-indicators.md](ui-indicators.md) | Retail burden, vitae, effects, mini-game and link indicators, native burden and link samples, Game Center hide action and the logoff question |
| [ui-effects.md](ui-effects.md) | Beneficial and harmful spell pages, indicator states, icons, countdowns, selection and page restoration |
| [ui-minigame.md](ui-minigame.md) | Hosted Game Center chess, seat-oriented boards, pending move selection, Resign and Stalemate, and native chat and screen feedback |
| [ui-map.md](ui-map.md) | Hosted World Map, 53 town hot spots, date and time, coordinates, player and house markers, house tooltip, and the House ownership and maintenance report |
| [ui-journal.md](ui-journal.md) | Hosted Contracts, Journal and Page List tabs, contract status and Abandon, and retail's per-world and per-character journal file |
| [ui-character-pages.md](ui-character-pages.md) | Character Information, native reports, Attributes, Skills, Titles and PK status, and the Experience header's XP, level-cap meter and live Luminance |
| [ui-social.md](ui-social.md) | Retail Social tabs and roster and action routing for hosted Allegiance, Fellowship, Friends and Squelch |
| [ui-spellbook.md](ui-spellbook.md) | Retail Spellbook layout, filters, selection, favorites and deletion, F5/F6 tab toggles, and Components totals and keyboard handling for buy-to edits |
| [ui-env-panel.md](ui-env-panel.md) | Retail environment window page selection for loot, vendor, trade, Salvage and Slumlord, and loot list behavior |
| [ui-vendor.md](ui-vendor.md) | Retail vendor tabs, item lists, buying, selling and close confirmation |
| [ui-trade.md](ui-trade.md) | Retail secure trade lists, acceptance, window lifecycle and completion notices |
| [ui-salvage.md](ui-salvage.md) | Retail Salvage layout, item and pack drag staging, and destructive-action confirmation |
| [ui-slumlord.md](ui-slumlord.md) | Retail Slumlord tabs, property terms, payment staging and purchase and maintenance confirmation |
| [ui-dialogs.md](ui-dialogs.md) | Retail popup and confirmation templates, placement and responses |
| [ui-barber.md](ui-barber.md) | Retail barber layout, appearance swatches, rotation and preview camera |
| [original-view-rendering.md](original-view-rendering.md) | Outdoor render states, lighting and fog, scenery clip-map culling, buildings and doors, indexed mips and BC1 endpoint precision, and run-time DAT terrain tiles |
| [original-view-coarse-terrain.md](original-view-coarse-terrain.md) | Retail outer-landblock terrain strides, transition edges and surface compositing |
| [original-view-terrain-extent.md](original-view-terrain-extent.md) | Retail draw-distance preference, terrain extent, native fallback and terrain cache |
| [original-view-camera.md](original-view-camera.md) | Native follow, in-head and overhead camera poses, sweep, retail aspect-adjusted lens, and held alternate-camera keys |
| [original-view-sky-backdrop.md](original-view-sky-backdrop.md) | Sky dome, scene-lit stars, moving clouds and scheduled rain blending, installed sky archive, draw checkpoints and UV precision |
| [original-view-indoor.md](original-view-indoor.md) | Indoor cell geometry, portal views and particles, live fixtures through outdoor openings, static room glows, draw order, shell image detail (the dual-image ImgTex selector and runtime archive convention), shell texture, UV, mip and sampler rules, environment ambient, enclosed-cell fog and ambient transitions, local lighting and outdoor transitions |
| [original-view-entities.md](original-view-entities.md) | Retail entity poses, visibility, surfaces, palettes, lighting and degrade selection, plus native parts, appearance, room registration and paper-doll inputs |
| [original-view-particles.md](original-view-particles.md) | Scripted sky and deferred world particle passes, capture and draw states, the native render policy, and static-cell and live fixture programs |
