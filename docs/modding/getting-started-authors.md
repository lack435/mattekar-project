---
title: Making a UI mod
description: Build, test and package a Mattekar interface mod -- a new panel, logic with hotkeys, a colour theme, or all of them.
audience: mod authors
---

# Making a UI mod

A Mattekar UI mod is a small Unreal Engine content plugin. It can add **panels** to the
player's screen, built in the editor's widget designer, **logic** that runs with no panel, and
**theme overlays** that recolour every window. A mod carries no native code: its behaviour is Blueprint, and it
sees the game only through Mattekar's versioned interface API. To install mods instead, see [Installing UI mods](getting-started-players.md).

The repository includes a working example, `ue/Mods/AcSampleUiMod`: a panel that shows the
interface API's version, logic that counts presses of a hotkey, and a green-blue theme. This guide makes a mod called `CompassPlus`;
use your own name throughout.

## What you need

- **Windows** and a machine that can build Unreal Engine 5 (a lot of disk space and time on
  the first build).
- **The Mattekar source**, set up with `setup.bat` as
  [docs/setup.md](https://github.com/lack435/mattekar-project/blob/main/docs/setup.md)
  describes. That builds the engine and the editor. The engine is a fork of Epic's, so your
  GitHub account must be linked to Epic Games first; setup.md says how.
- **Mattekar installed** with Mattekar Setup, to try your mod the way players will.
- To test a panel in the editor with live game data, a running game server and client
  ([docs/running.md](https://github.com/lack435/mattekar-project/blob/main/docs/running.md)).
  Theme overlays don't need one.

There is no separate mod SDK yet: you author inside the Mattekar project.

## 1. Create the mod

Make a folder `ue/Mods/CompassPlus/` with a descriptor `CompassPlus.uplugin`:

```json
{
	"FileVersion": 3,
	"Version": 1,
	"VersionName": "1.0",
	"FriendlyName": "Compass Plus",
	"Description": "A bigger compass for Mattekar.",
	"Category": "Mattekar UI mod",
	"CreatedBy": "Your name",
	"CanContainContent": true,
	"Modules": [],
	"Plugins": [
		{ "Name": "AcBridge", "Enabled": true }
	]
}
```

- **The folder name, the file name and the mod's name are the same**, and they become your
  content path (`/CompassPlus/...`).
- **Pick a name nobody else uses.** A mod named like any plugin Mattekar ships is refused; a
  short prefix of your own (`ZedCompassPlus`) keeps you clear.
- **Keep `"Modules": []`.** A mod with a native code module is refused; Blueprint logic is
  fine.
- Leave out `EnabledByDefault`. The sample sets it to `false` only to keep itself out of
  Mattekar's own builds; the packaging step enables every mod it packages.

Start the editor and the mod appears in the Content Browser under its name.

## 2. Make a panel

1. In the Content Browser, create a **Widget Blueprint** in your mod's `UI` folder and pick
   **AcHudPanel** as its parent class. Every mod panel must derive from it; Mattekar skips
   any other class.
2. Design it in the widget designer. Mattekar's own styled controls are under the
   **Mattekar** palette category.
3. In the graph, get the game's data from **Get Ui Model**. That's the only way in:
   - **Gate on Get Ui Model Version.** The API only grows, and a newer Mattekar never removes
     what you use.
   - **Subscribe to events** such as **On Selection Changed**, **On Combat Hit**,
     **On Chat Message**.
   - **Read** getters such as **Get Selection** and **Get Radar**.
   - **Act** only through the provided actions (**Select**, **Examine**, **Send Chat**,
     **Cast Spell**).
   - **Your own character** (version 17): **Get Player** gives the active buffs with their time
     left, the spells you know, attributes, skills and your items, with events such as
     **On Effects Changed** and **On Cast Ended**, and the actions **Equip Item**,
     **Unequip Item**, **Use Item** and **Request Combat Mode**. Each getter answers false
     while its list is not loaded yet: treat that as "unknown", never as "none". A buffing
     mod, for example, waits for **Get Active Effects** to answer true, compares each buff's
     **Remaining Seconds** with a threshold, equips a wand with **Equip Item**, enters magic
     with **Request Combat Mode**, casts with **Cast Spell**, and on the native client (where
     **Get Activity** reports **Casting Known** as true) waits for **On Cast Ended** before the
     next cast; on the retail client **Casting Known** is false and **On Cast Ended** never
     arrives, so pace casts with a timer or watch **On Effects Changed** instead. Set
     `MinUiModelVersion=17` for such a mod.
   - **Nearby world objects** (version 18): **Get Nearby** gives the named objects the session
     knows around the character (up to 240 m on native, cleared on portal and logoff), with
     getters **Is Loaded**, **Get Objects** and **Find Object** (returning false while not
     loaded), live **Distance** and **Relative** offsets as of the call, and events **On Object
     Appeared**, **On Object Left**, **On Object Changed** and **On Loaded Changed**. The first
     getter call or event binding starts the gather, and **On Loaded Changed** tells you when
     the list is ready. Binding any nearby event keeps the list alive until your panel is
     destroyed; without a bound event, the list expires 5 seconds after the last getter call,
     so a mod that polls on a slower timer should bind **On Loaded Changed** to keep it warm.
     Set `MinUiModelVersion=18` for such a mod.
   - **Chat commands, local lines and system messages** (version 19): **Get Chat** lets your
     panel register its own slash commands (**Register Command** / **Unregister Command** /
     **Get Registered Commands**), write local-only lines prefixed `[Mod: <YourMod>]` into the
     player's chat (**Write Local Line**, with `Normal`, `Positive`, `Warning` and `Error` tones,
     a 300-character limit and flood protection), and read recent game system messages (**Get
     Recent System Messages**, returning false while out of world, with **bRefusal** exposed on
     `FAcUiSystemMessage`). Mod commands take only `/word` (never `@word`, which always bypasses
     mods so players can reach plugins or custom server commands), cannot override built-in
     game/server commands or another mod's word, are never triggered by **Send Chat**, and are
     removed automatically when your panel closes or you log off. Set `MinUiModelVersion=19` for
     such a mod.
   - **Background object appraisal** (version 20): **Get Appraisals** lets a mod call **Request**
     for any item, container, corpse, vendor item or creature without changing the player's target
     or opening a window, and read the full result (item properties, weapon/armor numbers, spells,
     requirements, workmanship/material, creature level/attributes, and raw server properties by
     numeric id via **Find Int Property** / **Find Float Property** / **Find String Property** /
     **Find Bool Property** / **Find Int64 Property**) from **On Appraisal Finished** or **Get
     Cached**. Every optional field or group has an explicit `b*Known` flag so unknown is never
     mistaken for zero, requests share one server-paced queue that yields to the player's own
     examine, and pending requests cancel automatically when your panel is destroyed. Set
     `MinUiModelVersion=20` for such a mod.
   - **World containers and taking items** (version 21): **Get Inventory** lets your mod open and
     close corpses, chests, and storage containers without changing the player's target (**Open
     Container**, **Close Container**), read the open container and its items including sub-packs
     (**Get Open Container**, **Get Container Contents**, **Find Container Item**, returning false
     while not loaded or still loading), watch **On Container Opened** / **On Container Contents
     Changed** / **On Container Closed**, and take full or partial stacks into the backpack or a
     named pack (**Take Item**). A `true` return means only that the request was queued; **On Action
     Finished** always follows, exactly once per accepted request (even while your panel is hidden),
     with status `Done`, `Refused` (with `Reason` and `ServerError`), `TimedOut`, `Gone`, or
     `Interrupted` (when the player acted first or the request was cancelled). Requests share one
     paced queue that yields to the player. Set `MinUiModelVersion=21` for such a mod.
   - **Inventory item actions** (version 22): **Get Inventory** also lets your mod organize and
     act on owned items on the same shared paced queue: **Move Item**, **Split Stack**, **Merge
     Stacks**, **Use Item** (refuses items that need a target instead of opening target mode),
     **Use Item On Target** (without changing the player's target), **Drop Item**, and **Give
     Item** (without changing the player's target). Items the player marked Protected are refused
     on **Drop Item** and **Give Item** unless the player enables **Settings > Interface > Allow
     Mods to Act on Protected Items** (**Can Act On Protected Items** reports the setting). Set
     `MinUiModelVersion=22` for such a mod.
   - **Saved settings** (version 23): **Get Mod Storage** keeps text, numbers and yes/no values for
     your mod (**Set Number**, **Get Number** and so on), for this character or for **All
     Characters**. Reading a name you never saved gives the default you pass. A **Set** answers
     false when it was not kept (too much, or a character setting with no character in the world).
     The game writes the file; you never touch one. Don't keep passwords in it.
   - **Hotkeys** (version 23): name each in your mod's ini (step 4), then **Get Mod Hotkeys** >
     **Bind Hotkey** with its Id and a function that takes the hotkey and **Pressed**. The player sees and
     changes the key in **Settings > Controls**, under **Mods**. The key in your ini is only a
     suggestion: one that already does something stays as it is and your hotkey starts with none, so show
     **Get Hotkey Text** rather than a fixed key.

The full list of events, getters and actions, with the version each arrived in, is in
[The contract mods build against](https://github.com/lack435/mattekar-project/blob/main/docs/ui-mods.md#the-contract-mods-build-against).

### Logic without a panel

A mod that only does things, or whose work should go on with its panel closed, needs no panel
(version 23):

1. Create a **Blueprint Class** in your mod and pick **AcUiModLogic** as its parent.
2. Use its events: **On Started**, **On Entered World** and **On Left World** for each character, and
   **On Stopped**. **Get Ui Model** works there as in a panel, and so do timers.
3. List it under `LogicClasses` in step 4.

It runs from the moment a character enters the world until they leave; set **Lifetime** to
**Session** in the class defaults to keep it across characters. When it stops, or mods are turned off,
Mattekar takes back its events, commands, hotkeys and timers. If you put a widget on the screen from
it yourself, remove it in **On Stopped**. A panel reaches it with **Get Mod Logic**.

## 3. Make a theme (optional)

Create a **Data Asset** of class **Mattekar UI Theme Overlay** in your mod. Under **Colors**,
map theme tokens (`color.accent`, `button.fill`, and so on) to colours (`#rrggbb`, a palette
name, or `base@alpha`), each with a normal and a high-contrast value. Leave a value empty to
keep Mattekar's.

- **A wrong value costs only that value:** Mattekar keeps its own colour for that token.
- **Legibility is checked:** if a colour pair falls below the readability rules, Mattekar
  warns but still applies it. Check yours.

The tokens and rules are in
[Theme overlays](https://github.com/lack435/mattekar-project/blob/main/docs/ui-mods.md#theme-overlays).

## 4. Declare what the mod adds

Create `ue/Mods/CompassPlus/Config/DefaultCompassPlus.ini`. Mattekar reads this file to
register your mod, so players never edit a settings file:

```ini
[UiMod]
MinUiModelVersion=23
+WidgetClasses=/CompassPlus/UI/WBP_Compass.WBP_Compass_C
+ThemeOverlays=/CompassPlus/UI/DA_CompassTheme.DA_CompassTheme
+LogicClasses=/CompassPlus/Logic/BP_CompassLogic.BP_CompassLogic_C
+Hotkeys=(Id="Toggle",Name="Show or Hide the Compass",Key="Ctrl+Shift+J")
```

- **`MinUiModelVersion`** is the lowest interface API version your mod needs. An older
  Mattekar skips the mod's additions with a warning.
- **Paths** are the asset path plus `.AssetName`; a widget or logic class adds `_C`. List only
  what you made.
- **`Hotkeys`**: `Id` (letters, digits and `_`) is what the player's key is saved under, so never
  rename it. `Name` is what the player reads in Settings. `Key` is the key you suggest, and may be
  left out. Up to 16 hotkeys and 16 logic classes.

## 5. Try it in the editor

The editor doesn't load mods from their declarations by itself, so it never shows the sample by
surprise. To see yours while you work, name it in `ue/Config/UserGame.ini`, a file of your own
that git ignores (create it):

```ini
[/Script/AcBridge.AcUiModDomain]
+DeveloperMods=CompassPlus
```

Start the editor again: it now treats the mod as installed, with everything its ini declares. Do
so again after changing the ini. Theme overlays apply as soon as the editor starts. Panels and
logic start in Play-In-Editor once a character is in the world, and the log says
`mod logic ... started`.

## 6. Get the mod kit for your target release

A mod is built against the Mattekar release players run. Each release publishes a **mod
kit**, a zip of a few megabytes:

```
https://download.mattekar.ac/player/releases/VERSION/modkit.zip
```

`VERSION` looks like `2026.10.06.1`. Your own install's version is in
`%LocalAppData%\Mattekar\current.json`. Build against the oldest release you want to
support: a mod keeps working in later releases until something it uses is removed or
renamed, or Mattekar moves to a new engine version.

## 7. Build and package

Building uses the Development editor (`MattekarEditor Win64 Development`); build it once if
you've only used another configuration. Then, from the repository folder:

```
py tools\ui_mod_pak.py cook ue\Mods\CompassPlus\CompassPlus.uplugin --kit C:\Users\<you>\Downloads\modkit.zip
mkdir out\ModRelease
py tools\ui_mod_pak.py install ue\Mods\CompassPlus\CompassPlus.uplugin --root out\ModRelease
```

`--root` must be an existing folder (any empty one will do).

- **`cook`** checks that the kit matches your engine, then builds the mod. A kit from a
  different engine is refused, since players' Mattekar would refuse the mod too.
- **`install --root`** writes the finished mod to `out\ModRelease\Mods\CompassPlus\`: its
  descriptor, its config file and its packaged content.

Zip **that `CompassPlus` folder**, and that zip is what you share.

## 8. Test it like a player

Install straight into your own Mattekar and start it:

```
py tools\ui_mod_pak.py install ue\Mods\CompassPlus\CompassPlus.uplugin --root %LocalAppData%\Mattekar
```

Then run Mattekar Setup and choose **Your mods**. It should say **Loaded the last time
Mattekar started**. If it doesn't, it shows the reason, and
[Installing UI mods](getting-started-players.md#when-a-mod-doesnt-load) explains each one.

## Before you share it

- [ ] The folder, the `.uplugin` and the mod have the same, distinctive name.
- [ ] `"Modules": []`, and the descriptor doesn't disable the mod.
- [ ] `Config/DefaultCompassPlus.ini` lists every panel, logic class, hotkey and theme, with `MinUiModelVersion`
      set to what you use.
- [ ] Your mod works with its hotkeys on other keys, or on none.
- [ ] Built with `--kit` against the oldest release you support.
- [ ] Tested from a fresh `install --root`, with **Your mods** showing it loaded.
- [ ] Your theme still reads well with High Contrast on.

When a new Mattekar release moves to a newer engine, download its kit, build again and
share the new zip.
