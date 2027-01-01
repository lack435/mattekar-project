---
title: Installing UI mods
description: Add, check, turn off and remove interface mods in Mattekar.
audience: players
---

# Installing UI mods

Mods change Mattekar's interface: a mod can add new panels to your screen or recolour every
window with a theme. This page covers installing and managing them. To make one, see
[Making a UI mod](getting-started-authors.md).

## Before you start

- **Mattekar must be installed** with Mattekar Setup. Mods go in the folder for the channel
  you play. New installs use `%LocalAppData%\Mattekar-stable`,
  `%LocalAppData%\Mattekar-beta` or `%LocalAppData%\Mattekar-test`. Existing installs
  keep their original folder, usually `%LocalAppData%\Mattekar`.
- **Only install mods from people you trust.** Mattekar refuses a mod that brings its own
  program code, and checks each one before loading it. A mod's panels can still run their
  own interface logic, though, and mods are not reviewed or signed by the Mattekar project.

## Install a mod

1. **Download the mod** and unzip it. You get one folder named after the mod, for example
   `CompassPlus`, with a file of the same name inside it: `CompassPlus.uplugin`.
2. **Open your Mods folder.** Run Mattekar Setup for the channel you play and choose
   **Your mods**, then **Open the Mods folder**. You can also open `Mods` in that channel's
   install folder in File Explorer. Create it if it isn't there.
3. **Move the mod's folder into it,** so you end up with
   `Mods\CompassPlus\CompassPlus.uplugin` under the install folder. Don't put the mod's
   files straight into `Mods`, and don't nest the folder twice (`Mods\CompassPlus\CompassPlus\`).
4. **Start Mattekar** as usual. The mod loads when the game starts; its panels appear once
   your character enters the world.

Updates to Mattekar keep your mods: they live outside the folders an update replaces.

## Mod chat commands

A mod can add its own slash commands (such as `/mymod`) and write local messages prefixed with
`[Mod: <ModName>]` that only you see. Built-in game and server commands cannot be overridden by
a mod. If a mod's `/word` ever clashes with a Decal/RynthCore plugin or a custom server command,
type `@word` instead: lines starting with `@` always skip UI mods and go straight to plugins
and the server. Type `/help <word>` to see a mod command's description.

## Mod hotkeys

A mod can have keys of its own. They are in **Settings > Controls**, under **Mods** just
above the spell slot keys, where you change or clear them like any other key. A mod never takes a key that already does
something: its row then says **None** until you choose one. Mod hotkeys don't work in Original View.

## Mod settings

A mod can remember its settings, for each character or for all of them. They are kept apart for each
mod, and stay when you turn mods off, update or remove the mod. To clear one mod's settings, close
Mattekar and delete the mod's folder in `Saved\Mattekar\ModData` under the install folder.

## Check that a mod loaded

Run Mattekar Setup and choose **Your mods**. Each installed mod shows what happened the
last time Mattekar started:

- **Loaded the last time Mattekar started.** Mattekar accepted the mod and gave it to the
  game. A theme shows from the start; new panels appear once your character is in the
  world. If you still don't see what it adds there, the mod itself may be broken: ask its
  author.
- **Not used yet.** Mattekar hasn't started since you added it.
- **Not loaded the last time Mattekar started**, followed by a reason. Mattekar skipped it. See
  [When a mod doesn't load](#when-a-mod-doesnt-load).

## Turn mods off

- **Until you turn them back on:** in Mattekar Setup, choose **Your mods** and untick
  **Load mods when Mattekar starts**. Tick it again to bring them back.
- **For one start:** if your launcher lets you add command-line arguments, add `-nomods`.

If Mattekar stops starting properly after you add a mod, turn mods off and start it again,
then remove the mod you added last.

## Remove a mod

Delete the mod's folder from that channel's `Mods` folder.

## When a mod doesn't load

The **Your mods** page gives the reason. What to do about each one:

| Reason | What it means | What to do |
|---|---|---|
| it has no *Name*.uplugin | The folder's name doesn't match the `.uplugin` file inside it, or the files are nested one folder too deep | Make the folder name match the `.uplugin` file's name, directly inside `Mods` |
| it was cooked by engine *x*; this build is *y* | The mod was built for a different version of Mattekar's engine | Get a version of the mod built for your Mattekar |
| it names no engine version | The mod wasn't packaged with Mattekar's mod tools | Ask the mod's author for a packaged version |
| it takes the name of a plugin this build ships | The mod's name clashes with part of Mattekar itself | Ask the author to rename the mod |
| it declares a module | The mod brings its own program code, which Mattekar never loads | Don't use it: UI mods can't include program code |
| it disables itself | The mod's own settings switch it off | Ask the author for a fixed version |
| its descriptor does not parse, or names a key twice | The mod's `.uplugin` file is damaged | Download the mod again |
| -nomods given / turned off in setup | Mods were turned off for that start | Tick **Load mods when Mattekar starts**, or leave out `-nomods` |
| this build has no readable shipped_plugins.json | Your Mattekar install is incomplete | Run Mattekar Setup to repair it |

Some mods also need a newer Mattekar than you have. Those load, but add nothing until you
update Mattekar.

If you ask for help, include the log the reasons come from:
`versions\<version>\game\MattekarHost.log` inside the channel's install folder (lines starting
`[host] mods:`). Your current version is in that folder's `current.json`.
To watch that log while the game starts, hold **Shift** when you
launch Mattekar (or add `-console` to the launch): a console window opens beside the game
and shows each line as it is written.
