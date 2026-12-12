# Mattekar settings catalog

The ownership catalog for ADR 0021 settings. It records the player-facing settings, the
panel-local state owned elsewhere, the complete hidden-client `PlayerOption` inventory,
and the authoring controls that must not become player settings by reflection.

## Terms

- **Machine** means this Windows user and Mattekar installation. It is local only.
- **Account** means one server endpoint plus account identity on this installation.
  It is an opaque local section selected by `MATTEKAR_ACCOUNT_SCOPE`; it has no cloud
  or roaming behavior.
- **Character** means the authoritative in-world player identity. Gameplay options
  are read from and written to the hidden client/server, not copied into a local ini.
- **Preview** changes runtime presentation while the draft is open and restores the
  baseline on Cancel.
- **Apply** changes only after the player presses Apply.
- **Confirm** previews a display mode and resolution, then requires positive Keep
  confirmation within 15 seconds or reverts.
- **Reconstruct** means existing runtime objects or mappings must be rebuilt after
  the committed value changes. It does not mean an application restart.

`MattekarUser.ini` below means the generated local user file established from
`Config/DefaultMattekarUser.ini`. `GameUserSettings.ini` is exclusively the engine
video/scalability store.

Loading a current profile inherits missing additive settings from the shipped defaults
without republishing the pair. Startup publication is reserved for schema migration,
legacy-section migration, or repairs; an untouched profile retains its exact bytes.

## Player-facing local settings

| Stable id | Label | Authority and durable owner | Scope | Default and validation | Apply and runtime lifecycle |
|---|---|---|---|---|---|
| `display.mode` | Display Mode | Unreal, `GameUserSettings.ini` | Machine | Windowed Fullscreen; supported Unreal window modes | Confirm; live viewport change |
| `display.resolution` | Resolution | Unreal, `GameUserSettings.ini` | Machine | Desktop resolution; enumerate valid modes for selected display | Confirm; live viewport change |
| `display.vsync` | VSync | Unreal, `GameUserSettings.ini` | Machine | Off; boolean | Apply; live CVar sink |
| `display.frame_limit` | Frame Rate Limit | Unreal, `GameUserSettings.ini` | Machine | 0 (unlimited); 0 or 10-240 whole FPS. A loading hold keeps the limit and scales its per-frame work by it (ADR 0014 B) | Apply; live CVar sink |
| `display.background_frame_limit` | Background Frame Rate Limit | Mattekar, `GameUserSettings.ini` (`UMattekarGameUserSettings`) | Machine | 0 (off); 0 or 10-240 whole FPS. Only lowers the rate: a Frame Rate Limit below it still wins | Apply; live CVar sink, republished when the application gains or loses focus |
| `display.resolution_scale` | Resolution Scale | Unreal scalability in `GameUserSettings.ini` | Machine | Engine/project default; 25-100 percent and clamped by Unreal. Overall Quality moves it to the tier's upscaler quality mode (ADR 0042); moving it afterwards is a free override | Apply; live scalability update; the active upscaler reads it (DLSS directly, FSR snapped to its nearest mode) |
| `graphics.upscaler` | Upscaler | Mattekar, `MattekarUser.ini` | Machine | Auto; Auto/DLSS/FSR/TSR. Auto and an unavailable vendor resolve DLSS -> FSR -> TSR by what this machine supports; the row's value names the resolution | Apply (no preview: switching reconstructors resets temporal history); `AcUpscalerPolicy` drives `r.NGX.DLSS.Enable` / `r.FidelityFX.FSR.Enabled` + `QualityMode`, exactly one active |
| `graphics.frame_generation` | Frame Generation | Mattekar, `MattekarUser.ini` (`DlssFrameGeneration` and `FsrFrameGeneration`, one level per vendor) | Machine | Off. Under DLSS: Off/2x/3x/4x, cycling only the levels the driver reports (a stored higher level resolves to the highest available); under FSR: Off/On; under TSR the row is disabled ("Requires DLSS or FSR"), as it is where the vendor's generator cannot run ("Not supported on this GPU") and in the editor process, where neither generator runs ("Not available in the editor") | Apply (no preview); `AcUpscalerPolicy` drives `r.Streamline.DLSSG.Enable` + `FramesToGenerate` or `r.FidelityFX.FI.Enabled`, at most one active and matching the upscaler. While DLSS-FG runs Low Latency reads "Forced by Frame Generation" and, where the driver cannot present DLSS-FG with VSync, the VSync toggle is disabled ("Off (Disabled by Frame Generation)") and `r.VSync` is held off, handed back when frame generation stops |
| `graphics.low_latency` | Low Latency | Mattekar, `MattekarUser.ini` | Machine | On; Off/On/On+Boost. NVIDIA Reflex; the value says when this GPU has none. Off is not offered while DLSS Frame Generation runs (Streamline keeps Reflex on); the row then cycles On/Boost | Apply; `UStreamlineLibraryReflex::SetReflexMode` through reflection where supported, otherwise a no-op |
| `graphics.preset` | Overall Quality | Unreal plus Mattekar typed adapters | Machine | High; Low/Medium/High/Ultra/Custom | Apply; reconstruct affected presentation owners |
| `graphics.landscape` | Land Distance | Unreal scalability (Landscape; `ac.TerrainRadius` / `ac.FarTerrainRadius` per tier) | Machine | Engine High tier; 0-3 | Apply; the streamed window grows or retires its outer ring live, and the far terrain follows |
| `graphics.view_distance` | Ground Detail Distance | Unreal scalability (View Distance) | Machine | Engine High tier; 0-3 | Apply; live/reconstruct through Unreal. How far grass, stones, paving and small scenery draw within the Land Distance window |
| `graphics.anti_aliasing` | Anti-Aliasing | Unreal scalability | Machine | Engine High tier; 0-3 | Apply; live/reconstruct through Unreal |
| `graphics.shadows` | Shadows | Unreal scalability | Machine | Engine High tier; 0-3 | Apply; live/reconstruct through Unreal |
| `graphics.global_illumination` | Global Illumination | Unreal scalability | Machine | Engine High tier; 0-3 | Apply; live/reconstruct through Unreal |
| `graphics.reflections` | Reflections | Unreal scalability | Machine | Engine High tier; 0-3 | Apply; live/reconstruct through Unreal |
| `graphics.post_process` | Post Processing | Unreal scalability | Machine | Engine High tier; 0-3 | Apply; live through Unreal |
| `graphics.textures` | Textures | Unreal scalability | Machine | Engine High tier; 0-3 | Apply; live streaming-policy update |
| `graphics.effects` | Effects | Unreal scalability | Machine | Engine High tier; 0-3 | Apply; reconstruct affected effects |
| `graphics.foliage` | Foliage | Unreal scalability | Machine | Engine High tier; 0-3 | Apply; reconstruct affected foliage |
| `graphics.shading` | Shading | Unreal scalability | Machine | Engine High tier; 0-3 | Apply; live/reconstruct through Unreal |
| `graphics.weather_effects` | Weather Effects | Mattekar, `MattekarUser.ini` | Machine | High; Off/Low/High/Ultra | Apply; reconstruct weather emitters and caches |
| `graphics.surface_detail` | Surface Detail | Mattekar, `MattekarUser.ini` | Machine | On; Off/On | Apply; Off keeps atmospheric weather and releases surface-response resources |
| `graphics.biome_dressing` | Biome Dressing | Mattekar, `MattekarUser.ini` (`BiomeDressingQuality`) | Machine | High; Off/Low/Medium/High/Ultra | Apply; Off releases added dressing |
| `graphics.character_detail` | Character Detail | Mattekar, `MattekarUser.ini` (`CharacterDetail`) | Machine | High; Low/Medium/High/Ultra, set by Overall Quality's tier. A profile written before the key existed takes its committed Overall Quality's tier (High when Custom); an invalid value repairs the same way | Apply; `UAcCharacterLodDomain` takes it: the triangle budget, step-down distances and LOD floor relax for creatures, players and NPCs (#4534) |
| `graphics.water_quality` | (none; no row of its own) | Mattekar, `MattekarUser.ini` (`WaterQuality`) | Machine | High; Low/Medium/High/Ultra, set by Overall Quality's tier | Apply; `UAcWaterDomain` takes it with the preset |
| `graphics.auto_exposure` | Auto Exposure | Mattekar, `MattekarUser.ini` (`bAutoExposureEnabled`) | Machine | On; Off/On. A profile written before the key existed reads On. Independent of the preset and presentation profile | Apply; the ADR 0041 lighting controller switches between bounded Histogram exposure and manual day/night exposure |
| `graphics.depth_of_field` | Depth of field | Mattekar, `MattekarUser.ini` (`bDepthOfFieldEnabled`) | Machine | On; Off/On. A profile written before the key existed reads On. Independent of the preset and presentation profile | Apply; the follow camera softens only the far distance, past the full-detail ground: half blur at the Land Distance window's edge ahead (about 1-1.6 km) on Medium/High and twice that on Ultra, at most 3 px (Low turns the engine's depth of field off). A cinematic path adds a lens focused on the player. First person is always sharp. `ac.DofBlurKm` / `ac.DofBlurRadius` override the tier for tuning |
| `graphics.brightness` | Brightness | Mattekar, `MattekarUser.ini` (`BrightnessEV`) | Machine | 0.00; -1.00 to +1.00 stops. A profile written before the key existed reads 0. Independent of the preset and presentation profile | Previews while the slider moves; Apply commits. A scene exposure offset after every zone, weather and time-of-day term (docs/auto-exposure.md "Brightness") |
| `graphics.night_mode` | Night | Mattekar, `MattekarUser.ini` (`NightMode`) | Machine | Moody; Moody/Bright. A profile written before the key existed reads Moody. Independent of the preset and presentation profile | Previews; Apply commits. A preset over the night cvars at the game-override layer (docs/auto-exposure.md "Night mode") |
| `graphics.dungeon_mode` | Dungeons | Mattekar, `MattekarUser.ini` (`DungeonMode`) | Machine | Moody; Moody/Bright. A profile written before the key existed reads Moody. Independent of the preset and presentation profile | Previews; Apply commits. A preset over the dungeon-only lighting and exposure cvars at the game-override layer; outdoors unchanged (docs/auto-exposure.md "Dungeon mode") |
| `graphics.brightness_calibrated` | (none; the first-run calibration) | Mattekar, `MattekarUser.ini` (`bBrightnessCalibrated`) | Machine | False; set by Continue or Skip on the brightness calibration at character select. A profile written before the key existed reads False and is offered it. Kept by Reset to defaults | Saved with the answer through Apply (docs/auto-exposure.md "First-run calibration") |
| `controls.keybind_preset_chosen` | (none; the first-run keybind prompt, #3699) | Mattekar, `MattekarUser.ini` (`bKeybindPresetChosen`) | Machine | False; set by any answer to the keybind prompt at character select (Modern, Classic, Keep current, or Escape). Offered after the brightness calibration. Kept by Reset to defaults | Saved with the answer through Apply |
| `controls.default_keybind_preset` | (none; the first-run keybind prompt, #3699) | Mattekar, `MattekarUser.ini` (`DefaultKeybindPreset`: 0 Modern, 1 Classic) | Machine | Modern; the prompt's Modern or Classic sets it. An account with no bindings saved starts from it, and Reset to defaults puts the bindings back on it. Kept by Reset to defaults | Saved with the answer through Apply |
| `presentation.profile` | Presentation Profile | Derived batch action over the rendition children below; never persisted | Machine action | Remastered; Classic/Restored/Remastered, with Custom derived from mixed children | Apply; named values atomically replace all eight requested children |
| `presentation.world_art` | World Art | Mattekar, `MattekarUser.ini` | Machine | Remastered; Classic/Restored/Remastered | Apply; retained intent, resolved by rendition owners |
| `presentation.characters` | Characters | Mattekar, `MattekarUser.ini` | Machine | Remastered; Classic/Restored/Remastered | Apply; retained intent, resolved by rendition owners |
| `presentation.animation` | Animation | Mattekar, `MattekarUser.ini` | Machine | Remastered; Classic/Restored/Remastered | Apply; retained intent, resolved by rendition owners |
| `presentation.effects` | Effects | Mattekar, `MattekarUser.ini` | Machine | Remastered; Classic/Restored/Remastered | Apply; retained intent, resolved by rendition owners |
| `presentation.interface_art` | Interface Art | Mattekar, `MattekarUser.ini` | Machine | Remastered; Classic/Restored/Remastered | Apply; retained intent, resolved by rendition owners |
| `presentation.audio_sources` | Audio Sources | Mattekar, `MattekarUser.ini` | Machine | Remastered; Classic/Restored/Remastered | Apply; retained intent, independent of audio mix |
| `presentation.environment` | Environment | Mattekar, `MattekarUser.ini` | Machine | Remastered; Classic/Restored/Remastered | Apply; retained intent, resolved by rendition owners |
| `presentation.water` | Water | Mattekar, `MattekarUser.ini` | Machine | Remastered; Classic/Restored/Remastered | Apply; retained intent, resolved by rendition owners |
| `controls.look_horizontal` | Horizontal Look Sensitivity | Mattekar, `MattekarUser.ini` | Machine | 1.0; 0.10-3.00 | Preview; live multiplier |
| `controls.look_vertical` | Vertical Look Sensitivity | Mattekar, `MattekarUser.ini` | Machine | 1.0; 0.10-3.00 | Preview; live multiplier |
| `controls.invert_vertical` | Invert Vertical Look | Mattekar, `MattekarUser.ini` | Machine | Off; boolean | Preview; live multiplier sign |
| `controls.bindings` | Action Bindings | Mattekar account section in `MattekarUser.ini` | Account | Action defaults below; valid non-reserved keys, no conflicts | Apply; input-quiescence sequence then atomic mapping rebuild |
| `interface.ui_scale` | UI Scale | Mattekar, `MattekarUser.ini` | Machine | 1.0; 0.75-1.50 | Preview; reconstruct native layout |
| `interface.hud_layout_locked` | (none; retired) | Mattekar, `MattekarUser.ini` (`bHudLayoutLocked`) | Machine | Kept and saved so a profile round-trips; ignored since ADR 0046 P5-1 (#2304, the user's Q3(a)) | None: the HUD unlocks only in Edit HUD mode (a session state, never saved); `ac.HudLayoutUnlocked` stays as a diagnostic |
| `interface.world_tooltip_anchor` | World Tooltip | Mattekar, `MattekarUser.ini` (`WorldTooltipAnchor`) | Machine | Bottom Right; Bottom Right/At Cursor/Off. A profile written before the key existed reads Bottom Right. Off is retail's ShowTooltips off | Apply; the world tooltip domain (`UAcWorldTooltipDomain`) reads it each frame |
| `interface.item_tooltip_comparison` | Item Comparisons | Mattekar, `MattekarUser.ini` (`bItemTooltipComparison`) | Machine | Off; boolean (the user's call of 2026-11-16: too much for a new player). A profile written before the key existed reads Off. On, an item tooltip ends with its "Compared with" section (what changes against what you wear in its place) | Apply; the item tooltip reads it each time it is built |
| `interface.examine_spell_descriptions` | Examine Spell Descriptions | Mattekar, `MattekarUser.ini` (`ExamineSpellDescriptions`) | Machine | At the End; At the End/Under Each Spell/Off (#7751). A profile written before the key existed reads At the End. Where the target's Examine details put each spell's description: together after the spell list, under each spell, or nowhere | Apply; applies the next time the Details are built (Examine, or a new selection while they are open) |
| `interface.dungeon_map_reveal_all` | Reveal Whole Dungeon Maps | Mattekar, `MattekarUser.ini` (`bDungeonMapRevealAll`) | Machine | Off; boolean (ADR 0058, the user's call of 2026-11-25). A profile written before the key existed reads Off. Off, a dungeon map shows the rooms the character stood in and faint outlines a doorway beyond them; on, every room. Exploration is recorded either way (`Saved/Mattekar/Accounts/<scope>/DungeonMaps/<player-iid>.json`) | Apply; the radar reads it each paint |
| `interface.window_docking` | Window Docking | Mattekar, `MattekarUser.ini` (`bWindowDocking`) | Machine | Off; boolean (docking confused players). A profile written before the key existed reads Off. On, docking works as ADR 0046 P3 describes. Off, a contextual window (loot, Vendor, Crafting, Housing) still opens docked beside the Inventory, but a drag never docks: its title drag detaches it at once (no hold), no Inventory edge is highlighted, a release beside the Inventory does not re-dock it, and the Inventory's drag or resize leaves its docked windows where they are as free windows for the session (not saved). Saved layouts load unchanged and loading writes nothing | Apply; the window manager reads it at each drag |
| `interface.floating_combat_text` | Floating Combat Text | Mattekar, `MattekarUser.ini` (`FloatingCombatText`) | Machine | Both; Both/Outgoing Only/Incoming Only/Off (#2341). A profile written before the key existed reads Both. Outgoing is the numbers you deal (over the target), Incoming the numbers you take (over you; hidden in first person whatever this says). Heal numbers (#2341 S3) follow the same direction | Apply; `UAcFloatingCombatTextDomain` reads it at each spawn, and Off also clears the numbers on screen. The `ac.FloatingCombatText` CVar stays as a diagnostic master switch: 0 hides every number whatever this says |
| `interface.floating_combat_text_misses` | Show Misses | Mattekar, `MattekarUser.ini` (`bFloatingCombatTextMisses`) | Machine | On; boolean (#2341). A profile written before the key existed reads On. Covers every miss-tone number: Evaded and Resisted, over you and over your target (#7374) | Apply; `UAcFloatingCombatTextDomain` reads it at each spawn |
| `interface.floating_combat_text_hide_self_evades` | Hide Your Evades | Mattekar, `MattekarUser.ini` (`bFloatingCombatTextHideSelfEvades`) | Machine | Off; boolean (#2409). A profile written before the key existed reads Off. Hides "Evaded" over you when you evade | Apply; `UAcFloatingCombatTextDomain` reads it at each spawn |
| `interface.floating_combat_text_hide_no_damage_taken` | Hide Zero Damage Taken | Mattekar, `MattekarUser.ini` (`bFloatingCombatTextHideNoDamageTaken`) | Machine | Off; boolean (#2409). A profile written before the key existed reads Off. Hides "0" over you when a hit on you does no damage | Apply; as above |
| `interface.floating_combat_text_hide_self_resists` | Hide Your Resists | Mattekar, `MattekarUser.ini` (`bFloatingCombatTextHideSelfResists`) | Machine | Off; boolean (#2409). A profile written before the key existed reads Off. Hides "Resisted" over you when you fully resist a spell | Apply; as above |
| `interface.floating_combat_text_hide_target_evades` | Hide Target's Evades | Mattekar, `MattekarUser.ini` (`bFloatingCombatTextHideTargetEvades`) | Machine | Off; boolean (#7374). A profile written before the key existed reads Off. Hides "Evaded" over your target when it evades your attack | Apply; as above |
| `interface.floating_combat_text_hide_no_damage_dealt` | Hide Zero Damage Dealt | Mattekar, `MattekarUser.ini` (`bFloatingCombatTextHideNoDamageDealt`) | Machine | Off; boolean (#7374). A profile written before the key existed reads Off. Hides "0" over your target when your hit does no damage | Apply; as above |
| `interface.floating_combat_text_hide_target_resists` | Hide Target's Resists | Mattekar, `MattekarUser.ini` (`bFloatingCombatTextHideTargetResists`) | Machine | Off; boolean (#7374). A profile written before the key existed reads Off. Hides "Resisted" over your target when it resists your spell (the server's "X resists your spell" line) | Apply; as above |
| `interface.nameplate_hostiles` | Hostile Nameplates | Mattekar, `MattekarUser.ini` (`bNameplateHostiles`) | Machine | On; boolean (#2340). A profile written before the key existed reads On. Creatures the client calls attackable (a PK player included) | Apply; `UAcNameplateDomain` reads the nameplate rows each frame. With all three toggles off no plate shows, the selection's included. The `ac.Nameplates` CVar stays as a diagnostic master switch: 0 hides every plate whatever these say |
| `interface.nameplate_players` | Player Nameplates | Mattekar, `MattekarUser.ini` (`bNameplatePlayers`) | Machine | Off; boolean (#2340). A profile written before the key existed reads Off. Players that are not attackable; a fellow counts here whatever its relation | Apply |
| `interface.nameplate_npcs` | NPC Nameplates | Mattekar, `MattekarUser.ini` (`bNameplateNpcs`) | Machine | Off; boolean (#2340). A profile written before the key existed reads Off. Creatures that are neither attackable nor players (vendors, town folk) | Apply |
| `interface.nameplate_visibility` | Nameplate Visibility | Mattekar, `MattekarUser.ini` (`NameplateVisibility`) | Machine | Line of Sight and Hurt; Line of Sight and Hurt/Line of Sight/When Hurt/Always (#2340). A profile written before the key existed reads Line of Sight and Hurt. Line of Sight is a clear camera sight line (`ECC_Camera`, as the use pick's occlusion); Hurt is known health (live, or remembered for 30 s after a deselect) under full. The selected creature always has a plate | Apply |
| `interface.nameplate_distance` | Nameplate Distance | Mattekar, `MattekarUser.ini` (`NameplateDistance`) | Machine | 40 m; 10-100 m in 5 m steps (#2340). A profile written before the key existed reads 40 m. Plates fade over the last quarter (at most 10 m) before it. The client keeps creatures loaded to about 96 m outdoors, so past that only some show | Apply |
| `interface.nameplate_estimated_effects` | Estimated Effects on Nameplates | Mattekar, `MattekarUser.ini` (`NameplateEstimatedEffects`) | Machine | Off; Off/My Casts/All Observed (#2345, Interface's EXPERIMENTAL section, last on the page). A profile written before the key existed reads Off. My Casts shows the spells you cast on a creature as small icons under its plate's bar, timed by the spell's DAT duration from your Magic line (`spell_effects.json` in the Local set; without it nothing shows); All Observed (S2) also shows, dimmed, a guess from each spell effect seen landing on a plated creature (the v134 play-script-type ring: the spell line from the effect, the level from its speed, the shortest candidate when ambiguous; on players only harmful spells) | Apply; `UAcNameplateDomain` reads it each frame (Off clears every estimate) |
| `interface.nameplate_effect_icon_size` | Effect Icon Size | Mattekar, `MattekarUser.ini` (`NameplateEffectIconSize`) | Machine | 100%; 75-200% in 5% steps, a slider (#7818, under Estimated Effects in Interface's EXPERIMENTAL section). A profile written before the key existed reads 100%. Scales the estimated effects' icons under a plate (24 layout units at 100%, rounded to whole units) and the "+N" after them; the plate grows to hold the row, so the name and bar stay clear of it. The non-shipping `ac.NameplateEffectIconPreview <percent>` previews a size for captures without saving it | Apply; `UAcNameplateDomain` reads it each paint |
| `interface.low_health_warning` | Low Health Warning | Mattekar, `MattekarUser.ini` (`bLowHealthWarning`) | Machine | On; boolean (#2400). A profile written before the key existed reads On. A red vignette (`color.negative`) at the screen's edges while your health is under the threshold, stronger as it falls, with a slow pulse under 25% health unless Reduce Environmental Motion is on; off when dead, out of world, in Original View and in the portal tunnel | Apply; `UAcLowHealthWarningDomain` reads it each frame (switched off, the warning fades out) |
| `interface.low_health_warning_threshold` | Low Health Threshold | Mattekar, `MattekarUser.ini` (`LowHealthWarningThreshold`) | Machine | 50%; 25-75% of max health in 5% steps (#2400). A profile written before the key existed reads 50%. The warning starts under it, faint at first, and is full near no health | Apply; read each frame |
| `interface.edit_hud` | Edit HUD | Edit HUD domain (`UAcEditHudDomain`) | Character action | Off (a session state, never saved) | ADR 0046 P5-4: closes Settings (an unapplied change is discarded, as Escape does) and enters Edit HUD mode, as the System Menu's Edit HUD; off out of world |
| `interface.reset_hud_layout` | Reset HUD Layout | Layout-profile store (`UAcUiWindowManager`) | Character action | Authored widget layout | Explicit in-world action, asked first in its row (kit confirmation, "Reset" / "Keep"): the character's profile becomes the game default; out of world it is off and refused ("Enter the world to reset this character's layout.") |
| `interface.revert_layout` | Revert to Account Default | Layout-profile store (`UAcUiWindowManager`) | Character action | Follows the account default | ADR 0046 P5-4: asked first ("Revert" / "Keep"); the character's own profile file is deleted; off while it has none, and out of world ("Enter the world to change this character's layout.") |
| `interface.save_default_layout` | Save as Account Default | Layout-profile store (`UAcUiWindowManager`) | Account action | No account default | ADR 0046 P5-4: asked first ("Save" / "Cancel"); `default.json` becomes the character's resolved layout; off while `default.json` is a newer version's, and out of world |
| `interface.copy_layout` | Copy Layout From | Layout-profile store (`UAcUiWindowManager`) | Character action | (no source) | ADR 0046 P5-4: a dropdown of the account's other characters with a named saved layout, by name ([format](ui/layout-profile-format.md) "Character names"), and Copy Layout From, asked first ("Copy" / "Keep"); the character's file becomes a copy of that character's; off with no other character listed, and out of world |
| `accessibility.reduce_lightning` | Reduce Lightning Flashes | Mattekar, `MattekarUser.ini` | Machine | Off; boolean | Preview; live weather behavior |
| `accessibility.reduce_environmental_motion` | Reduce Environmental Motion | Mattekar, `MattekarUser.ini` | Machine | Off; boolean | Preview; caps continuous motion after rendition and quality resolution, and stops the low-health warning's pulse (#2400) |
| `accessibility.text_scale` | Text Scale | Mattekar, `MattekarUser.ini` | Machine | 1.0; 0.75-1.50 | Preview; reconstruct native text/layout |
| `accessibility.cursor_size` | Cursor Size | Mattekar, `MattekarUser.ini` (`CursorSizePercent`) | Machine | 100%; 100/125/150/200 percent (a stored value snaps to the nearest). The shipped ini carries no key, so a profile without one reads the class default, 100 | Preview; `UMattekarCursorSubsystem` rescales Mattekar's cursors. Original View keeps the client's native size |
| `accessibility.high_contrast` | High-Contrast UI | Mattekar, `MattekarUser.ini` | Machine | Off; boolean | Preview; reconstruct shared style brushes |
| `accessibility.mono_audio` | Mono Audio | Mattekar, `MattekarUser.ini` (`bMonoDownmix`) | Machine | Off; boolean | Preview; folds every Mattekar audio bus to mono, output kept on all speakers, Original View included |
| `accessibility.reduced_audio_dynamics` | Reduced Audio Dynamics | Mattekar, `MattekarUser.ini` (`bReducedDynamics`) | Machine | Off; boolean | Preview; narrows the level difference between quiet cues and loud peaks on every bus |
| `audio.mattekar_effects` | Master Volume | Mattekar, `MattekarUser.ini` (`MattekarEffectsVolume`) | Machine | 1.0; 0.0-1.0; the parent of every bus, Music and Original View included | Preview; live sound-mix override |
| `audio.world` | World Volume | Mattekar, `MattekarUser.ini` (`WorldVolume`) | Machine | 1.0; 0.0-1.0 in 0.05 steps, a child of Master Volume | Preview; live sound-mix override |
| `audio.ambience` | Ambience Volume | Mattekar, `MattekarUser.ini` (`AmbienceVolume`) | Machine | 0.25; 0.0-1.0 in 0.05 steps, a child of Master Volume | Preview; live sound-mix override |
| `audio.weather` | Weather Volume | Mattekar, `MattekarUser.ini` (`WeatherVolume`) | Machine | 1.0; 0.0-1.0 in 0.05 steps, a child of Master Volume | Preview; live sound-mix override |
| `audio.interface` | Interface Volume | Mattekar, `MattekarUser.ini` (`InterfaceVolume`) | Machine | 1.0; 0.0-1.0 in 0.05 steps, a child of Master Volume | Preview; live sound-mix override |
| `audio.music` | Music Volume | Mattekar, `MattekarUser.ini` (`MusicVolume`) | Machine | 1.0; 0.0-1.0 in 0.05 steps, a child of Master Volume (0 is silence) | Preview; live sound-mix override |
| `audio.fidelity` | Audio Fidelity | Mattekar, `MattekarUser.ini` (`AudioFidelity`) | Machine | Modern; Modern/Faithful (ADR 0025). `ac.audio.Faithful` stays a diagnostic override | Preview; `UAcAudioDomain` switches emitter placement and voice limits |
| `audio.headphones` | Headphones (3D Audio) | Mattekar, `MattekarUser.ini` (`bHeadphones3D`) | Machine | Off; boolean (#1570). A profile written before the key existed reads Off. Modern fidelity only. `ac.audio.Headphones3D` stays a diagnostic override | Preview; binaural (HRTF) placement on the World bus |
| `gameplay.modern.local_player_smoothing` | Smooth Own Movement | Mattekar, `MattekarUser.ini` (`Modern.LocalPlayerSmoothing`) | Machine | On; check box (ADR 0060): ticked is Modern, and Original View is always Faithful. Native backend only | Apply; live, read every frame by the object mirror: ticked draws the native local player 45 ms behind its ~30 Hz sim steps, interpolated; clear holds each step as retail does |
| `gameplay.modern.landing_ease` | Ease Landings | Mattekar, `MattekarUser.ini` (`Modern.LandingEase`) | Machine | On; check box (ADR 0060), Faithful in Original View. Native backend only, and only while Smooth Own Movement is ticked | Apply; live. For 0.25 s after a fall over 5 m/s is stopped or turned (a landing, the bounce off a slope), ticked draws the native local player's ground position following Smooth Own Movement's path with the gap decaying and its speed limited to 1.25x its recent speed (at least 11 m/s), at most 80 cm behind; height follows the path exactly. No added delay; teleports and hitches over 0.5 s cut, and a stalled simulation holds the ease where it is until the simulation resumes. The simulation and everything sent stay retail's (#7283) |
| `gameplay.modern.sticky_melee_ease` | Smooth Melee Turns | Mattekar, `MattekarUser.ini` (`Modern.StickyMeleeEase`) | Machine | On; check box (ADR 0060), Faithful in Original View. Native backend only, and only while Smooth Own Movement is ticked | Apply; live. While the native local player is stuck to its melee target (a swing's sticky target, a MoveTo's stick after arrival), the sim sets the full heading to the target and pulls the body to its range at 5x run speed in one step (up to ~40 deg and ~20 cm). Ticked draws the turn and ground motion on Smooth Own Movement's path through a critically damped spring (time constant `ac.Crowd.Melee.StickyEaseSeconds`, 0.03 s; at most 90 deg and 60 cm behind), arming when the drawn pose reaches the step that stuck and settling after release; height follows the path. The follow camera eases the same turn on its own, undelayed yaw, so the view turns with the body instead of popping. Teleports and hitches over 0.5 s cut. The simulation and everything sent stay retail's (#7283) |
| `gameplay.modern.firm_melee_stops` | Firm Melee Stops | Mattekar, `MattekarUser.ini` (`Modern.FirmMeleeStops`) | Machine | On; check box (ADR 0060), Faithful in Original View. Native backend only | Apply; live, read each frame by the native movement. Changes the simulation (ADR 0060 section 4): ticked, the native local player keeps none of its ground motion for 0.3 s after a server move-to (a melee run-in, a use) stops it on arrival, so it stops where it reaches the target; clear keeps retail's slide ~1 m past and ~0.5 m back. A forward or jump input ends the window. `ac.Crowd.Melee.ArrivalSlide` (0..1, default -1 follows the box) overrides it for tuning. The server stays authoritative; no new corrections in the A/B captures (#7283) |
| `gameplay.modern.remote_motion` | Smooth Creature Movement | Mattekar, `MattekarUser.ini` (`Modern.RemoteMotion`) | Machine | On; check box (ADR 0060), Faithful in Original View. Native backend only | Apply; live. Ticked draws remote creatures and players through retail's position corrections (sticky lunges, catch-up slides) as short glides: the drawn ground position follows the simulation with the gap decaying and its speed limited, and cuts outright past 3 m, after a teleport or after a pause. The simulation, picking and everything sent stay retail's (#7283) |
| `gameplay.modern.server_path` | Accurate Creature Paths | Mattekar, `MattekarUser.ini` (`Modern.ServerPath`) | Machine | On; check box (ADR 0060), Faithful in Original View. Native backend only | Apply; live. Prototype (#7283 option A): ticked draws remote creatures (not other players, who keep Smooth Creature Movement's smoother) along the positions the server sent, about 0.3 s behind the newest (`ac.Crowd.ServerPath.BufferMs`), extrapolating briefly past it (`ac.Crowd.ServerPath.ExtrapolateMs`) and facing the server's own heading, never drawn faster than its run speed (10 m/s until that is known) and gathering speed at no more than 30 m/s^2 (`ac.Crowd.ServerPath.AccelMPerS2`), so a leap in the server's path reads as a run and a creature setting off from a stand runs up rather than gliding off while its legs start, and falling back to the simulation only past 30 m (a teleport). While a creature is stuck to a target in combat it stays on the server's path, leans at most 1 m toward a target that is out of reach (eased in about 0.2 s, held between attacks) rather than following the client's sticky pull, and faces the target; for 1.5 s after an attack it faces along its motion only when running toward that target (backing off or stepping aside it keeps facing the target), a move under 0.5 m in 0.5 s never turns it, and every heading change is limited to 720 deg/s. A creature keeps its path for as long as it is in view; when the server sends no position for 0.5 s while it is stuck or in the 1.5 s after (ACE broadcasts none while a creature fights, yet moves it with its target), it eases onto the client simulation (about 0.2 s) and stays there between swings until the server sends a position; while attacking, a gap of more than 1 m (`AttackRunM`) closes at 1.2x its run speed (`AttackRunMargin`), the legs running under the swing, rather than as a slide: ACE's sticky pull lunges a creature metres onto its target as a swing starts; within that last metre it closes by e every 0.25 s, and during the swing itself a gap over 0.5 m by e every 0.08 s, a short snap rather than a skate. When a server position lands out of reach beyond the creature's target while the client's sticky pull already has it in reach (ACE holds a monster still while it waits to swing, then moves it in one burst from a stale view of the target), it goes to the client simulation at once instead of following the burst out and back. `ChaseQuietTarget` (off by default) instead runs it after the target while the server is quiet and the simulation stands out of reach; ACE holds the creature still then, so the guess often ran the wrong way. When the server speaks again after such a quiet attack and its path comes toward a body drawn ahead of it (#7412: ACE held the creature still, then bursts it along from behind where the client's sticky pull carried it), the body stands until the server's path passes it, then follows on from where it stands rather than stepping back; after 1.5 s (`RejoinHoldMs`, 0 off) it follows the path regardless. A creature whose server position stays put through a MoveTo (ACE re-sends MoveTo to a monster the pack blocks, #7309) stands in Ready at the server's spot instead of running in place; that changes the client simulation, not what is sent. The creature's legs follow how it is drawn: a presentation-only copy of its retail motion sequence plays walk, run, back-pedal, sidestep, turn or Ready from its drawn speed (what the body just did and, on the plain path, where the path takes it in the next 0.15 s), its rate scaled by the stride of the creature's own clip (the ground its root frames cover per second; the motion table's velocity, else retail's 3.12 and 4.0 m/s, only when a clip has none) so the feet keep pace; it runs once the body reaches 0.65x the run clip's own speed (back to a walk under 0.55x) and stops under 0.4x the walk's, so a cycle never plays far below its own rate (a slow-motion run on arrival): run rates 0.55-4, walk rates 0.4-2.2. A choice plays once it has held 0.15 s, a stop 0.1 s, a walk-run switch 0.05 s; it goes straight to the new cycle without retail's transition link (an in-place clip the creature skated through), and a new clip fades in over 0.2 s. `ac.CreaturePilot.FootProbe 1` logs a remastered creature's foot bones in world space each tick (AC_FOOT_PROBE) to measure foot slide. It hands back to the simulation's own clip for attacks, emotes, deaths and stance changes; an attack while the body still moves on screen plays on the upper body while the legs keep the walk or run underneath (bipeds only, split from the Setup's part tree: the legs take the cycle, the pelvis goes halfway, the torso rides it; under an action the legs set off after 0.05 s rather than 0.15 s, as a lunge is over before a full dwell; quadrupeds and fliers keep the whole-body attack; `ac.Crowd.Split.Enabled 0` turns it off; `ac.Mirror.CaptureMotion` records, per tick, the core's `split` state (engaged, standing, not_presenting, no_drawn, style_change) in native.csv and the applied leg weight as `lower_body` in drawn.csv). Every value above is a live `ac.Crowd.*` cvar, listed with its default and a reset in the editor's `ac.CrowdMenu` panel. It feeds nothing the simulation, collision or the server sees |
| `gameplay.modern.creature_separation` | Creatures Crowd Softly | Mattekar, `MattekarUser.ini` (`Modern.CreatureSeparation`) | Machine | On; check box (ADR 0060), Faithful in Original View. Native backend only | Apply; live, pushed to the native worker each frame. Ticked changes how remote creatures that are not players collide with each other in the client simulation (#7283; players, terrain and buildings still block); clear blocks as retail. Client simulation only: nothing sent changes. The soft variants ease only creatures moving under their own power and leave 0.15 m of overlap alone, so a resting pack settles. Prototype: `ac.Crowd.Separation.Variant` picks the ticked variant, and `ac.Crowd.Separation.Gain`, `MaxMPerS` and `ToleranceM` tune the soft ease, all live |
| `gameplay.modern.remote_running_jump` | Smooth Other Players' Running Jumps | Mattekar, `MattekarUser.ini` (`Modern.RemoteRunningJump`) | Machine | On; check box (ADR 0060), Faithful in Original View. Native backend only | Apply; live. Retail leaves another player standing in Ready after a running jump and moves them only by the server's grounded positions, about one a second: they stand, then slide with idle legs, until their motion changes. Ticked draws them running on from each grounded position at their pre-jump speed (at most 1.6 s or 20 m past it, on the terrain's height outdoors) in their pre-jump run cycle, at their run motion's own speed, eases each correction out no faster than half their run speed, keeps them running if their run motion resumes until the simulation catches up, and hands back to the simulation when they stop, turn or positions stop arriving. Clicking a player picks the body where it is drawn; the simulation and everything sent stay retail's (#7283) |

The `gameplay.modern.*` rows sit under Settings > Gameplay > Modern Behaviour, whose intro reads "Options to
modernize the way the game feels outside Original View. Original View behavior doesn't change." Each row is a check
box, ticked by default, whose description is one short, plain sentence saying what a ticked box does, with no
client, server or timing terms. `MattekarUser.ini` stores `True` or `False`; the `Auto`, `Modern` and `Faithful`
values these keys once held migrate once on load (`Faithful` to `False`, the others to `True`).

The graphics preset owns the listed scalability tiers plus Weather Effects (Low at
preset Low, Ultra at Ultra, else High), Biome Dressing, Character Detail and water quality
(`WaterQuality`, which has no row of its own), all three of which follow the preset tier
(Low..Ultra). Surface Detail is not a preset child. Any differing available child reports
`Custom`. Choosing a preset also sets Resolution Scale to the tier's upscaler quality mode
(ADR 0042: `[Mattekar.Upscaler]` in `DefaultScalability.ini` for DLSS/FSR, the engine's row
for TSR), but the scale is not a preset child: moving it afterwards does not report Custom. The preset never includes project calibration or diagnostic CVars.
Presentation Profile and its children are likewise independent of Overall Quality,
audio mix/fidelity, and Original View. Accessibility motion reduction changes behavior
without changing either the requested rendition fields or their derived profile.

New profiles and Reset to Defaults request Remastered for all eight rendition
families (ADR 0027 section 3). Existing profiles retain their committed choices, and
pre-v5 profiles migrate to Classic. Requested defaults do not guarantee matching
content: families without a Remastered provider resolve downward through the fallback
rules.

## Existing panel-local state

These values are owned by their panels, not by the central player settings object.

| Existing state | Current owner/store | Target store | Scope | Default/range | Runtime lifecycle |
|---|---|---|---|---|---|
| HUD panel anchor | `UAcHudPanel` through the window manager's layout-profile store | `Saved/Mattekar/Accounts/<token>/Layout/<GID>.json` and `default.json` ([format](ui/layout-profile-format.md)); `[Mattekar.HudLayout]` is migrated once into a seed and emptied | Character, following the account default per panel | Authored widget anchor; normalized X/Y clamped 0-1 | A HUD element moves in Edit HUD (held for the session, written once by Done, dropped by Cancel); a window's title drag is written within a second; applied on Present and on every profile switch or reset |
| HUD panel size | Same store | Same profile files | Character | Authored size; clamped to each panel minimum | Live resize; as above |
| HUD element look | Same store (`visible`, `scale`, `opacity`, and the element's own `options`: the vitals' `layout`, the fellowship's `stamina` and `mana`, [format](ui/layout-profile-format.md) "Element options") | Same profile files | Character, following the account default | Shown, 1, 1; scale 0.75-1.5 and opacity 0.25-1.0 in steps of 0.05; each option its first choice (Stacked; the fellowship's stamina and mana Hidden) | Set from Edit HUD's element menu; written by Done; Reset element removes the entry |
| Chat tabs and detached tabs | `UAcChatDomain` through the same store (`Chat` `tabs` with each tab's `window` for a tab docked to another window, and each window's main tab's `Chat.<tab id>` `detached`, `Chat.Combat` for the default Combat tab) | Same profile files | Character | The Chat and Combat tabs, none detached | Edited from a tab's menu or by dragging a tab out, onto another window's strip, or a window by its first tab; followed on a profile switch or reset |
| Pinned effects (#2190) | The window manager's layout-profile store (`EffectPins` `pins`: each pin's category, spell, and a cached name and icon; `UAcUiWindowManager::GetEffectPins`/`RecordEffectPins`) | Same profile files | Character, following the account default | None pinned; 0-8 pins, one per category (or per spell when the category is 0) | Pinned or unpinned from the Effects tab's Pin button and the HUD row's Unpin; followed on every profile push; a reset to game default clears it, Edit HUD's Reset element keeps it; nothing is recorded while tooling acts |
| Chat colours (Chat Settings) | `UAcChatDomain`, `[Mattekar.ChatColors]` in `MattekarUser.ini` (`Version=1`, one `<filter key>=#rrggbb` per kind the player recoloured) | None (new in P3-27c) | Machine | No key: the kind's theme colour (`chat.*`) | Applied at once to every chat window, in both contrasts; saved when a pick ends; Reset removes the key; a malformed value is ignored with a warning; nothing is saved while tooling acts or the layout session is read-only |
| Chat combat options (Chat Settings: "Hide hits on you for 0 damage", "Hide attacks you evade") | `UAcChatDomain`, `[Mattekar.ChatCombat]` in `MattekarUser.ini` (`Version=1`, `HideZeroDamageHitsOnYou=True`, `HideEvadesOnYou=True`; no key while off) | None (new in #2114) | Machine | Off (no key or no section) | Applies at once to every chat window from the next combat record (lines already logged stay); only Chat leaves the records out (floating combat text still shows them); saved when a box changes; nothing is saved while tooling acts or the layout session is read-only |
| Map click zoom ("Zoom in when I click a location") | `UMattekarMapSubsystem`, `[Mattekar.Map]` in `MattekarUser.ini` (`Version=1`, `ClickZoomsIn=True\|False`) | None (new in map review 10, M2) | Machine | On (no key or no section) | Set from the Map's settings menu (its title row's settings button); applies at once; saved when changed; off, a click on a location or marker pins it for its details without moving the view (groups and double-click still zoom); nothing is saved while tooling acts or the layout session is read-only |
| Map location filters (Cities ... My markers) | `UMattekarMapSubsystem`, `[Mattekar.Map]` in `MattekarUser.ini` (`Version=1`, `Filter.<key>=True\|False`, one per filter: `city`, `outpost`, `portal_hub`, `landmark`, `dungeon`, `settlement`, `lifestone`, `vendor`, `region`, `canonical`, `user`, `personal`) | None | Machine | Settlements off, every other filter on (a missing key takes its filter's default) | Set from the Map's filter bar; applies at once; any change saves every filter's state; nothing is saved while tooling acts or the layout session is read-only |
| Edit HUD snap grid (the Edit HUD box's Grid: Off, 4, 8, 16, 32) | `UAcEditHudDomain`, `[Mattekar.EditHud]` in `MattekarUser.ini` (`Version=1`, `GridSize=0\|4\|8\|16\|32`) | None (new in #2316) | Machine | 8 (no key or no section; a value off the list reads as 8 with a warning) | Set from the Edit HUD toolbar; applies at once to every HUD element's drag; saved when changed; never in the layout profile and kept by Cancel; Off still snaps to the margins, neighbours and home, and Alt still bypasses all snapping; nothing is saved while tooling acts or the layout session is read-only |
| Character sheet last tab | `UAcCharacterSheetWidget`, `Mattekar.CharacterSheet` in `GameUserSettings.ini` | Same section in `MattekarUser.ini` | Machine | Summary; enum 0-5 | Applied when sheet is built; a tab tooling opens (`ac_ui`, the UI gallery) is not saved |
| Character sheet skill and title searches | Same owner/section (`SkillSearch`, `TitleSearch`) | Same section in `MattekarUser.ini` | Machine | Empty string | Live filter; saved on close; restored when sheet is built |
| Character sheet collapsed sections | Same owner/section | Same section in `MattekarUser.ini` | Machine | Primaries/Vitals/Specialized/Trained expanded; Untrained/Unavailable/Augmentations Not Acquired collapsed | Live; restored when sheet is built; a section a search opened and the player collapsed stays so for that search only, unsaved; tooling saves nothing |
| Inventory selected view | `UAcInventoryDomain`, `Saved/Inventory/<character-token>/presentation-v1.json` | Unchanged | Character-local presentation | Physical Bags; enum 0-2 | Live |
| Inventory "Show all packs as one" | `UAcInventoryDomain`, `presentation-v1.json` field `one_bag` | Unchanged | Character-local presentation | Off; a file without the field reads a saved one-bag view as on | Live |
| Salvage "Dim other materials" | `UAcInventoryDomain`, `presentation-v1.json` field `salvage_dim_other_materials` | Unchanged | Character-local presentation | On; a file without the field reads as on | Live (the salvage window's options menu) |
| Salvage "Dim items that can't be salvaged" | `UAcInventoryDomain`, `presentation-v1.json` field `salvage_dim_unsalvageable` | Unchanged | Character-local presentation | On; a file without the field reads as on | Live (the salvage window's options menu) |
| Inventory paper-doll band open | `UAcInventoryDomain`, `presentation-v1.json` field `equipment_open` | Unchanged | Character-local presentation | Open; a file without the field reads as open | Live (the band's header); tooling (`ac_inventory equipment_open`) never saves |
| Inventory sort per view | Same JSON owner | Unchanged | Character-local presentation | Physical, Manual, Physical; enum 0-5 | Live |
| Inventory filter per view | Same JSON owner | Unchanged | Character-local presentation | All; enum 0-3 | Live |
| Inventory list/icon style per view | Same JSON owner | Unchanged | Character-local presentation | Icon, icon, list; boolean | Reconstruct inventory rows |
| Inventory icon size per view | Same JSON owner; root `icon_scale` 2 marks the current steps | Unchanged | Character-local presentation | Medium, 48 px; Small 32, Medium 48, Large 64 (a saved 32-96 snaps to the nearest; a file without `icon_scale` reads its 48 and 62 as 48 and its 78 as 64) | Reconstruct inventory rows |

Malformed, pre-world, or unavailable inventory scope is fail-closed and disables
writes. The writable inventory token derives from the opaque endpoint/account token plus
the authoritative live `player_object_id`; it rotates on an in-process character switch
without exposing identity text. Legacy v1 inventory directories are kept but never
auto-migrated (the launch token cannot safely identify a client that already switched
characters). `Local Default` is the explicit binding for manual/editor launches.

## Initial action catalog

All editable bindings are account-scoped and local. `Escape`, `Shift+Escape`, and
  `Shift+backtick` are reserved recovery bindings (ADR 0021) and are not editable. Mouse Look
  (#3699) binds to the right, middle or a side mouse button, without modifiers. Middle, Mouse 4
  and Mouse 5 can also bind any action available to keyboard keys. On the right button Mouse Look is the examine-versus-drag gesture the Slate
preprocessor owns; on another button (retail's middle button) the preprocessor runs the look and a
right click without a drag examines, as retail's does. Sensitivity and inversion stay configurable.
In Settings > Controls a binding button's press captures the next control: any key, Delete and
Backspace included; Escape cancels. The capture prompt's Clear button clears the binding, and
Delete or Backspace on a binding button that holds the keyboard (outside a capture) clears it
too; either is a draft until Apply (#2637). A binding button, like a slot's key label, names its key
in a key cap's short words ("MMB", "Mouse 4", "Wheel", "PgDn", "Start"); its tooltip and the status
messages name it in full (#3718).
An unmodified binding also fires while otherwise-unmapped extra modifiers are held.
When the same key has a more-specific matching chord, only the binding with the greatest
number of required modifiers fires.
Some actions run only in some combat modes (#3698, ADR 0021 section 5): the spell keys in magic
mode, the attack and power keys in melee and missile mode. Two bindings on one chord conflict
only when both are mode-independent or their modes overlap. A mode-specific binding takes its
chord over from a mode-independent one in its modes: plain 1 through 9 use item shortcuts 1
through 9 outside magic mode and cast from the spell bar in it, as retail's keymap does, while
Ctrl+1 through Ctrl+9 use the shortcuts in every mode. Settings > Controls lists the actions
under a heading per group (Movement, Interaction, Camera, Interface, Combat, Item Shortcuts,
Magic, then the spell tab keys); the Combat, Item Shortcuts and Magic headings say where their
keys run, and a row whose key the player also gave a mode-specific action says which one takes
it, and in which mode.

| Stable id | Context/type | Primary | Secondary | Rebindable |
|---|---|---|---|---|
| `move.forward` | Gameplay/digital | W | None | Yes |
| `move.backward` | Gameplay/digital | S | None | Yes |
| `move.turn_left` | Gameplay/digital | A | None | Yes |
| `move.turn_right` | Gameplay/digital | D | None | Yes |
| `move.strafe_left` | Gameplay/digital | Q | None | Yes |
| `move.strafe_right` | Gameplay/digital | E | None | Yes |
| `move.run` | Gameplay/digital | Left Shift | None | Yes |
| `move.jump` | Gameplay/digital | Space | None | Yes |
| `combat.toggle` | Gameplay/digital | Backtick | X | Yes |
| `combat.sit` | Gameplay/digital | C | None | Yes |
| `world.use` | Gameplay/digital | F | Left mouse double-click gesture | Yes |
| `camera.look` | Gameplay/digital hold plus Mouse 2D gesture | Right mouse | None | Yes (a mouse-look button) |
| `camera.zoom` | Gameplay/axis 1D | Mouse Wheel | None | Yes |
| `camera.shoulder` | Gameplay/digital | V | None | Yes |
| `original_view.toggle` | Gameplay/digital | G, F7 | None | Yes |
| `ui.inventory` | UI/digital | B | None | Yes |
| `ui.character_sheet` | UI/digital | K | None | Yes |
| `ui.social` | UI/digital | O | None | Yes |
| `ui.magic` | UI/digital | P | None | Yes |
| `ui.journal` | UI/digital | L | None | Yes |
| `ui.map` | UI/digital | M | None | Yes |
| `ui.chat_focus` | UI/digital | Enter | None | Yes |
| `ui.window_search` | UI/digital | Ctrl+F | None | Yes |
| `ui.edit_hud` | UI/digital | Ctrl+H | None | Yes |
| `spell_tab.previous` | Gameplay/digital, magic mode | Insert | None | Yes |
| `spell_tab.next` | Gameplay/digital, magic mode | Page Up | None | Yes |
| `spell_tab.first` | Gameplay/digital, magic mode | Ctrl+Insert | None | Yes |
| `spell_tab.last` | Gameplay/digital, magic mode | Ctrl+Page Up | None | Yes |
| `action_bar.1` through `.9` | Gameplay/digital, magic mode | 1 through 9 | None | Yes |
| `item_shortcut.1` through `.9` | Gameplay/digital | Ctrl+1 through Ctrl+9 | 1 through 9 | Yes |
| `shell.system_menu` | Shell/digital | Escape | None | No |
| `shell.character_select` | Shell/digital | Shift+Escape | None | No |
| `shell.developer_console` | Shell/digital | Shift+backtick | None | No |
| `spell.select_previous` | Gameplay/digital, magic mode | Delete | None | Yes |
| `spell.select_next` | Gameplay/digital, magic mode | Page Down | None | Yes |
| `spell.cast_selected` | Gameplay/digital, magic mode | End | None | Yes |
| `spell_bar.1.1` through `spell_bar.8.12` | Gameplay/digital, magic mode | None | None | Yes |
| `spell.select_first` | Gameplay/digital, magic mode | Ctrl+Delete | None | Yes |
| `spell.select_last` | Gameplay/digital, magic mode | Ctrl+Page Down | None | Yes |
| `combat.attack_low` | Gameplay/digital hold, melee and missile mode | Delete | None | Yes |
| `combat.attack_medium` | Gameplay/digital hold, melee and missile mode | End | None | Yes |
| `combat.attack_high` | Gameplay/digital hold, melee and missile mode | Page Down | None | Yes |
| `combat.power_decrease` | Gameplay/digital, melee and missile mode | Insert | None | Yes |
| `combat.power_increase` | Gameplay/digital, melee and missile mode | Page Up | None | Yes |
| `item_shortcut.10` through `.13` | Gameplay/digital | None | None | Yes |
| `item_shortcut.14` through `.18` | Gameplay/digital | Alt+5 through Alt+9 | None | Yes |
| `item_shortcut.create` | Gameplay/digital, retail | None | None | Yes |
| `move.autorun` | Gameplay/digital, retail | Num Lock | None | Yes |
| `move.stop` | Gameplay/digital, retail | None | None | Yes |
| `selected.use` | Gameplay/digital, retail | R | None | Yes |
| `selected.examine` | Gameplay/digital, retail | None | None | Yes |
| `selected.pick_up` | Gameplay/digital, retail | None | None | Yes |
| `select.previous_selection` | Gameplay/digital, retail | None | None | Yes |
| `select.closest_monster` | Gameplay/digital, retail | Apostrophe | None | Yes |
| `select.previous_monster` | Gameplay/digital, retail | Shift+Tab | None | Yes |
| `select.next_monster` | Gameplay/digital, retail | Tab | Semicolon | Yes |
| `select.last_attacker` | Gameplay/digital, retail | Home | None | Yes |
| `select.closest_player` | Gameplay/digital, retail | None | None | Yes |
| `select.previous_player` / `.next_player` | Gameplay/digital, retail | Comma / Period | None | Yes |
| `select.previous_fellow` / `.next_fellow` | Gameplay/digital, retail | N / None | None | Yes |
| `select.closest_item` / `.previous_item` / `.next_item` | Gameplay/digital, retail | Backslash / [ / ] | None | Yes |
| `select.closest_compass` / `.previous_compass` / `.next_compass` | Gameplay/digital, retail | Backspace / Hyphen / Equals | None | Yes |
| `emote.cheer` / `.cry` / `.laugh` / `.point` / `.wave` | Gameplay/digital, retail | None / U / I / None / J | None | Yes |
| `posture.ready` / `.crouch` / `.sleep` | Gameplay/digital, retail | Y / H / None | None | Yes |
| `ui.allegiance` / `ui.fellowship` | UI/digital | F3 / F4 | None | Yes |
| `ui.attributes` / `ui.skills` | UI/digital | F8 / F9 | None | Yes |
| `ui.options` | UI/digital | F11 | None | Yes |
| `ui.screenshot` | UI/digital | Num * | None | Yes |
| `ui.bug_snapshot` | UI/digital | Ctrl+Shift+F12 | None | Yes |
| `camera.rotate_left` / `_right` / `_up` / `_down` | Gameplay/digital hold | Num 4 / Num 6 / Num 8 / Num 2 | None | Yes |
| `camera.move_toward` / `.move_away` | Gameplay/digital hold | Num - / Num + | None | Yes |
| `camera.view_default` / `.look_down` | Gameplay/digital | Num 0 / Num 5 | None | Yes |
| `camera.first_person` / `.map_view` | Gameplay/digital | Num . / Num Enter | None | Yes |
| `ui.spell_components` | UI/digital | None | None | Yes |
| `camera.alternate_mode` | Gameplay/digital hold | None | None | Yes |

`ui.window_search` focuses the search field of the topmost open window that has one
(character sheet skills and titles, Inventory, Magic spellbook, Journal page list, Map
locations; ADR 0046 section 6), skipping a window whose confirmation prompt holds the
keyboard. The field is text entry: Enter and Escape hand the keyboard back to the game. It is cataloged after every older action, so when a profile already binds
Ctrl+F elsewhere, the repair keeps the player's binding and leaves the search unbound.

The spell keys (#2590 PR6) run only in magic stance, and Settings > Controls lists them
under MAGIC. `spell_bar.<tab>.<slot>` (eight
tabs of twelve, unbound by default) casts the spell in that slot of that tab: in Split
mode the tab's cell (a gap, or a slot past the last spell, casts nothing), in Single mode
the tab's slot-th spell; a tab that is not the client's open tab is opened first (the
spell-tab keys' path), then the spell is cast, so in Single mode the bar then shows that
tab. `spell.select_previous`, `spell.select_next` and `spell.cast_selected` are retail's
spell-selection keys on retail's keys; they act on the spell bar window last used (cast
from, or clicked: a slot, an arrow, a tab), the spell bar itself in Single mode or once
that window is gone. `action_bar.1`-`.9` keep casting the spell bar's shown tab, and the
spell-tab keys keep stepping the spell bar's tabs. Settings > Controls lists the slot keys
last, under a heading per tab. The three selection keys are cataloged after every older
action, so a profile that already binds Delete, Page Down or End keeps its binding.

`ui.edit_hud` enters Edit HUD mode in world (ADR 0046 P5-1, #2304), and pressed again is Done;
Escape is Cancel. Ctrl+H is bound by no other default. It is cataloged after the spell-tab keys,
so a profile that already binds Ctrl+H keeps that binding and Edit HUD is left unbound.

The four `spell_tab.*` actions are retail's spell-tab keys, on retail's defaults (#2227;
re/offsets/action-bar.md "Selecting a tab"). They work only while the spell bar shows
(magic stance), as retail's do: next wraps from the eighth tab to the first, previous
from the first to the eighth. Cataloged after `ui.window_search`, so a profile that
already binds one of their keys keeps that binding.

Beside `ui.chat_focus`, "/" and "@" also open the chat entry, typed there as its first character
(after any draft the entry holds; review C9-3). They are fixed characters, not bindable actions:
the key is whichever types the character on the player's keyboard layout (Shift+2 for "@" on a US
layout, AltGr+Q on a German one), and only while the game has the keyboard. A key the player binds
to an action with exactly those modifiers stays that action's. While the entry has the keyboard, Up
and Down recall the lines sent before (review C9-5).

`ui.chat_entry_toggle` switches the keyboard between the main chat entry and the world,
retaining the draft. Classic and Original View bind it to Tab. `ui.floating_chat.1` through
`.4` toggle Original View's four floating chat windows and their numbered buttons, on
Alt+1 through Alt+4 in those sets. Modern leaves these five actions unbound.

#### Binding presets (#3699)

Modern is the table above. Classic is retail's factory keymap
([re/offsets/retail-keymap.md](../re/offsets/retail-keymap.md)) on these actions: movement W/X/A/D (and the
arrows), strafe Z/C (and Alt+A/Alt+D), Autorun Q, Stop S, Sit G, Ready Y, Crouch H, Sleep B, Mouse Look on the
  middle button, Use R, Examine E, Pick Up F, Edit Selected Stack Split T in the hosted toolbar, Previous Selection P,
  the monster keys `'`/L/`;`, Closest Player `/`,
the fellow keys N/M, the emotes O/U/I/K/J, Inventory F12, Spellbook F5, Spell Components F6, the held alternate camera
F2 / Num /; the World Map takes F10, which retail
gives a panel Mattekar does not have, and the view toggle F7, which retail leaves free. The keys Modern already
shares with retail (combat, magic, item shortcuts, panels, camera, the selection punctuation) stay. Every other action
keeps its Modern key where Classic left it free and is unbound where Classic took it: in Classic, for example, the
Journal (L), Social (O), the character sheet (K), use-under-cursor (F) and Toggle Combat's second key (X) are unbound.
Retail's third strafe chords (Alt+Left/Alt+Right) do not fit the two slots, so Alt+Left turns left as Left does. The
gamepad keeps Modern's bindings.

**Original View uses retail's keys (#5940, ADR 0059 section 6).** While Original View is active and Mattekar reads
the keys (the emulation and the UI preview; the developer retail-frame source hands them to the client), the
keyboard and mouse use the retail keymap. V sits or stands and takes the place of the inherited shoulder binding.
The player's toggle keys carry over when the retail keymap leaves the key free. A key used by the retail keymap
keeps its action even if the player's toggle uses different modifiers. If neither keyboard toggle carries over,
F7 returns to Remastered. The entry hint shows the first available return key. The gamepad keeps the player's
bindings, and leaving Original View restores the player's own set. In Remastered, Modern defaults to G and F7
for the toggle, and Classic keeps G for Sit and F7 for the toggle.
Settings > Controls edits the player's own set, and an Apply made in Original View takes effect when it ends.
Binding schema 5 gives a profile saved before it F7 on the toggle's first empty slot where no other action of
the player's holds F7.

Settings > Controls lets you switch between Modern, Classic and any profiles you create with Save As. Edit each
profile separately and choose Apply to keep the edits and active profile. Save As copies the draft into the new
profile and keeps the original as last applied. Reset to Modern, Reset to Classic and keymap import affect only
the selected profile. Older bindings appear in the Saved bindings profile.

At character select the first-run prompt, after the brightness
calibration, asks Modern or Classic, each described in a line; an account whose bindings are neither preset's is
also offered Keep current, then the default. Escape is the default (Modern, or Keep). Modern or Classic becomes
this machine's preset, which an account with no bindings saved starts from, and selects that account's profile.
Every answer changes Mattekar's bindings only: the retail client's keymap files are never written.

#### Importing a retail keymap (#3700)

A returning player's own `acclient.keymap` imports into Mattekar's bindings (`AcRetailKeymap`). The keymaps are the
`*.keymap` files in `Documents\Asheron's Call\` (Documents as Windows resolves it, OneDrive included; the
`ac.Keybinds.KeymapDirectory` cvar points elsewhere for tests), the one `UserPreferences.ini` `[Input] KeymapFile`
names first. They are read, never written. The import is retail's own merge: the Classic preset (retail's factory map),
then every action the keymap binds on the keymap's keys instead of Classic's (its first two, in the file's order),
then the keys it binds to `DoNothing` freed. Modifiers come through the file's MetaKeys and devices by their type
name, not their place in the list. Skipped, and counted in the summary: retail actions with no Mattekar action (see
below), unknown actions (an add-on's), a third key for one action, joystick bindings, keys held with a mouse button,
double clicks and axes, keys Mattekar keeps (Escape) or an action cannot take, and a key the keymap gives two actions
Mattekar cannot both run (the first keeps it). Text editing, dialog, window and pointer sections are Mattekar's own UI
and are neither imported nor counted. A file that is not a keymap imports nothing and says why.

Settings > Controls has the import under the reset buttons: the keymap (the one in use first; the arrows pick another)
and Import from Asheron's Call, into the draft with a summary on the status line ("Imported 109 keys from
acclient.keymap. Skipped 21: ..."); Apply keeps it. The first-run prompt adds Import mine when the keymap in use
parses: the account's bindings become the import and this machine's preset Classic, the base it was imported over.

The actions marked retail run retail's own keymap action through the client's input dispatch
(protocol v154, #3698; [re/offsets/retail-input-actions.md](../re/offsets/retail-input-actions.md)), so
each does exactly what retail's key does: the selection keys cycle what retail's CPlayerSystem cycles, in
its order and range; Previous Selection goes back through retail's own history; Last Attacker selects
the last creature that attacked you; Autorun toggles retail's run lock, which a forward or back key or
Stop ends; Use, Examine and Pick Up act on the selection, where `world.use` acts on the object
under the cursor. Retail's SelectionSplitStack is not ported this way: it splits by the hidden
client toolbar's quantity box, so through the channel it does nothing. Their Modern keys are only keys Modern left free; the punctuation keys keep their
retail meaning, and "/" stays the chat key.

The panel keys are retail's F-keys on Mattekar's windows: a tab's key opens its window at that tab
(Allegiance and Fellowship in Social, Attributes and Skills in the character sheet), or closes it
when it already shows that tab. `ui.options` opens Settings, and `ui.screenshot` saves the game view
with its UI under `Saved/Screenshots`. `ui.bug_snapshot` (#6065, Ctrl+Shift+F12 in every preset; Ctrl+F12
alone stops PIE in the editor) writes `Saved/BugSnapshots/<timestamp>/`:
- the game-view screenshot;
- `snapshot.json` and `snapshot.md` with the build, backend, view, key preset, key settings (Invert
  Vertical Look, Original View mouse turning and invert mouse look, the Original View frame's size and
  place), what an Original View entry that has not shown yet is waiting for, the player's place as an
  `@teleloc` line, the camera pose, the selection, the nearest objects,
  quality, resolution, Decal and the log's last lines (never an account name, password or token).

It shows the folder centre-screen and copies it to the clipboard. `ac.BugSnapshot` does the same, and
`ac.BugSnapshot.Restore <folder>` teleports there (admin) and sets the saved camera pose. A screenshot of
Original View shows retail art, so it stays local. The held camera keys turn the camera around the character (as
a left-button drag does; it swings back behind a moving character), tilt it and move it in or out;
`camera.view_default` puts it back behind the character at its default distance and tilt, and
`camera.look_down` tilts it as far down as it goes. `camera.first_person` (#3713) puts the camera at
the character's eyes, the character hidden, looking where it faces; mouse-look and the turn keys work
as behind it, it tilts further up (40 deg), and the wheel or Move Camera Out leaves it at the closest
view behind. `camera.map_view` is retail's map mode: the camera 450 m out along a steep tilt
(-74.5 deg), above the trees and roofs outdoors and under the ceiling in a dungeon
(`ac.CameraMapArmCm`); any zoom or Look Down leaves it. Either key pressed again goes back to the
view behind at the tilt it had. UE reads Num Enter as Enter; the game input preprocessor tells it
apart by the Windows key message's extended bit and sends Mattekar's own Num Enter key instead,
except into a text box, where it stays Enter. So the main Enter still focuses chat, Num Enter
binds like any other key, and a confirmation prompt accepts either. Original View and Decal forward
it to the client as Num Enter again (VK_RETURN with the extended bit, which the client reads as
DIK_NUMPADENTER), so retail's own map view toggles there (#3728). Emotes and postures are retail's own (protocol
v154), on their retail keys where Modern left them free; sitting is `combat.sit`.

`ui.spell_components` is retail's F6 (#5942): while Original View hosts retail's UI it opens the spellbook on its
Components tab, switches to that tab when the spellbook shows the other, and closes it when Components already
shows; `ui.magic` does the same for the Spellbook tab there ([re/wire/ui-spellbook.md](../re/wire/ui-spellbook.md),
"The F5 and F6 keys"). In Remastered it does nothing: spell components are items in the Inventory.
`camera.alternate_mode` is retail's F2 / Num / (#5943), a hold: while it is down the arrow keys turn (Left, Right)
and tilt (Up, Down) the camera as the held camera keys do, and whatever the arrows are bound to does not fire; let
go, they are the arrows' own again ([re/wire/original-view-camera.md](../re/wire/original-view-camera.md), "The
alternate camera keys"). Retail also turns mouse-look on while it is held; Mattekar does not (mouse-look stays on
its mouse button). Modern leaves both unbound; Classic, and so Original View's retail keys, puts them on F6 and on F2 / Num /, as an imported retail keymap does.

### Retail actions not ported

Every action in retail's factory keymap ([re/offsets/retail-keymap.md](../re/offsets/retail-keymap.md))
has a catalog action above, except these (#3698). EditControls, CopyAndPasteControls, DialogBoxes,
SystemKeys and the pointer bindings (MouseCommands, TargetedUsage, ScrollableControls, PointerX/Y) are
Mattekar's UI and mouse, not keymap actions.

| Retail action | Why |
|---|---|
| ToggleHelp (F1), ToggleWorldPanel (F10) | Mattekar has no such window. |
| TogglePluginManager (Ctrl+Shift+F1) | Decal's, not the game's. |

Binding migration: loading an older profile moves an unchanged persisted Social default
(`P` in binding schema 1, `J` in schema 2) to `O`, with Magic on `P`. Any Social chord the
player chose stays. If `O` already belongs to a player binding, that binding stays and
Social is left visibly unbound for the player to reassign. Binding schema 4 (#3698) gave
`item_shortcut.1`-`.9` plain 1-9 as their second key; a profile saved under an older schema
gets each where that slot is still empty and no binding of the player's conflicts with it.

`combat.attack_low`, `.attack_medium` and `.attack_high` are retail's melee attack keys
(CombatLow/Medium/HighAttack) and missile aim keys (CombatAimLow/Medium/High), one action each
because both hold the attack at that height on the same keys: a press builds power and the
release attacks, as the combat bar's buttons do. `combat.power_decrease` and
`.power_increase` are retail's power and accuracy keys, which step the one desired-power bar
a sixth (re/offsets/combat-bar.md). `spell.select_first` and `.select_last` select the
first spell (the wielded caster's spell first, when the bar shows one) and the last, in the
order the spell-selection keys step through.

`shell.system_menu` also has a fixed gamepad Menu-button default so controller-only
users can enter and leave the shell. It remains reserved and non-rebindable for the same
recovery reason as Escape.

An input mapping rebuild first publishes zero held buttons, releases capture, and clears
local latches. Every actuated digital key enters `KeysRequiringRelease`; every active
analog control remains suppressed until it returns inside its neutral dead zone. Only a
later press/motion may activate the rebuilt mapping.

## Complete hidden-client player-option inventory

`PlayerOption` is an index from 0 through 52, not a bitmask. Defaults below were queried
from the live client function on the supported 2015 client build. Every row is character
authority and has no local durable owner. The bridge's write allowlist is one definition in
the protocol header (`AC_PLAYER_OPTION_SUPPORTED_LO`/`_HI`), so changing it is a protocol
bump. Since v197 (#7119) it covers every option retail's Options > Character page shows
(0-48, 50 and 52), which Original View's Character page edits; 49 and 51 stay read-only.
The Disposition column is the Remastered Settings surface: only the allowlisted rows there
are exposed (the production table below, plus the two Fellowship creation options ADR 0034
reads), and every other candidate stays hidden from it.

The index names and order are Mattekar-owned reconstruction from the client's
option-selection switch and menu labels; a live probe confirmed the extent (indices 0-52),
every current/default value, and the index-20 Coordinates behavior. Unpromoted names
remain hypotheses until their exact runtime semantic is proved.

| Index | Native option | Default | Disposition |
|---:|---|:---:|---|
| 0 | AutoRepeatAttack | On | Candidate |
| 1 | IgnoreAllegianceRequests | Off | Allowlist; positive UI label is inverted |
| 2 | IgnoreFellowshipRequests | On | Allowlist; positive UI label is inverted |
| 3 | IgnoreTradeRequests | Off | Allowlist; positive UI label is inverted |
| 4 | DisableMostWeatherEffects | Off | Excluded; legacy renderer weather is not Mattekar Weather Effects |
| 5 | PersistentAtDay | Off | Excluded pending a meaningful native semantic |
| 6 | AllowGive | On | Candidate |
| 7 | ViewCombatTarget | Off | Candidate pending native-presentation value |
| 8 | ShowTooltips | On | Excluded; legacy UI presentation |
| 9 | UseDeception | Off | Candidate |
| 10 | ToggleRun | On | Candidate |
| 11 | StayInChatMode | Off | Candidate |
| 12 | AdvancedCombatUI | Off | Excluded; legacy UI presentation |
| 13 | AutoTarget | On | Candidate |
| 14 | VividTargetingIndicator | On | Allowlist (#2398, protocol v131); the bridge mirrors it each frame and the selection markers (`UAcSelectionIndicatorDomain`) show only while it is on |
| 15 | FellowshipShareXP | On | ADR 0034 allowlist; the retail fellowship create path reads it |
| 16 | AcceptLootPermits | Off | Candidate |
| 17 | FellowshipShareLoot | Off | ADR 0034 allowlist; the retail Social pane and create path read it as the loot-sharing seed |
| 18 | FellowshipAutoAcceptRequests | Off | Allowlist; distinct from index 2 |
| 19 | SideBySideVitals | Off | Excluded; legacy UI presentation |
| 20 | CoordinatesOnRadar | On | Allowlist |
| 21 | SpellDuration | On | Candidate pending native-presentation value |
| 22 | DisableHouseRestrictionEffects | Off | Excluded; legacy renderer effect |
| 23 | DragItemOnPlayerOpensSecureTrade | Off | Candidate |
| 24 | DisplayAllegianceLogonNotifications | Off | Candidate |
| 25 | UseChargeAttack | On | Candidate |
| 26 | UseCraftSuccessDialog | Off | Allowlist (ADR 0040) |
| 27 | HearAllegianceChat | On | Candidate |
| 28 | DisplayDateOfBirth | Off | Candidate |
| 29 | DisplayAge | Off | Candidate |
| 30 | DisplayChessRank | Off | Candidate |
| 31 | DisplayFishingSkill | Off | Candidate |
| 32 | DisplayNumberDeaths | Off | Candidate |
| 33 | DisplayTimeStamps | Off | Candidate |
| 34 | SalvageMultiple | Off | Allowlist (ADR 0040) |
| 35 | HearGeneralChat | On | Candidate |
| 36 | HearTradeChat | On | Candidate |
| 37 | HearLFGChat | On | Candidate |
| 38 | HearRoleplayChat | Off | Candidate |
| 39 | AppearOffline | Off | ADR 0034 allowlist -- Friends privacy |
| 40 | DisplayNumberCharacterTitles | Off | Candidate |
| 41 | MainPackPreferred | Off | Candidate |
| 42 | LeadMissileTargets | On | Candidate |
| 43 | UseFastMissiles | Off | Candidate |
| 44 | FilterLanguage | Off | Candidate |
| 45 | ConfirmVolatileRareUse | Off | Candidate |
| 46 | HearSocietyChat | Off | Candidate |
| 47 | ShowHelm | Off | Allowlist (#7156); Gameplay > Appearance |
| 48 | DisableDistanceFog | Off | Excluded; legacy renderer fog |
| 49 | UseMouseTurning | Off | Excluded; hidden-client input presentation |
| 50 | ShowCloak | Off | Allowlist (#7156); Gameplay > Appearance |
| 51 | LockUI | Off | Excluded; Mattekar HUD layout has separate authority |
| 52 | HearPkDeathMessages | Off | Candidate |

### Production gameplay allowlist

| Stable id | Player-facing label | Native index and polarity | Description |
|---|---|---|---|
| `gameplay.show_helm` | Show Helm | 47, direct | Shows the helm or head gear this character wears; the server sends the new appearance to everyone around. |
| `gameplay.show_cloak` | Show Cloak | 50, direct | Shows the cloak this character wears; the server sends the new appearance to everyone around. |
| `gameplay.accept_allegiance_requests` | Accept Allegiance Requests | 1, inverted `IgnoreAllegianceRequests` | Allows other players to send allegiance requests to this character. |
| `gameplay.accept_fellowship_requests` | Accept Fellowship Requests | 2, inverted `IgnoreFellowshipRequests` | Allows other players to send fellowship requests to this character. |
| `gameplay.accept_trade_requests` | Accept Trade Requests | 3, inverted `IgnoreTradeRequests` | Allows other players to open secure trade with this character. |
| `gameplay.auto_accept_fellowship_requests` | Automatically Accept Fellowship Requests | 18, direct | Automatically joins incoming fellowship requests; distinct from allowing requests. |
| `gameplay.coordinates_on_radar` | Show Coordinates on Radar | 20, direct | Shows the character's client-authored coordinates on the Mattekar radar. |
| `gameplay.vivid_targeting_indicator` | Vivid Targeting Indicator | 14, direct | Marks your selected target with bright corner markers, and with an arrow at the screen's edge while it is off-screen. |
| `gameplay.use_craft_success_dialog` | Show Crafting Chance Confirmation | 26, direct | Asks the server for its authoritative chance confirmation before applicable crafting actions. |
| `gameplay.salvage_multiple` | Salvage Multiple Materials at Once | 34, direct | Allows one salvage batch to include more than one client-approved material group. |
| `gameplay.appear_offline` | Appear Offline | 39, direct | Advertises this character as offline to players who have added them as a friend. |

Reset to Defaults reads the live client default bits from the same coherent snapshot.
Apply serializes changed ids, re-reads identity and generation before each publication,
and never stores a second local copy. Unknown, stale, disconnected, timed-out, or
player-switched operations remain non-optimistic and are never retried automatically.
After the bridge's 15-second deadline, UE waits at most five additional seconds to
receive the retained terminal before clearing the pending UI state and stopping the plan.

The live `GetDefaultOptionValue` results for indices 45, 47, and 50 are Off, while the
client's static `Default_CharacterOptions2` mask has their bits set. Reset to Defaults
must use the live client getter and must not derive indexed defaults from the save-data
bitmask.

## Non-player authoring and diagnostic controls

`UAcBridgeSettings`, `DefaultGame.ini` calibration fields, and `ac.*` CVars are not a
player-settings catalog. They include renderer calibration, camera geometry, lighting,
animation, streaming budgets, portal-space tuning, test overrides, capture switches,
and feature kill switches. They remain project or diagnostic inputs. A deliberate typed
adapter may consume a player value while a CVar supplies a diagnostic override, but the
settings UI never enumerates CVars and never saves back to project defaults.

The explicit (not reflective) player-value CVars:

- `ac.weather.Quality=-1` and `ac.weather.ReduceFlashes=-1` consume the typed player values;
- `ac.HudLayoutUnlocked`: `-1` follows Edit HUD mode (ADR 0046 P5), `0` forces locked, `1` unlocked;
- `ac.weather.surface.Enabled` is a diagnostic master gate beside the Surface Detail setting.
- `ac.FloatingCombatText` and `ac.Nameplates` are diagnostic master switches beside the Floating
  Combat Text and Nameplate settings (0 hides every number or plate).
- `ac.FloatingCombatText.TimeScale` (1) paces the floating numbers for captures (#2485): 0 holds them
  on screen, 0.1 is ten times slower.
- `ac.NameplateDeclutter` 0 turns off the nameplates' crowd declutter (#2394), drawing every plate at
  its true place, for a before/after comparison.

## Audio ownership

ADR 0025 makes Mattekar the audio device while the hidden client remains the trigger
authority:

| Source | Process and runtime owner | Current control | ADR 0021 ownership |
|---|---|---|---|
| World and combat | Mattekar/Unreal, `UAcAudioDomain` on World | Effects parent x World volume; Modern/Faithful fidelity; Headphones (3D Audio), Modern only | Durable typed settings; `ac.audio.Faithful` and `ac.audio.Headphones3D` are diagnostic overrides only |
| Ambience | Mattekar/Unreal on Ambience | Effects parent x Ambience volume | Durable typed setting |
| Rain and thunder (recorded rain bed and near/far thunder takes) | Mattekar/Unreal on Weather | Effects parent x Weather volume; `ac.weather.Audio` diagnostic gate | Durable typed setting plus the retained diagnostic gate |
| Native interface cues | Mattekar/Unreal on Interface | Effects parent x Interface volume | Durable typed setting |
| Music | Mattekar/Unreal on Music | Effects parent x Music volume | Durable typed setting |
| Original View | OriginalView route (ADR 0022) | Effects parent only | Mono and reduced-dynamics accessibility cover the route |

`MattekarEffectsVolume`, shown as Master Volume, is the common Effects parent of every bus.
Per-bus volumes are multiplicative children. There is no separate Original View volume. Every
volume defaults to 1.0 except Ambience, which defaults to 0.25 so the environmental beds sit
under world and combat cues.

## Display confirmation guard

`UGameEngine::OnViewportResized` calls `ConfirmVideoMode()` automatically after a
windowed resize. While a display preview is pending, the configured settings class
suppresses that call: only the typed Keep action advances the engine's recovery record,
and Revert reapplies the previous confirmed mode and resolution
(`UMattekarGameUserSettings`).
