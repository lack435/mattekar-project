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
| `display.resolution` | Resolution | Unreal, `GameUserSettings.ini` | Machine | Borderless always uses the resolution of the desktop the game is on: the row shows it, "3840 x 2160 (desktop)", and can't be changed (#9822). Fullscreen and Windowed each keep the size the player last had in them (`LastFullscreenResolution`, `LastWindowedResolution`); without one, Fullscreen takes the desktop's and Windowed a common size that fits in three quarters of it. A stored size under 640x480 is never used. The row follows the drafted Display Mode, before Apply | Confirm; live viewport change |
| `display.vsync` | VSync | Unreal, `GameUserSettings.ini` | Machine | Off; boolean | Apply; live CVar sink |
| `display.frame_limit` | Frame Rate Limit | Unreal, `GameUserSettings.ini` | Machine | Match display: the refresh rate of the display the game window is on, but never below 60 (a remote session can report 32), and 60 when it cannot be read, following the window to another display (#9358); or 10-240 whole FPS, or Unlimited. The engine's `FrameRateLimit` holds the number, 0 for the other two, and Mattekar's `bFrameRateUnlimited` says the 0 is the player's own Unlimited; without that key (a file from before it) 0 is Match display, so an old Unlimited moves once, and an older build reads both as Unlimited. It caps rendered frames: frame generation shows more on top. `ac.FrameRateUncapped 1` lifts every cap for a performance run. A loading hold keeps the limit and scales its per-frame work by it (ADR 0014 B) | Apply; live CVar sink |
| `display.background_frame_limit` | Background Frame Rate Limit | Mattekar, `GameUserSettings.ini` (`UMattekarGameUserSettings`) | Machine | 0 (off); 0 or 10-240 whole FPS. Only lowers the rate: a Frame Rate Limit below it still wins | Apply; live CVar sink, republished when the application gains or loses focus |
| `display.let_screen_turn_off` | Let the Screen Turn Off | Mattekar, `MattekarUser.ini` (`bLetScreenTurnOff`) | Machine | Off; boolean (#9170). Off, the engine keeps the screen and the PC awake (a zero-distance mouse move every 50 seconds). On, that stops and the game holds only the PC awake (`ES_SYSTEM_REQUIRED`), so the screen follows Windows' power settings. Windows only; the editor never does either | Apply, at once; at startup from the saved value; put back at exit |
| `display.resolution_scale` | Resolution Scale | Unreal scalability in `GameUserSettings.ini` | Machine | Engine/project default; 25-100 percent and clamped by Unreal. Overall Quality moves it to the tier's upscaler quality mode (ADR 0042); moving it afterwards is a free override | Apply; live scalability update; the active upscaler reads it (DLSS directly, FSR snapped to its nearest mode) |
| `graphics.upscaler` | Upscaler | Mattekar, `MattekarUser.ini` | Machine | Auto; Auto/DLSS/FSR/TSR. Auto and an unavailable vendor resolve DLSS -> FSR -> TSR by what this machine supports; the row's value names the resolution | Apply (no preview: switching reconstructors resets temporal history); `AcUpscalerPolicy` drives `r.NGX.DLSS.Enable` / `r.FidelityFX.FSR.Enabled` + `QualityMode`, exactly one active |
| `graphics.frame_generation` | Frame Generation | Mattekar, `MattekarUser.ini` (`DlssFrameGeneration` and `FsrFrameGeneration`, one level per vendor) | Machine | Off. Under DLSS: Off/2x/3x/4x, cycling only the levels the driver reports (a stored higher level resolves to the highest available); under FSR: Off/On; under TSR the row is disabled ("Requires DLSS or FSR"), as it is where the vendor's generator cannot run ("Not supported on this GPU") and in the editor process, where neither generator runs ("Not available in the editor"); FSR reads "On (not running)" when it is on but no frames are being generated | Apply (no preview); `AcUpscalerPolicy` drives `r.Streamline.DLSSG.Enable` + `FramesToGenerate` or `r.FidelityFX.FI.Enabled`, at most one active and matching the upscaler. While DLSS-FG runs Low Latency reads "Forced by Frame Generation" and, where the driver cannot present DLSS-FG with VSync, the VSync toggle is disabled ("Off (Disabled by Frame Generation)") and `r.VSync` is held off, handed back when frame generation stops |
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
| `presentation.season` | Season | Mattekar, `MattekarUser.ini` (`SeasonSchedule` Auto/Manual/Off, `SeasonPace` Real/Dereth/Month/Day/SixHours, `SeasonChoice` Auto/Off/Winter/Spring/Summer/Autumn, `bWinterEnabled` mirrored true only for a chosen Winter) | Machine | Defaults to Automatic at the real seasons' pace (ADR 0062 section 11). Offered when `ac.Seasons.Available` is on (test and beta channels and editor by default, hidden on Stable). `SeasonChoice` decides the mode; with none the old checkbox decides (true is a chosen Winter, else Automatic). Unknown tokens present their part's fallback and are kept until that part is changed or reset. Loading never rewrites the file. Two levels: the Season row's segments pick Automatic, Choose or Off; under it Automatic shows Changes (the pace: With the real seasons, With Dereth's calendar, Every month, Every day, Every 6 hours) and Choose shows Wear (Winter, Spring, Summer, Autumn; a season not built yet is off, "Not built yet."), and Off shows neither. Choose starts on the season the world wears (Winter when that one is not built or nothing is worn); a mode keeps the other parts. A status line says what the world wears and why: off, chosen, or when the schedule next turns it (its date and days, in hours under two days). The editor toolset's `AdjustDraftChoice("Season")` still steps Off, Automatic, Winter, Spring, Summer, Autumn. Independent of Weather Effects, Surface Detail and the presets | Apply uses the committed setting only, so a failed save leaves the world alone. `UAcSeasonDomain` evaluates the schedule and resolves the effective season (ADR 0062). Requires Remastered World Art outside Original View |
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
| `controls.default_camera_distance` | Default Camera Distance | Mattekar, `MattekarUser.ini` (`DefaultCameraDistance`) | Machine | 6.0 m; 1.2-12 m (the zoom's range) in 0.2 m steps (#8415). A profile written before the key existed reads 6 m. "Use Current Distance" takes the Remastered camera's distance now (off out of world, in first person or map mode, and in Original View) | Apply; `camera.view_default` returns the Remastered follow camera to it, and a camera still at its old default moves to it (so a new session starts there); a distance the player zoomed to stays. Original View's retail camera keeps retail's default |
| `controls.gamepad_look` | Gamepad Look Sensitivity | Mattekar, `MattekarUser.ini` (`GamepadLookSensitivity`) | Machine | 1.0; 0.10-3.00. On Settings > Gamepad, as the other `controls.gamepad_*` rows are, which is there only while `ac.Gamepad` is on (#9506); kept either way | Preview; live multiplier |
| `controls.gamepad_invert_vertical` | Invert Gamepad Vertical Look | Mattekar, `MattekarUser.ini` (`bGamepadInvertVerticalLook`) | Machine | Off, right stick up looks up; boolean | Preview; live sign |
| `controls.gamepad_dead_zone` | Gamepad Stick Dead Zone | Mattekar, `MattekarUser.ini` (`GamepadStickDeadZone`) | Machine | 0.24 (XInput's own for the left stick); 0.05-0.50, both sticks | Preview; live |
| `controls.gamepad_vibration` | Gamepad Vibration Strength | Mattekar, `MattekarUser.ini` (`GamepadVibrationStrength`) | Machine | 0.6; 0-1, 0 is off | Preview; live multiplier |
| `controls.gamepad_lock_on` | Lock On in Combat | Mattekar, `MattekarUser.ini` (`bGamepadLockOnInCombat`) | Machine | Off; boolean | Preview; live |
| `controls.gamepad_light_push_walks` | Light Push Walks | Mattekar, `MattekarUser.ini` (`bGamepadLightPushWalks`) | Machine | Off, the stick only runs; boolean | Preview; live |
| `controls.gamepad_show_use` | Show What It Will Use (Use Button) | Mattekar, `MattekarUser.ini` (`bGamepadShowUse`) | Machine | On; boolean | Preview; live |
| `controls.bindings` | Action Bindings | Mattekar account section in `MattekarUser.ini` | Account | Action defaults below; valid non-reserved keys, no conflicts | Apply; input-quiescence sequence then atomic mapping rebuild |
| `interface.ui_scale` | UI Scale | Mattekar, `MattekarUser.ini` | Machine | 1.0; 0.75-1.50 | Preview; reconstruct native layout. Leaves RynthCore plugin windows to `interface.rynth_window_size` |
| `interface.rynth_window_size` | Rynth Window Size | Mattekar, `MattekarUser.ini` (`RynthWindowSize`) | Machine | 100%; 50-300% (`0.50-3.00`) in 5% steps (#10611). A profile written before the key existed reads 100% (today's size at UI Scale 100% on the same screen). Shown directly under UI Scale only while RynthCore plugins are enabled or connected on the native backend (a hidden row keeps its saved value) | Preview; `UAcRynthPanelsDomain` scales RynthLink's view independently of UI Scale, applied at once through RynthLink's magnification |
| `interface.hud_layout_locked` | (none; retired) | Mattekar, `MattekarUser.ini` (`bHudLayoutLocked`) | Machine | Kept and saved so a profile round-trips; ignored since ADR 0046 P5-1 (#2304, the user's Q3(a)) | None: the HUD unlocks only in Edit HUD mode (a session state, never saved); `ac.HudLayoutUnlocked` stays as a diagnostic |
| `interface.world_tooltip_anchor` | World Tooltip | Mattekar, `MattekarUser.ini` (`WorldTooltipAnchor`) | Machine | Bottom Right; Bottom Right/At Cursor/Off. A profile written before the key existed reads Bottom Right. Off is retail's ShowTooltips off | Apply; the world tooltip domain (`UAcWorldTooltipDomain`) reads it each frame |
| `interface.item_tooltip_comparison` | Item Comparisons | Mattekar, `MattekarUser.ini` (`bItemTooltipComparison`) | Machine | Off; boolean (the user's call of 2026-11-16: too much for a new player). A profile written before the key existed reads Off. On, an item tooltip ends with its "Compared with" section (what changes against what you wear in its place) | Apply; the item tooltip reads it each time it is built |
| `interface.examine_spell_descriptions` | Examine Spell Descriptions | Mattekar, `MattekarUser.ini` (`ExamineSpellDescriptions`) | Machine | At the End; At the End/Under Each Spell/Off (#7751). A profile written before the key existed reads At the End. Where the target's Examine details put each spell's description: together after the spell list, under each spell, or nowhere | Apply; applies the next time the Details are built (Examine, or a new selection while they are open) |
| `interface.examine_preview` | Examine Preview | Mattekar, `MattekarUser.ini` (`bExaminePreview`) | Machine | Off; boolean (#8701, a player's request; Interface > Experimental, off while a world light near the subject still tints it, #8728). A profile written before the key existed reads Off. The target's Examine details show the object turning in 3D over their lines: a shown creature, player or ground item captured alone as the world draws it, a pack item (native backend) from its model drawn for the capture alone beside the player, in the same light, else its icon. Never in Status Only | Apply; the examine preview domain (`UAcExaminePreviewDomain`) reads it each frame |
| `interface.dungeon_map_reveal_all` | Reveal Whole Dungeon Maps | Mattekar, `MattekarUser.ini` (`bDungeonMapRevealAll`) | Machine | Off; boolean (ADR 0058, the user's call of 2026-11-25). A profile written before the key existed reads Off. Off, a dungeon map shows the rooms the character stood in and faint outlines a doorway beyond them; on, every room. Exploration is recorded either way (`Saved/Mattekar/Accounts/<scope>/DungeonMaps/<player-iid>.json`) | Apply; the radar reads it each paint |
| `interface.rotate_compass_with_character` | Rotate Compass with Character | Mattekar, `MattekarUser.ini` (`bRotateCompassWithCharacter`) | Machine | On; boolean (#8743). A profile written before the key existed reads On. On, the radar turns so the facing is up; off, north is up and the player arrow turns instead. Every interface theme | Apply; the radar domain reads it each tick |
| `interface.compass_impassable_terrain` | Compass Impassable Terrain | Mattekar, `MattekarUser.ini` (`bCompassImpassableTerrain`) | Machine | On; boolean (#8743). The ACUI Compass's land map tints ground too steep to climb (the walkable limit) and open-sea landblocks red; other themes have no land map, so the row shows only while ACUI is the draft's theme (a hidden row keeps its value) | Apply; the radar domain reads it each tick |
| `interface.compass_contour_lines` | Compass Contour Lines | Mattekar, `MattekarUser.ini` (`bCompassContourLines`) | Machine | On; boolean (#8743). The ACUI Compass's land map draws height lines, 5 m apart up to 200 m across, 10 m to 500 m, 25 m beyond, every fifth heavier; shown, like Compass Impassable Terrain, only while ACUI is the draft's theme | Apply; the radar domain reads it each tick |
| `interface.enable_find_target` | Enable Find Target | Mattekar, `MattekarUser.ini` (`bEnableFindTarget`) | Machine | Off; boolean (#8743). On, Find Target lists the named objects nearby (its Nearby tab) and watches them for the names on the character's watch list (the native session lists every named object out to 240 m; retail, the radar's contacts) (saved per character in `Accounts/<token>/FindTarget/<iid>.json`), writes a green line for each new target in the chat tab its Options tab chooses (Main Chat by default, saved with the list; Main Chat while that tab is gone or its window hidden, #8790) and marks the nearest 16 on the Compass; its Options tab can also play a sound for new targets (the default chime, or a WAV file the player chooses, kept as `<iid>.wav` beside the list) and hang a green diamond over the nearest 16 in the world (both off by default); its window opens with `ui.find_target` (unbound by default). Off, the window closes and the watch stops. Every interface theme | Apply; the Find Target domain reads it each tick |
| `interface.window_docking` | Window Docking | Mattekar, `MattekarUser.ini` (`bWindowDocking`) | Machine | Off; boolean (docking confused players). A profile written before the key existed reads Off. On, docking works as ADR 0046 P3 describes. Off, a contextual window (loot, Vendor, Crafting, Housing) still opens docked beside the Inventory, but a drag never docks: its title drag detaches it at once (no hold), no Inventory edge is highlighted, a release beside the Inventory does not re-dock it, and the Inventory's drag or resize leaves its docked windows where they are as free windows for the session (not saved). Saved layouts load unchanged and loading writes nothing | Apply; the window manager reads it at each drag |
| `interface.open_inventory_when_looting` | Open Inventory When Looting | Mattekar, `MattekarUser.ini` (`bOpenInventoryWhenLooting`) | Machine | On; boolean (#8672). A profile written before the key existed reads On. On, opening a corpse or chest opens the Inventory beside the loot window (Remastered; Original View leaves the Inventory as the player has it either way). Off, only the loot window opens, undocked until the player opens the Inventory; items still go to your packs by drag, double-click or Loot All, and a vendor or trade still opens the Inventory | Apply; the window manager reads it when the loot window opens |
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
| `accessibility.highlight_unclimbable_slopes` | Highlight Unclimbable Slopes | Mattekar, `MattekarUser.ini` (`bHighlightUnclimbableSlopes`) | Machine | Off; boolean | Preview; tints the outdoor ground too steep to walk up (red by default) (the retail FloorZ rule), unlit and see-through, in Remastered and Original View (#8413). The Toggle Terrain Highlights key (`view.terrain_highlights`, unbound) hides and shows both highlights for the session |
| `accessibility.highlight_impassable_water` | Highlight Impassable Water | Mattekar, `MattekarUser.ini` (`bHighlightImpassableWater`) | Machine | Off; boolean | Preview; tints the landblocks that are all deep water, which players cannot enter, the same way (magenta by default, #8413) |
| `accessibility.terrain_highlight_distance` | Terrain Highlight Distance | Mattekar, `MattekarUser.ini` (`TerrainHighlightDistance`) | Machine | 60 m, 20-150 m in 5 m steps | Preview. Sets the horizontal radius around the character for both highlights. The tint fades across the outer quarter of the radius. |
| `accessibility.slope_highlight_color` | Slope Highlight Color | Mattekar, `MattekarUser.ini` (`SlopeHighlightColor`) | Machine | Red; Red, Orange, Yellow, SkyBlue, Blue or Magenta. No white: it vanishes on snow | Preview; the slope highlight's tint in Remastered and Original View (#9967) |
| `accessibility.water_highlight_color` | Water Highlight Color | Mattekar, `MattekarUser.ini` (`WaterHighlightColor`) | Machine | Magenta; the same colours | Preview; the water highlight's tint in both views (#9967) |
| `accessibility.terrain_highlight_opacity` | Highlight Opacity | Mattekar, `MattekarUser.ini` (`TerrainHighlightOpacity`) | Machine | 100%, 40-130% in 10% steps | Preview; scales the opacity of both highlights in both views. At 100% slopes are tinted 59% and water 47%, the same in both views (#9967) |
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
| `gameplay.modern.early_auto_target` | Early Auto Target | Mattekar, `MattekarUser.ini` (`Modern.EarlyAutoTarget`) | Machine | Off; check box (ADR 0060), Faithful in Original View. Native backend only | Apply; live. When Auto Target is enabled in melee or missile stance, picks the next eligible target once the server confirms the current target's death (#7283) |
| `gameplay.modern.nearest_melee_target` | Auto-target nearest in melee | Mattekar, `MattekarUser.ini` (`Modern.NearestMeleeTarget`) | Machine | On (ADR 0060), Faithful in Original View. Native only | Apply live. Melee Auto Target prefers the nearest living enemy within reach, then the closest on radar (#8529) |
| `gameplay.modern.closest_missile_target` | Auto-target closest (missile) | Mattekar, `MattekarUser.ini` (`Modern.ClosestMissileTarget`) | Machine | Off (ADR 0060), Faithful in Original View. Native only | Apply live. Missile Auto Target picks the closest living enemy on radar (#8529) |

The `gameplay.modern.*` rows sit under Settings > Gameplay > Modern Behaviour, whose intro reads "Options to
modernize the way the game feels outside Original View. Original View behavior doesn't change." Each row is a check
box, with its own registered default and a description is one short, plain sentence saying what a ticked box does, with no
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
| HUD element look | Same store (`visible`, `scale`, `opacity`, and the element's own `options`: the vitals' `layout`, the fellowship's `stamina` and `mana`, the Radar's `remote_arrow`, [format](ui/layout-profile-format.md) "Element options") | Same profile files | Character, following the account default | Shown, 1, 1; scale 0.75-1.5 and opacity 0.25-1.0 in steps of 0.05; each option its first choice (Stacked; the fellowship's stamina and mana Hidden; the Remote Arrow Hidden) | Set from Edit HUD's element menu; written by Done; Reset element removes the entry |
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
| `move.run` | Gameplay/digital | Left Shift | Right Shift | Yes |
| `move.jump` | Gameplay/digital | Space | None | Yes |
| `combat.toggle` | Gameplay/digital | Backtick | X | Yes |
| `combat.sit` | Gameplay/digital | C | None | Yes |
| `world.use` | Gameplay/digital | F | Left mouse double-click gesture | Yes |
| `camera.look` | Gameplay/digital hold plus Mouse 2D gesture | Right mouse | None | Yes (a mouse-look button) |
| `camera.zoom` | Gameplay/axis 1D | Mouse Wheel | None | Yes |
| `camera.shoulder` | Gameplay/digital | V | None | Yes |
| `original_view.toggle` | Gameplay/digital | G, F7 | None | Yes |
| `view.terrain_highlights` | Gameplay/digital | None (unbound) | None | Yes |
| `ui.inventory` | UI/digital | B | None | Yes |
| `ui.character_sheet` | UI/digital | K | None | Yes |
| `ui.social` | UI/digital | O | None | Yes |
| `ui.magic` | UI/digital | P | None | Yes |
| `ui.journal` | UI/digital | L | None | Yes |
| `ui.map` | UI/digital | M | None | Yes |
| `ui.chat_focus` | UI/digital | Enter | None | Yes |
| `ui.chat_start_slash` | UI/digital | The key that types "/" on the keyboard layout | None | Yes |
| `ui.chat_start_at` | UI/digital | The key that types "@" on the keyboard layout | None | Yes |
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
| `selected.examine` | Gameplay/digital, retail | T | None | Yes |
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
| `select.closest_unopened_corpse` / `.next_unopened_corpse` | Gameplay/digital, retail | None | None | Yes |
| `select.use_closest_unopened_corpse` / `.use_next_unopened_corpse` | Gameplay/digital, retail | None | None | Yes |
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

Beside `ui.chat_focus`, `ui.chat_start_slash` ("Start Chat Command (/)") and `ui.chat_start_at`
("Start Chat Tell (@)") open the chat entry with "/" or "@" typed there as its first character (after
any draft the entry holds; review C9-3, #8569), only while the game has the keyboard. Every preset binds
each to its layout key (shown as "/" and "@"): whichever key types the character on the player's
keyboard layout (Shift+2 for "@" on a US layout, AltGr+Q on a German one). A key the player binds to
another action with exactly those modifiers stays that action's. Unbound, the key reaches the game (a
player who draws their own chat over RynthLink), in Original View too; bound to another key, that key's
release opens the entry with the character. The layout key binds to its own action only, with no
modifiers. While the entry has the keyboard, Up and Down recall the lines sent before (review C9-5).

`ui.chat_entry_toggle` switches the keyboard between the main chat entry and the world,
retaining the draft. Classic and Original View bind it to Tab. `ui.floating_chat.1` through
`.4` toggle chat windows 1 to 4, on Alt+1 through Alt+4 in those sets. In Original View they are retail's four floating
chat windows, with their numbered buttons. In Remastered (#10035) each key owns one window of Chat's: it hides or shows
it, saved in the layout profile as Edit HUD's "Show on the HUD" is; it makes the window when there is none ("Window 2",
showing chat and what Decal plugins send to that floating window), and pops it out again after it was returned to Chat.
A window the player popped out themselves takes the lowest free number
([the layout profile format](ui/layout-profile-format.md#chat-tabs)). A key that can't make its window says why in chat.
Modern leaves these five actions unbound.

`ui.chat_window_toggle` (unbound in every preset; #8565) hides the Chat window, or shows it again,
saved in the layout profile as Edit HUD's "Show on the HUD" is. Hidden Chat still receives every line
(the log and RynthLink subscribers), and Enter or a start key shows it while the entry has the keyboard.
In Remastered none of these keys acts while a text field has the keyboard, except that the entry's own key, where it
types nothing (Tab), leaves the chat entry (#10083).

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
  place), the held keys with the engine's state beside the OS's (a key held in one and not the
  other is marked `MISMATCH`), what an Original View entry that has not shown yet is waiting for, the player's place as an
  `@teleloc` line, the camera pose, the selection, the nearest objects,
  quality, resolution, Decal and the log's last lines (never an account name, password or token).

It shows the folder centre-screen and copies it to the clipboard. `ac.BugSnapshot` does the same, and
`ac.BugSnapshot.Restore <folder>` teleports there (admin) and sets the saved camera pose. A screenshot of
Original View shows retail art, so it stays local. The held camera keys turn the camera around the character (as
a left-button drag does; it swings back behind a moving character), tilt it and move it in or out;
`camera.view_default` puts it back behind the character at its default distance (Default Camera Distance, #8415) and
tilt, and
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
Binding schema 7 (#8410) gives `move.run` Right Shift as its second key in the same way, so
either Shift walks (retail's factory map bound only Left Shift). Original View keeps the
retail keymap's own walk keys. Binding schema 8 (#10473) gives `selected.examine` T in the same way,
only where it has no key at all (Classic has retail's E).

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

### Gamepad play

`ac.Gamepad` (#9506) switches play by gamepad: on by default in every install and the editor, and 0 turns it off. It
needs the native backend. Off, the `gamepad.*` and `camera.recenter` actions are neither mapped nor listed, Settings has
no Gamepad page, and only pad buttons the player bound by hand act.

On, a mouse and keyboard player sees no difference until a pad is used: hints, pictures, the pointer, the first-time
controls picture and vibration all follow the device used last (`FAcInputDeviceTracker`). A stick counts as used past its
dead zone and only when it moves, so one that is stuck or leant on gives the mouse and keyboard back; it still moves the
character or the camera until its dead zone is raised or the pad is unplugged. In the shells, some controls the keyboard
otherwise skips (lobby rows, dropdowns, a question's answers) take its focus, from a click or Tab.

On, `AcGamepad::DefaultButtons` (`AcGamepad.cpp`, the one table to edit) gives unbound pad buttons their actions:

| Button | Action |
|---|---|
| Left stick | Move, facing where the camera looks (`gamepad.move`), below |
| Right stick | Look around (`gamepad.look`). While LB is held: up zooms closer, down farther, below |
| A | Use the target the player chose, or what is in front with none near enough to use (`gamepad.use`), below. With another player targeted, held 0.25 s: the wheel of player actions |
| B | Close a window, else stop the attack and clear the target (`gamepad.cancel`) |
| X | Medium attack, or cast the selected spell in magic mode; hold for power. In peace, open or fold the details of the target (`selected.examine`); on an enemy that is held 0.25 s, and a tap starts the fight, below |
| Y | Jump; hold to charge |
| LB / RB | Previous / next target: hostile ones in a combat stance, people (other players too), corpses and things to use in peace. LB acts as it is let go, and not after a zoom |
| LT / RT, held | A set of eight item shortcuts (`gamepad.cross_left`, `gamepad.cross_right`), below |
| D-pad up / down | Nearest target (in peace another player only when there is nothing to use) / toggle combat. In the magic stance up held opens the spell tabs, below |
| L3 / R3 | Autorun / lock on to the target, or recenter the camera with none (`camera.recenter`), below |
| D-pad left | Back into an open window, else the free cursor on or off (`gamepad.cursor`), below. In the magic stance the previous spell |
| D-pad right | Inventory. In the magic stance the next spell |
| View | World Map, as it is let go; held 0.25 s, the wheel of windows (`gamepad.windows`), below |

LB, RB and D-pad up take what the player sees before anything else: on screen, with no wall between
(`AcGamepadSight::FindInSight`, asked at the press). In peace the monsters in sight are among their targets, counted 4 m
farther away than they are, so someone to talk to just as near comes first; one out of sight is no target there. From a
target out of sight the step starts at the nearest in sight, unless the last press was under 3 s ago, so quick presses still
reach everyone. A lock, target mode and a spell that helps others do not ask what is in sight.

LB held gives the look stick to the zoom (#10644, `FAcGamepadZoom`): it neither turns nor tilts the camera, and stays off it
after LB is let go until it is back in the middle. A stick already pushed at the press goes on looking around for the first
0.25 s, so a quick tap in mid-turn still picks a target. It follows whichever button has Previous Target, and only while
that button has nothing else to do: in a window, with the free cursor and while a target or a piece is chosen for a spell or
an item it does what it does there. With a trigger held first, and in Original View, it does not zoom and picks at the press.

What A picks by itself is selected but does not hold the next press, which looks again at what is in front; a target
chosen with LB, RB, the D-pad, a lock or the mouse does, and a corpse only until it has been opened. A looks 4 m ahead,
then for a corpse still to be opened within 8 m on any side, on the same floor and behind no wall
(`AcCore::FindUseTarget`, `AcGamepadLoot::FindBehindWalls`).

Before the press, thin pale corners mark what A will use, with A's picture, the verb and the name under them
(`UAcGamepadUseHintDomain`; `controls.gamepad_show_use`, on by default). The native worker answers with the same pick the
press makes (`FindUsePickLocked`), and it selects and sends nothing. When the target the player chose is what A uses, only
the line shows. Nothing shows where A does nothing, while a window, cursor, prompt or held attack has the pad, in a portal,
or in Original View.

While an item waits for its target, the same prompt stands at the selected target if A would use the item on it or give it:
"Use Sturdy Iron Key on Door", "Give Letter to Agent" (without the item's name where both are long). The other buttons
stay in the line at the foot. With the setting off, or the target out of view, A is in that line too
(`UAcTargetedUseDomain::DescribeGamepadAim` words both).

With another player targeted, a tap of A acts as it is let go, and A held 0.25 s opens a wheel over that player
(`HandleGamepadPlayerPress`, `UAcGamepadPlayerDomain`): the wheel of windows' look and handling, without its chat button.
Clockwise from the top it has Trade, Examine, Tell, Add Friend, Swear Allegiance and Recruit (`AcPlayerActions`), each the
action the target panel, the chat or the Social window already has. The places never move: what can't be done now is grey,
says why in the middle while marked, and does nothing. Tell opens the on-screen keyboard with the player's name filled in;
swearing asks first, as from the Social window. That a player is in another fellowship, or takes no requests, only the
server knows. The wheel closes when the target changes or goes. The foot line says "Hold: Player Actions".

- A corpse counts as opened once it has been, or once the game refused it, so one that can't be looted does not hold A.
  This lasts until the corpse or the session is gone.
- Opened ones come last for A, LB and RB. A opens one again only with no unopened corpse within 15 m.
- After a corpse is closed with things left in it, the first LB selects that one wherever the cycle stands, so LB, A goes
  back into it, until another container opens. In a combat stance LB does so only with no monster to fight in range.
- LB and RB reach corpses within 25 m, in a combat stance only once no monster is left.
- Pressed again on the way to a corpse, A changes nothing. A walk broken off with the stick leaves the corpse unopened, and
  within 3 m of there the next A goes on to the same one.
- The server refuses a use while the character stands up from the last item, so a press then is sent again for up to 2 s,
  or until the stick moves.

While X holds a melee or missile attack, D-pad up and down choose its height, a step at a time (`HandleGamepadAttackHeightPress`,
`EAcNativeCombatInputKind::Height`): the attack goes there when X is let go, and so do the next ones until it is changed or
the weapon put away, which is medium again. D-pad left and right step the power or accuracy slider by a sixth, as retail's
keys do, and go on while held (`HandleGamepadAttackPowerPress`, `StepGamepadAttackPower`); the slider stays there for the
next attacks. The held attack goes at the slider then: it builds on to a higher value, and one already charged past a lower
value goes at that value. With the slider left alone, holding on past it still charges further, as in retail. With the
advanced combat interface the held attack goes at its charge, and only the slider changes. Held 0.25 s, a line at the foot
of the screen names both. While the attack is held the D-pad does nothing else, at the slider's ends too. Only the button on
Attack Medium does this; Attack High and Attack Low on a button of their own keep their heights.

With a helpful spell selected that is cast on others (`UAcGamepadCrossDomain::HelpsOthers`), LB and RB in the
magic stance step through the fellows in range first, in the fellowship's order (#10029), then the other players, near to
far, and then the hostile ones, locked on or not; a player is never locked on to. From the enemy of the fight the first
press goes to the first of them, not to the next enemy. With a helpful item spell (below) the player is a target too,
before all the others: from nothing targeted, LB and RB start there. With any other spell no player who can't be attacked
is stepped to. Pets take no spell in retail.

The last friend (a player who can't be attacked, or a fellow) and the last enemy selected are remembered apart (#10029,
`FAcGamepadSides`, `ReturnToTarget`). In a fight, selecting a spell for others goes back to that friend, and selecting an
attack spell to that enemy, once it has stayed selected 0.2 s or X casts it; an item that waits for its target goes to the
friend at once, in peace too, and the enemy is back when it is used or called off. A lock on that enemy comes back with it
(`FAcGamepadLockOn`), unless another enemy was picked, the lock let go or the weapon put away meanwhile. Enemies passed with
LB and RB on the way to a friend count for neither. Only one still there and in radar range (25 m for an item) is gone
back to; else the selection stays. A helpful item spell (below) and one for the player alone leave the target as it is.

X with a helpful item spell (Impenetrability, a bane, Blood Drinker: one the client also casts on the player, for the server
to pass on to what the player wears or wields) needs no target (#10024, `AcCore::FindHelpfulSpellTarget`): it goes on another
player who is targeted and can't be attacked, or is a fellow, on an item of the player's own that is selected and that the
spell is for, and else on the player. An enemy stays targeted and locked on. Held 0.25 s, when one of the player's things suits
the spell, it asks which piece (`FAcGamepadSpellAim`): LB and RB step through the player, those pieces and the shields carried
(a shield can't be worn with a caster, so a cast on the player never reaches one in the magic stance), A casts on the one
named at the foot of the screen, X on the player, B leaves; another spell or stance leaves too. Such a spell is cast as X is
let go when there is a piece to choose. Every other spell, a wielded caster's own too, is cast on the selected target as X
goes down.

X pressed while a spell is being cast, or while the stance is still being taken, keeps that one cast (#10116,
`FAcNativeNextCast`): the latest press only, sent when the server says the running cast is done, never earlier and never twice.
It is dropped when that cast fails for more than a fizzle, when the character is moved, on another target (for a spell cast on
the target), on another stance, with B, on opening a window or losing the pad, and 4 s after the press. Keyboard and mouse
casts wait for nothing, as before.

With an attack spell selected, the Auto Target option works in the magic stance as it does in the others (#10117,
`FAcNativeNextCast::SetOptions`): when the enemy dies or is gone, or something attacks with nothing targeted, the next enemy
is targeted. Nothing is cast by it. Taking the stance targets nothing, and with a helpful spell selected the target stays the
player's. By keyboard and mouse Auto Target rests in the magic stance, as in retail.

In peace a tap of X on an enemy (attackable, no player) takes the stance of what is wielded and attacks at medium height and
the slider's power (`FAcNativeCombat::DrawAndAttack`). With a caster it casts the selected spell when that is one to attack a
creature with, and otherwise only takes the stance. Held 0.25 s, X opens or folds the enemy's details as it does on anything else.

A text field that has the keyboard, such as chat's, holds the pad's other buttons back: B or View leaves it first.

While a trigger is held, a set of eight slots shows over the action bar and the D-pad and face buttons press them, each
four clockwise from its left. LT has item shortcuts 1-8, RT 9-16 and both together 17-18, in every stance
(`FAcGamepadCrosses::ShortcutOf`). A button pressed under a trigger does nothing else, and letting go of a trigger does
nothing. The slots are the item shortcut bar's own (`UAcGamepadCrossDomain`).

In the magic stance the D-pad has the spell bar (`HandleGamepadSpellPress`, run by `UAcGamepadSpellsDomain`):

| Button | In the magic stance |
|---|---|
| D-pad left / right | The spell before / after the selected one (`gamepad.spell_previous`, `gamepad.spell_next`); held, repeats and speeds up. The bar scrolls to it |
| D-pad up, tapped | The nearest target (`gamepad.target_nearest`), as in any other stance, as the button is let go. With the spell tabs on another button, that button has no tap |
| D-pad up, held 0.25 s | The wheel of the eight tabs (`gamepad.spell_tabs`): the right stick marks one, letting go opens it; with nothing marked, or with B, nothing changes |
| D-pad down | Leave the stance, as in any other |
| X | Cast the selected spell; a helpful item spell on yourself or on the friend targeted, and held to choose one piece of gear |

Past a tab's last spell comes the first of the next tab that has any, and before its first the last of the previous one;
that takes a press of its own, so a held button stops at the tab's end. A wielded caster's own spell is the place before
the first. Every tab keeps its selected spell, and one that never had any opens on its first. A line at the foot of the
screen names the selected spell and its tab. While the tab wheel is open the left stick goes on moving the
character and the camera rests until the right stick is let go. With a split spell bar all this follows the window that
shows the tab. The Inventory and the free cursor have no button of their own in this stance: held View opens any window,
or goes back into an open one, and a tap of View goes to a question that waits on the HUD, else to the World Map.

While the movement stick is pushed the character faces where the camera looks, or the target it is locked on to
(`FAcGamepadMovement`), so turning the camera steers it as mouse look does. Only movement a keyboard player has is sent, at
AC's own speeds:

| Left stick | Movement |
|---|---|
| Up, within 22.5 degrees | Run |
| Down, within 22.5 degrees | Backstep |
| Within 22.5 degrees of sideways | Sidestep |
| The 45 degrees between | Run or backstep with a sidestep, as W with a sidestep key |

A push keeps what it does 6 degrees further, and has to come as much nearer to change, because every new direction breaks
off a repeating attack, as a key does. A push that begins with the character turned more than 50 degrees away turns it first,
at 720 degrees a second, so it never starts off the wrong way. The stick only runs, whatever Run as Default Movement says;
Settings > Gamepad > Light Push Walks (off) makes a light push walk, and Gait Modifier (`move.run`), held on a key or a
pad button, walks either way. With the stick at rest the camera orbits freely, except that Autorun goes where it looks. A
heading alone sends nothing: position updates keep retail's cadence.

Locked on (`FAcGamepadLockOn`, given its target by `UAcGamepadLockOnDomain`), the camera is kept toward the target, and the
heading that follows it yields to the server's own turns (`bHeadingYields`). The right stick still tilts the camera. Anything that can be attacked can be locked on in a
combat stance; in peace any creature, but no player. The lock goes with the selection, to the game's own next target after
a kill too; while it lasts, LB and RB step only among targets it can hold. It ends with
R3, B, no target for a second, 40 m, three seconds out of sight, a portal, death, or the mouse and
keyboard; the camera stays where it was. Settings > Gamepad > Lock On in Combat (off) turns it on by itself in a combat
stance, until R3 lets go for the rest of that fight. While locked, the markers around the target close into corner brackets, and
the target panel has brackets too.

An item that needs a target (a healing kit, a key) waits for one: a line at the foot of the screen names the buttons, and
the pad's other actions rest until it is chosen (`HandleGamepadAimPress`, `UAcTargetedUseDomain::DescribeGamepadAim`):

| Button | While an item waits for its target |
|---|---|
| A | Use it on the selected target; when that is none, only a message says so. Never opens, loots or talks |
| X | On yourself, for an item that allows it (Y when X is the use, cancel or target button) |
| LB / RB, D-pad up | Previous / next / nearest within 25 m of what the item takes: players for a kit, the fellows first in the fellowship's order; doors and chests for a key |
| B | Cancel, in a window too, before it closes anything |
| LT / RT and a slot | Cancel, and use that slot's item, unless it is the same one |

In the Inventory A uses it on the item under the mark, or on yourself with the mark on the main pack; on anything else, and in
every other window, A does nothing to an item but say to choose a target. View goes back to the
game with the item still waiting; the open windows then draw nothing until the target is chosen or the choice given up
(`UAcHudPanel::SetLookedPast`), and are as they were after. Sticks, jump and the wheel go on as before. A spell never waits like this; X
chooses for it, above.

While a pad is in use, a target in the world stays the target whatever is done to items in the windows
(`UAcBridgeInput::KeepsGamepadTarget`): selecting, using, wearing or inspecting one does not take its place, so plugins that
read the selection go on seeing the one in the world. With no such target, and always with the mouse, the item is selected as
in retail. Inspect in an item's menu shows the item with its details open in the target panel either way
(`UAcTargetHudWidget::Inspect`); over a target in the world it stays there until the pad goes back to the game, or the windows
close, and the panel then shows the target again, its details open or folded as they were.

Give in an item's menu names who gets it. With nobody suitable targeted it is "Give to...", and the target is chosen as
above, among other players, vendors and those who can't be attacked (`AcCore::IsGiveTarget`); A gives, B goes back to the item.

Held, View opens a wheel of the menu bar's eight entries (`FAcGamepadWheel`, run and drawn by `UAcGamepadWheelDomain`), in
the world and over a window. Either stick or the D-pad marks one; letting go of View, or A, opens it. With nothing marked,
or with B, nothing opens. A window that is open already is marked by a bar on its rim, and choosing it goes back to it; an
entry the menu bar greys out is greyed here and does nothing. The world goes on, but the character and the camera rest
until both sticks have been let go; autorun and a lock on a target stay as they were. The mouse, a shell menu or leaving
the world closes it. On a button that does nothing else the wheel opens at once; on any other it leaves the tap to the
action there, so sharing a button with it is no conflict (`bSharesButton`).

Y on the open wheel is chat. The chat entry, opened by it, by a tell or by Focus Chat bound to a pad button, brings the
on-screen keyboard while a pad is in use (`UAcGamepadTypingDomain`), and so does a text field the free cursor clicks. The
character stands meanwhile, the entry keeps what was typed when the keyboard is closed, and the pad goes back to what it had:

| Button | On-screen keyboard |
|---|---|
| D-pad, left stick | Step over the keys; in chat, up from the top row brings back earlier lines |
| A / X / Y | Type / delete / space |
| LB / RB | Move the caret |
| LT / RT | Shift (twice: capitals) / symbols |
| Start | Done; in chat, send |
| R3, right stick | In chat, the next channel that can be spoken in / read back |
| B, View | Close |

A window that opens while a pad is in use has the pad, with a mark on one item or control (`FAcGamepadFocus`, run by
`UAcGamepadCursorDomain`; `FAcGamepadCursor` is the pointer under it). The system's own pointer is away while
the pad was used last and the game is in front, in the shells as in the world: not drawn, and over no button
(`FAcGamepadPointer`); the mouse or a key brings it back where it was. With a window open and the mouse used last, the
pad's first press only takes the window, whatever the button, and does nothing else. It opens on the first item, or where the window
was last left. The character and the camera rest meanwhile, and a line along the foot of the screen names the buttons:

| Button | In a window |
|---|---|
| D-pad, left stick | Step to what is that way, into the window beside it too; held, repeats, speeds up and stops at the end of the list |
| A | An item's obvious action (use, equip, take, take off, store, sell; add, for a vendor's goods; put on the spell bar, for a spell); any other control, press it |
| A, held 0.3 s on an item | Pick it up; then step, A puts it down and B puts it back. On a vendor's goods, go on adding, by 10 and 100 in time |
| X | The item's or the spell's menu, stepped the same way; an item's has Put on Shortcut, below |
| Y | The window's main action (Loot All, Buy, Cast the marked spell); one that takes something away (Sell, Accept a trade, pay for a house where no question follows) is held 0.6 s, a ring filling round its picture |
| LB / RB | Previous / next tab; in the Inventory, pack; at a vendor, category |
| LT / RT | Previous / next part of the window (equipment, items, packs), then the next window, where it opens |
| Right stick | Scroll |
| R3 | More detail in the tooltip, on the free cursor too |
| B | Put back, else answer a question no, else what Escape closes |
| L3 | The free cursor on or off, below |
| View | Back to the game with the window left open, as it is let go: an open menu closes and a window's question is answered no; D-pad left returns to it. Held, the wheel, below |

In a corpse or a chest (`FAcGamepadLoot`) every press of A takes the item that was under the mark when the button went down,
and the mark stays where it is, on the next one. The item leaves the list at once; the game takes one at a time, so up to
three more wait. Stepping the mark, B or a refusal drops those that wait, and a refused item is back in its place with the
reason in the window's status line. Taking the last item, or a Loot All that took everything, closes the container; a house's own
chests and hooks stay open. B closes the container and the Inventory that opened with it in one press, even in the middle of
Loot All; an Inventory that was open before stays.

A question in a window is stepped too, on Cancel first when the answer can't be undone. Asked how many, left and right
change it by 1 (faster when held), up, down, LB and RB by 10, and LT and RT go to the least and the most. A line of a
vendor's trade is one stop: left and right change a purchase by 1, LB and RB by 10, and A takes the line off; its -, +
and remove buttons show for the mouse and the free cursor only. Where the Inventory and the window docked to it have no room
side by side, the one the mark is in comes to the front, and B still closes the docked one first. In the packs A sells, with
no "Sell" in the hints for what the vendor is known not to buy. A menu's
entry that is off can be stepped to, for its reason; A does nothing there. What A does to an item is settled when it
goes down, and stays the same while a chest or a vendor is open. A on a text
field opens the on-screen keyboard. Every kit window is stepped with nothing of its own; what a window adds is in its
`DescribeForGamepad` (`AcGamepadWindow.h`). Salvage, Housing and Trade are filled from the Inventory, so while it is open
they leave the mark there (`OpensOn`), where A adds an item and Y does the window's main action. Taking the last item out
puts it back there.

A hint that names what to press names the pad's button while a pad is in use, and changes with the device
(`AcShellGamepad::ForDevice`, `FollowDevice`); with the switch off it is always the mouse's.

On the character sheet the row under the mark is the selected one, so its cost shows with no press. A on an attribute, a
vital or a trained skill goes to the +1 button, and there each press raises it by one (held, once); +10 is under it, B goes
back to the row, and nothing else leads there. A on an untrained skill asks whether to train it, on Cancel first, and on a
title makes it the character's.

In Social the member under the mark is the selected one, and A goes into the tab's buttons, on what is done with that
member first (dismiss, kick, break, tell, remove); B goes back. Stepping over members leaves the target in the world
as it is, which Recruit and Swear are about; X targets the member. With another player targeted, Y recruits them or swears
to them, named on the button line. An invitation or an oath asked on the tab that shows is answered first, from Decline, as
one on the HUD is. In the Journal the text of the contract under the mark shows beside the list, where the right stick
scrolls it, and X asks to abandon it. On its pages A opens the one under the mark and X deletes it. Among a window's
buttons (`FAcGamepadWindow::Actions`) Y does nothing, and once the row they were about is gone the mark goes back to the list. In any
window, when the control under the mark turns off, the mark goes to what is beside it, and from such a button back to its row.

The Map is looked at through a ring in its middle, which the map moves under (`FAcGamepadView`, `FAcGamepadWindow::FView`):

| Button | On the Map |
|---|---|
| Left stick | Move the map |
| D-pad | On to the next place in sight that way; in a dungeon with several levels, up and down change the level shown |
| A | What a click does to the place in the ring; over nothing, lets go of a selected one |
| X | The map's menu there: a marker, copy the coordinates |
| Y | Back to the player, on the player's own level in a dungeon; zoom, search and filters stay as they are |
| LT / RT, right stick | Zoom out and in |
| Right stick, pressed | The list of recalls, as the Recall button opens (`FAcGamepadWindow::Other`; elsewhere it shows the details of what is marked) |
| LB / RB | Previous / next of the search field, the filters, Dereth's map and the dungeon's |

Pushed lightly, or let go, the ring is drawn onto a place just ahead (`PullReach`, `PullSpeed`, `PullPush`); nudged off a
place it stays off. At rest it names the place beside it, and a zoom, or A's flight there, keeps that place in it. The Map
opens on the player, whose own arrow the ring goes wider about and leaves clear. A marker's form is stepped through alone: Y saves it, B cancels it.

What the game asks by itself on the HUD (an invitation to a fellowship, an oath of allegiance, the server's Yes or No, a
notice to close) is stepped before anything else while a window has the pad, on the answer that changes nothing first, as
soon as the player has nothing in hand; B gives that answer. In its first 0.5 s neither A nor B answers it: a press then was
meant for the window. While the pad plays the game a question never takes it: a line under it names the button that goes to
it (D-pad left, View in the magic stance) and, for the server's own, the one that says no or OK (B); answered, the pad is the game's again. A panel
says what it asks in `DescribeGamepadQuestion`.

A on a spell in the spellbook goes to the real spell bar with it (`FAcGamepadSpellPlacer`), to the first free place of the
open tab; out of the magic stance the bar shows just for that, and a moment more to show where the spell went. RT, as the way to the window's next part, goes to the bar with
nothing in hand, to change what is on it. Nothing is sent that a mouse's drag there could not send, but for a move from one
tab of a single bar to a place on another.

| Button | On the spell bar, from the spellbook |
|---|---|
| D-pad left / right, left stick | Along the tab |
| D-pad up / down | The tab before / after, empty ones too; up held: the wheel of tabs |
| A | Puts the spell in hand there, the rest moving along, and goes back to the spellbook, or stays on the bar with one picked up there; with nothing in hand, picks up |
| Y | Takes the marked spell off the tab |
| B | Puts nothing: back to the spellbook, or a spell picked up on the bar back to its place |
| LT | With nothing in hand, back to the spellbook |

The spell tabs are read outside the magic stance only while the switch is on. Put on Shortcut, in an item's menu while a pad
is in use, asks which button is to use it (`FAcGamepadItemAsk`): the picture of the item shortcuts opens, and the player holds
LT, RT or both and presses the button that will use it later. B cancels, and nothing pressed there uses anything. The item
there gives way, and a slot that holds a spell is not offered. On the Effects tab A pins the effect to the HUD or
unpins it; on the Components tab it asks how many to keep.

The free cursor is for what can't be stepped through: the HUD, a plugin's window, and Chess and the barber, which open
with it. L3 gives it over a window, and any D-pad press goes back to stepping; with no window open D-pad left
does either. Using the mouse puts mark and cursor away, using the pad brings them back.

| Button | Free cursor |
|---|---|
| Left stick | Move it: slow for a light push and over a control, faster the longer it is held at the edge |
| Right stick | Scroll |
| A | Left button: press, or hold to drag |
| X | Right button: an item's menu |
| Y | Double-click: use, wear, stage |
| LB / RB | Previous / next tab of the window under it |
| B | Drop a drag, else what Escape closes, else the cursor itself |
| D-pad | Back to stepping, over a window |
| View | Back to the game |

The triggers keep their sets. It is Slate's stand-in cursor: the desktop's own is hidden, never moved. It presses only
the interface, never the world, though an item dragged out may be let go over the world. The System Menu and Settings
take the pad themselves.

These are laid over the player's set at run time and never saved. A hand binding wins: in the first slot it replaces its
action's default, in Second it is one more button (the default's own button there just moves it to that slot). Either way
its button leaves the action that had it, but for the Window Wheel, a hold, which shares its button with what a tap does.
Clear on a pad slot therefore shows the default again; bind the button to something else to be rid of it.
Settings > Gamepad holds the sticks' settings and two buttons for every action a button can do (not Mouse Look, the
wheel's Camera Zoom or the arrow keys' camera; Move Camera In and Out zoom), each drawn as its picture; Controls then
lists only keys. A press on a binding takes the next button, Start cancels, X clears the focused one, and the status line
names an action left without a button. Its Reset puts the sticks and every pad binding back and leaves the keys.
Original View keeps retail's controls and takes none of them.

The controls picture (`AcGamepadControls`, `SAcGamepadControls`) is a pad with every button named by what it does now,
the player's changes included, and what the triggers open. The System Menu ("Gamepad Controls") and the Gamepad page
("Show Controls") open it, and any button closes it without doing anything else. It also comes up by itself once per
computer (`MattekarUser.ini`, `bGamepadControlsSeen`), when a pad has been in use for a calm moment in the world at peace;
a hit, a combat stance, a menu or a portal takes it down, and the sticks move the character under it
(`UAcGamepadControlsDomain`). `ac.Gamepad.Controls` is -1 for that, 0 for never and 1 for once in every run, which
records nothing; the editor shows it only with 1.

The pad vibrates (`UAcGamepadVibrationDomain`) for a hit taken, by the share of health it cost; for a critical hit
landed, or one that takes a quarter of the target's health; for a fall that hurts; for death; and for a new level.
Each is under a second and a stronger one is never cut short by a weaker one. Damage over time does not shake it. It
plays only while the pad is the device used last and the game takes its buttons, so a menu, a pause, a portal, another
program in front, a log-off or a change of pads stops it; only the strength's own slider shakes once, wherever it is
moved. It goes through the player controller's force feedback.

While a pad is the device used last, the camera keeps the yaw the player gave it: only the recenter action, or an
arrival through a portal, puts it behind the character. `UAcBridgeInput::GetLastInputDevice` says which device that is,
for button pictures. A pad is read through XInput; another make of pad works through Steam Input.

The same switch plays the screens before the world: the server lobby, character select, the character creator, and
Settings and the System Menu opened from them. The pad's layer over them is `FAcShellGamepad` (`AcShellGamepad.h`); each
screen's own part is in its `*Gamepad.cpp` or `*ShellPad.cpp`. While the pad was used last, the focused control always
shows it: a light stands around a button, while the chosen row dims and the main button's own glow goes out
(`FAcUiPadLight`). A line along the foot of the view names the buttons:

| Button | Before the world |
|---|---|
| D-pad, left stick | Go to the control that way; on a stepper, slider, color row or dropdown, left and right change it |
| Right stick | Turn the figure sideways, or zoom up and down: one at a time (`FAcStickAxis`) |
| A | Press the control; on a text field, open the on-screen keyboard; on a selected server, Play |
| B | Back one step, page or prompt |
| LB / RB | Previous / next page, character or create step |
| LT / RT | In the creator, the panel on the left / right |
| Start | The System Menu; from the on-screen keyboard, Done |

On the on-screen keyboard X deletes, Y is a space, LB and RB move the cursor, LT is shift and RT shows the symbols.
Deleting a character still takes typing its whole name (ADR 0020).

Settings has two levels (`FAcSettingsPadPane`): the categories, and the page beside them.

| Button | On the categories | In the page |
|---|---|---|
| A | Into the page, to its first option | Turn a checkbox over, open a list, type, change a key, press a button |
| D-pad, left stick | Up and down step the categories; right goes into the page | Up and down step the options; left and right change the value, or go to the button beside |
| LB / RB | Previous / next category | The same, staying in the page |
| B | Close Settings; with changes waiting, "Apply your changes?" first (B stays; Start asks too) | Back to the categories |
| X / Y | - / Apply | Clear a key / Apply |

An option is one stop, outlined as a whole row, and one that is off is a stop too. While the pad is in the page the page
itself holds the keyboard, never a control, and a control that gets it (a search result) becomes the option the pad is on.
The -/+ buttons beside the sliders are hidden while a pad is in use, their space kept, and the
category of the page shown has a filled plate. Up from the first option is the
search field, down from the last the buttons under the page. In the menus of one column (the System Menu, the categories,
an open list, the buttons of the lobby and character select) a new press goes round the ends; a held direction stops there.

`ac.Gamepad.Sim` (editor) plays a pad from a script and shows its state and both motors on screen, to check this with no pad attached:
`ac.Gamepad.Sim ls=0/1 wait=2 +Y wait=0.4 -Y ls=0/0`. `to=0.5/0.3` steers the free cursor to that share of the view.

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
| 6 | AllowGive | On | Allowlist (#9757); Gameplay > Social |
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
| 24 | DisplayAllegianceLogonNotifications | Off | Allowlist (#9637); Gameplay > Chat |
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
| 52 | HearPkDeathMessages | Off | Allowlist (#9637); Gameplay > Chat. ACE turns it on for a new character, as retail captures show |

### Production gameplay allowlist

| Stable id | Player-facing label | Native index and polarity | Description |
|---|---|---|---|
| `gameplay.show_helm` | Show Helm | 47, direct | Shows the helm or head gear this character wears; the server sends the new appearance to everyone around. |
| `gameplay.show_cloak` | Show Cloak | 50, direct | Shows the cloak this character wears; the server sends the new appearance to everyone around. |
| `gameplay.display_allegiance_logon_notifications` | Show Allegiance Logons | 24, direct | Shows a line in chat when your monarch, your patron or one of your vassals logs in or out. The server sends them only while it is on. |
| `gameplay.hear_pk_death_messages` | Listen to PK Death Messages | 52, direct | Shows a line in chat when one player kills another, wherever it happens. Off, the native session drops the line. |
| `gameplay.accept_allegiance_requests` | Accept Allegiance Requests | 1, inverted `IgnoreAllegianceRequests` | Allows other players to send allegiance requests to this character. |
| `gameplay.accept_fellowship_requests` | Accept Fellowship Requests | 2, inverted `IgnoreFellowshipRequests` | Allows other players to send fellowship requests to this character. |
| `gameplay.accept_trade_requests` | Accept Trade Requests | 3, inverted `IgnoreTradeRequests` | Allows other players to open secure trade with this character. |
| `gameplay.allow_give` | Let Other Players Give You Items | 6, direct | Off, an item another player hands you is refused, and they are told you are not accepting gifts. The server decides. |
| `gameplay.drag_item_on_player_opens_secure_trade` | Drag Item on Player Opens Secure Trade | 23, direct | Dropping an item on another player offers it in a secure trade. Off, the item is given at once. |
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
(`UMattekarGameUserSettings`). The Status Only tile is a windowed game window too: from
`BeginTemporaryWindow` to `EndTemporaryWindow` its size is neither stored nor confirmed,
also when the game closes as the tile (#9822).
