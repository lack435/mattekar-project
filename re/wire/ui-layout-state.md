# UI layout state

Where the 2015 client keeps the layout of its in-game windows and its UI lock, how it reads them at login and how it
saves them. Element trees and anchoring are in [ui-panels.md](ui-panels.md); the player module's wire format is in
[player-description.md](player-description.md#gameplay-options-archive) and its save-back message in
[player-state-actions.md](player-state-actions.md#character-options).

There are three sources, applied in this order:

1. The gameplay layout's own anchoring, for the screen size (defaults).
2. The player module's per-window options, which the server stores with the character.
3. A local layout file, when one is found at login; it then replaces step 2 for positions and sizes.

The UI lock is a character option (server side). Nothing here is in `UserPreferences.ini`.

The core implements this note in `AcUiLayoutState.h`: the gameplay windows and their default boxes
(`FindUiGameplayWindows`), the per-window options (`FindUiWindowOptions`, `SetUiWindowPosition`, `SetUiWindowSize`),
the lock bit (`IsUiLocked`), the layout files (`ParseUiLayoutFile`, `FormatUiLayoutFile`, `MakeUiLayoutFileName`) and
the order the sources apply in (`PlaceUiWindow`). `FPlayerStateActions` keeps the save-back timing.

## The windows

`gmGamePlayUI` builds the gameplay layout `0x21000005` (`classic_gameplay`, root `0x10000495`, 800 x 600) at the screen
size. Its children are the in-game windows. Each one names its window id in property `0x1000007E`, which keys its
saved options, and the layout files name it by a four-letter tag:

| Element | Tag | Window id | Default box (800 x 600) | Edges | What |
|---|---|---:|---|---|---|
| `0x1000049A` | SBOX | `0x10` | 0, 0, 800 x 600 | 1111 | the 3D view |
| `0x10000601` | CHAT | `0x08` | 0, 500, 410 x 100 | 1221 | main chat (Z 600) |
| `0x10000505` | FCH1 | `0x02` | 0, 35, 250 x 104 | 0000 | floating chat 1, hidden |
| `0x1000050E` | FCH2 | `0x03` | 0, 145, 250 x 104 | 0000 | floating chat 2, hidden |
| `0x1000050F` | FCH3 | `0x04` | 0, 255, 250 x 104 | 0000 | floating chat 3, hidden |
| `0x10000510` | FCH4 | `0x05` | 0, 365, 250 x 104 | 0000 | floating chat 4, hidden |
| `0x100005F7` | EXAM | `0x07` | 180, 128, 310 x 400 | 2211 | examination, hidden |
| `0x100005FA` | VITS | `0x0B` | 0, 0, 160 x 58 | 3132 | stacked vitals |
| `0x100006D5` | SVIT | `0x11` | 0, 0, 460 x 26 | 3132 | side-by-side vitals |
| `0x100005FD` | ENVP | `0x06` | 0, 400, 610 x 120 | 3231 | vendor, trade and loot |
| `0x100005FF` | PANS | `0x09` | 490, 128, 310 x 372 | 2211 | the panel frame (inventory, character, spells and the rest) |
| `0x10000603` | TBAR | `0x0A` | 490, 500, 310 x 100 | 2211 | toolbar |
| `0x10000611` | INDI | `0x0C` | 0, 0, 150 x 30 | 1122 | indicators |
| `0x10000613` | PBAR | `0x0D` | 95, 400, 610 x 25 | 1112 | power bar |
| `0x100006B5` | COMB | `0x0F` | 0, 400, 610 x 90 | 3231 | combat bar |
| `0x100006D2` | RADA | `0x0E` | 680, 0, 120 x 140 | 2112 | radar |

Each window's own layout (for example the toolbar's `0x21000070`) supplies its contents; the gameplay layout only
places it. With no saved state the anchoring of ui-panels.md places each window for the screen size: at 1024 x 768 the
toolbar lands at (714, 668), the radar at (904, 0), the main chat at (0, 668) and the stacked vitals centred at
(432, 0), as the live client shows.

Where windows overlap, they stack as siblings under the gameplay root (ui-panels.md "Draw order": Z level descending,
then read order ascending, so the last one drawn is on top). None of the gameplay elements sets its own Z level
(incorporation flags `0x1E`), so each takes its window layout root's: the 3D view's is 9999, the main chat's is 600,
and every other window's is 0. The order is fixed: no window comes forward when it is clicked or shown. Bottom to top:

| Z | Read order | Window |
|---:|---:|---|
| 9999 | 1 | SBOX, the 3D view |
| 600 | 9 | CHAT, main chat |
| 0 | 2 | RADA, radar |
| 0 | 3 | PBAR, power bar |
| 0 | 4 | INDI, indicators |
| 0 | 5 | COMB, combat panel |
| 0 | 6 | VITS, stacked vitals |
| 0 | 7 | SVIT, side-by-side vitals |
| 0 | 8 | TBAR, toolbar |
| 0 | 11-14 | FCH1 to FCH4, floating chats |
| 0 | 15 | PANS, panels window |
| 0 | 16 | ENVP, environment panel |
| 0 | 17 | EXAM, examination |

The gameplay root's keyboard (read order 10) and admin (18) children name no window id. So where the spellcasting bar
reaches under the toolbar (at 1024 x 768 its last tab, VIII, and its Cast button), the toolbar covers it and takes the
pointer there.

## Saved options in the player module

The player module's gameplay property collection holds property `0x1000008C`, an array of per-window structs
(`0x1000008B`). `PlayerModule::GetChatOptionStructure` (VA `0x5D6450`) returns element `window id - 1`, growing the array
with empty structs up to it (within the array descriptor's maximum) and creating the array when absent. A window reads a
field with `InqChatWindowOption` (VA `0x5D6690`) and writes one with `SetChatWindowOption` (VA `0x5D66C0`), which marks
the module dirty when the value changed. Fields by property name:

| Name | Type | Meaning |
|---|---|---|
| `0x10000086`, `0x10000087` | i32 | the window's left and top, in pixels from the gameplay root's corner |
| `0x10000088`, `0x10000089` | i32 | its width and height |
| `0x1000008A` | u8 | visibility |
| `0x10000080`, `0x10000081` | f32 | the window's two opacities (never read; the global options of the same names are, below) |
| `0x1000007F` | u64 | a chat window's text-type filter |

- **Reading** (the windows' `UpdateFromPlayerModule`; the radar's at VA `0x4DA4F0`, the toolbar's at VA `0x4D0830`, the
  chat's at VA `0x4F4580` reads only the filter): with both coordinates present the window moves there; with both sizes
  present it resizes (within its own limits); visibility shows or hides it. A field that is absent leaves the default.
  Position and size are skipped while the player system's layout-file flag (`+0x240`) is set (below).
- **Writing**: a window's `MoveTo` and `ResizeTo` overrides store the new box at once. The radar's `MoveTo`
  (VA `0x4D9F50`) first clamps the position so the window stays inside its parent, then writes `0x10000086` and
  `0x10000087`. The toolbar's `ResizeTo` (VA `0x4D0A90`) writes `0x10000088` and `0x10000089`.
- **Visibility** (`0x1000008A`, a byte: 1 shown, 0 hidden): eight windows keep it, and only these:
  - the main chat (`0x08`);
  - the floating chats (`0x02`-`0x05`);
  - the toolbar (`0x0A`);
  - the indicators (`0x0C`);
  - the power bar (`0x0D`).

  Each reads it in its `UpdateFromPlayerModule` at login, beside its position and size: present, it shows or hides the
  window; absent, the window keeps its layout default. Each writes its current visibility back when the player logs
  off, before the logoff save sends the module, whether or not it changed. Opening or closing a window writes nothing at
  that moment (a floating chat toggled by its key, Alt+1, stored no option). A floating chat's own `SetVisible`
  override (its vtable `+0x18`, VA `0x4CF620`) is the exception: it shows or hides the window and stores the new value
  at once. Either way the logoff stores the window's visibility as it then stands, so a window's saved visibility is the
  one it had at the last logoff. The other windows never read or write the field. These are:
  - the panels window, the vitals and the side-by-side vitals;
  - the radar, the combat bar and the examination window;
  - the environment panel and the 3D view.
- **Opacity** (`0x10000080`, `0x10000081`; the DAT's `Option_DefaultOpacity` and `Option_ActiveOpacity`): the
  per-window fields of these names are never read or written by the 2015 client. The global gameplay options of the
  same names, f32 properties at the archive's top level, are another matter: the Options window's Chat page writes them
  ([ui-options-chat-config.md](ui-options-chat-config.md)), and at login every gameplay window inquires them with
  `PlayerModule::InqOption` (VA `0x5D5E20`). Only the five chat windows apply them, through their setters
  (`ChatInterface::SetDefaultOpacity` VA `0x4F4820` for the resting value, `SetActiveOpacity` VA `0x4F48A0` for the
  active one; the main chat's read sites are at VA `0x4D35C9` and `0x4D3603`). Without them a floating chat keeps
  `ChatInterface`'s constructor values, 0.5 at rest and 1.0 while active, and the main chat rests at 1.0, as the live
  client's main chat read (1.0 at rest, 1.0 active), so it never fades. Nothing reads them again within the session.
  `UserPreferences.ini` holds no opacity.
  - **Active** means the pointer is over the window, or its own chat entry holds the keyboard.
  - **The fade:** on each tick, the current opacity moves toward the target by 5% of the gap between the two values
    (`ChatInterface::ListenToGlobalMessage`, VA `0x4F44A0`).
  - **The setters** keep the resting value at or below the active one.
  - **Where it applies:** one alpha on the window's whole surface (`ChatInterface::SetOpacity`, VA `0x4F3D80`).
  - **The values live in the window:** `ChatInterface` `+0x600` resting, `+0x604` active, `+0x608` current, after the
    window id at `+0x5FC`. A saved per-window value therefore changes nothing in this client.
- **Sending**: a dirty module goes to the server as a `0x01A1` snapshot 480 seconds after the first change, or at once
  when the options page is saved or the player logs off ([player-state-actions.md](player-state-actions.md)). The
  server stores the snapshot with the character and returns it in the next login's PlayerDescription. A layout moved in
  one client therefore appears in another client of the same character after the save.

## The UI lock

`PlayerModule::LockUI` (VA `0x5D4330`) is bit `0x01000000` of the module's second options word: player option 51 (bit 56
in the table of player-state-actions.md). `SetLockUI` (VA `0x5D4340`) changes the bit only when it differs; option 51 is
one of the immediate options, so the change is sent as `0x0005` (option 51, enabled) at once. The radar's lock button
(`0x10000619`) and the `@lockui` command (VA `0x571180`) toggle it. A change raises global message `0x0D`; each floating
window then shows its locked frame and hides its drag and resize bars, or the reverse (the toolbar's
`UpdateLockedStatus`, VA `0x4D0210`; the radar's lock button state `0x10000063` locked, `0x10000064` unlocked).

### SmartBox edge frame

The gameplay layout places the SmartBox (SBOX, the 3D view) behind the other windows. Its own layout supplies
the frame as resize bars around the SmartBox box. The top and left bars straddle the viewport origin in the
default placement. Stock draws the bars while the UI is unlocked, leaves the edges clear on lock, and restores
the bars at the same positions on unlock.

In the 1024 x 768 stock check, the saved SmartBox extended past the right and bottom of the viewport. The visible
pieces were the upper-left corner and the four-pixel top and left strips. The viewport clipped the pieces outside
it. Original View departs from stock here (#7145): it fits a saved SmartBox to the screen like any other window, so every
resize bar can be reached. The frame art belongs to the Original View gameplay overlay.

The bars resize the SmartBox like any window's resize bars; it has no drag bar. Each `ResizeTo` and `MoveTo` sets the
render viewport to the new box (`SmartBox::SetMode`, then `Render_Set3DView`), so the world renders only inside it and
the rest of the screen is black under the other windows. The SmartBox writes nothing to the player module: a resize lasts
the session, a layout file (`@saveui`, `#auto`) carries its line, and the next PlayerDescription or screen size returns
its layout box. Nor does it read the module: its wrapper (`UIElement_SmartBoxWrapper`) has no `UpdateFromPlayerModule`,
so a box stored for window `0x10` (by an older Mattekar build, often at 1920 x 1080) never places it, and the 3D view
still fills a larger screen (#7342). Loading a layout file stores no box for it either. Original View follows this (#7145): its bars take presses, the scene renders into the box, and picking
maps the pointer through it. Its DAT maximum (3000 pixels) does not hold it short of a wider screen (#7091).

## Local layout files

The client can also keep layouts in text files beside `UserPreferences.ini` (the directory of the preferences file
`UserPreferences::SetDefaultFile` records, VA `0x437510`; on a default install `Documents\Asheron's Call`).

- **Names** (`gmGamePlayUI::CreateScreenLayoutPath`, VA `0x4EB320`): the name `#auto` makes
  `UI-<world>-<character>-<width>-<height>.txt` from the world's name, the character's name (with any `+`) and the
  gameplay root's size (`"%sUI-%s-%s-%d-%d.txt"`), for example `UI-ACEmulator-+Futigofe-1024-768.txt`; an empty name makes `UI-Default.txt`; any other name `N` makes `N.txt`.
- **Format**: one line per window, the tag in angle brackets then `X:%d Y: %d W: %d H: %d` (screen pixels), for the 16
  tags in the table in that order. `SaveScreenLayout` (VA `0x4EB9E0`) writes every window's current box; a saved file
  from the live client at 1024 x 768 reads, for example, `<TBAR> X:714 Y: 598 W: 310 H: 132`.
- **Loading** (`LoadScreenLayout`, VA `0x4EB580`): each line that parses with five fields and a known tag resizes that
  window, then moves it. Unknown tags and other lines are skipped. The window's own `ResizeTo` and `MoveTo` run, so the
  loaded boxes are also written to the player module's options. Visibility is not in the file. The function returns 1
  when the file opened.
- **Bounds for RADA, TBAR, EXAM and PANS**: the stock move clamps each coordinate from zero to the screen dimension
  minus the window dimension. At 1024 x 768 a loaded X of 1700 placed the radar at 904 and the toolbar and
  examination window at 714. A loaded X of -1700 and Y of 1700 placed each at X 0 and at Y 628, 668 and 368
  respectively. The panels frame loaded with X and Y both 1700 moved to X 714 and Y 396.
  A 1024 x 768 stock layout-file load also clamped CHAT, VITS, SVIT, ENVP, INDI, PBAR and COMB to the bottom right.
  The four floating chat rows kept their out-of-range coordinates in that take.
  Original View applies this recovery to every hosted window. It fits the restored size within the window's DAT
  limits and the available viewport, then clamps the corner using the resulting size. If the viewport is smaller than
  the window's minimum size, its top-left corner stays reachable. This covers the player module at login and a loaded
  layout file.
- **When**: `@saveui [name]` saves and `@loadui name` loads (VA `0x4EC290`, `0x4EC2C0`). When the PlayerDescription
  arrives (`RecvNotice_PlayerDescReceived`, VA `0x4EC2F0`) the client loads `#auto` and sets the player system's flag
  `+0x240` when that file opened, so the windows' own reads of the module's position and size are skipped. A screen
  size change (global message `0x0E`) loads `#auto` again, and nothing else reads the module: the gameplay root
  re-anchors each window from its layout box by its edge modes (ui-panels.md, "Placing elements"), so every window
  takes the new size's layout box, the 3D view frame (SBOX, 1111) filling the screen, except the floating chats
  (0000), which keep their boxes. `#auto` lines for the new size win over those. The saved boxes return only with the
  next PlayerDescription, fitted as above. Original View follows this when its viewport resizes, as PIE going
  fullscreen does (#7091).
- **Commands** (`/` or `@`): `saveui` and `loadui` take one name at most, of at most 15 characters; `saveautoui` and
  `loadautoui` save and load `#auto`, and `lockui` turns the UI lock (above), all three without arguments. Success is
  silent. A refused command does nothing and shows one transient line (type `0x1A`, centre-screen and in chat): more
  words than the command takes, "Please use @help <command> for proper usage."; a 16-character name or longer, "The
  file name must be 16 characters or less." (#5964).

## Window controls

A floating window moves and resizes through its own children: drag bars, resize bars, and a locked frame that takes
their place while the UI is locked.

- **Drag bar** (element type 2, `UIElement_Dragbar`; registered at VA `0x46CC20`, created at `0x46CB00`). It moves
  its parent (the element its `GetParent`, VA `0x5C8120`, returns). Its messages are handled at VA `0x46CC30`:
  - A left press (message `0x1C`, button 7) starts the move, unless the parent is already moving or resizing (bits 18
    and 19 of `+0x554`). The parent's `StartMovement` (VA `0x45FE90`) records its corner and the pointer.
  - While the pointer moves with the button held (`0x1E`), the parent's `MouseMoveElement` (VA `0x45FF10`) runs:
    - the new corner is the recorded corner plus the pointer's travel;
    - with Shift held (the input manager's `ShiftKeyDown`), X is rounded toward zero to a multiple of 10, and Y too
      while the window stands above the bottom of its parent's room;
    - the corner is clamped so the window stays inside its parent;
    - the window's own `MoveTo` (vtable `+0x2C`) is called.

    The box is therefore stored at every step, not only at the release.
  - The release (`0x1D`) calls `StopMovement` (VA `0x45FF00`).
- **Resize bar** (element type 9; created at VA `0x46BA50`, registered at `0x46BBD0`). It resizes its parent. Its
  Bool properties name the edges it moves: `0x2B` left, `0x2C` right, `0x2D` top, `0x2A` bottom. Together they give
  the edge code: 1 top-left, 2 top, 3 top-right, 4 right, 5 bottom-right, 6 bottom, 7 bottom-left, 8 left.
  - A press (VA `0x46BA90`) starts the resize through the parent's `StartResizing` (VA `0x45FD80`), which records
    the edge code and the box.
  - Each move runs `MouseResizeElement` (VA `0x461210`):
    - the named edges follow the pointer;
    - the window's Int properties, each applied only when present, bound the result: `0x3F` minimum width, `0x3D`
      maximum width, `0x3E` minimum height, `0x3C` maximum height;
    - with Shift held, all four edges are rounded toward zero to multiples of 10;
    - the box is clamped inside the parent;
    - the window's own `ResizeTo` (`+0x30`) and then `MoveTo` (`+0x2C`) are called.
  - The release (VA `0x46BB70`) calls `StopResizing` (VA `0x45FE40`).
- **Locked frame**: eight images (type 3, Bool `0x3B` set, the `0x060074BF`-`0x060074C6` frame) lie under the eight
  bars and match their boxes. Each window's `UpdateLockedStatus` runs on global message `0x0D` and when it reads the
  player module, and it swaps the two sets with `SetVisible` (vtable `+0x18`):
  - locked: the bars hidden and the frame shown;
  - unlocked: the reverse.

  The toolbar's swap is at VA `0x4D0210`. The radar has no frame: when locked, it hides its drag bar `0x100006A3` and
  sets its lock button's state to `0x10000063`, and the reverse when unlocked (VA `0x4D82E0`).

The gameplay windows' bars, in the order frame, drag (2) and resize (9):

| Window | Locked frame | Bars | Moves by | Resizes |
|---|---|---|---|---|
| Panels `0x100005FF` | `0x10000653`-`0x1000065A` | `0x1000065B`-`0x10000662` | top, left and right sides | bottom edge and corners; top corners (top edge) |
| Main chat `0x10000601` | `0x10000693`-`0x1000069A` | `0x1000069B`-`0x100006A2` | top side | every other edge and corner |
| Stacked vitals `0x100005FA` | `0x10000633`-`0x1000063A` | `0x1000063B`-`0x10000642` | top and bottom sides | left and right edges and corners |
| Toolbar `0x10000603` | `0x10000623`-`0x1000062A` | `0x1000062B`-`0x10000632` | top side, corners, left and right sides | bottom edge and corners |
| Radar `0x100006D2` | none | `0x100006A3` (drag) | its move handle | no |

The windows' bounds (Int properties): panels 310 x 372 to 310 x 1000; main chat from 300 x 100 to 2000 x 2000; stacked
vitals 160 x 58 to 610 x 58; toolbar 310 x 100 to 310 x 132.

## Original View's retail UI

Original View hosts the gameplay layout itself, at the screen size, and places its windows from these three sources in
the same order. Positions, sizes, visibility and the UI lock change only through retail's own controls (the windows'
drag and resize bars, the radar's lock button), and write back through the same player module fields and messages, so
the layout persists on the server as it does for the retail client. Mattekar's own HUD layout neither reads nor writes
any of it.

Original View is a retail client at its own screen size: the gameplay layout is built for that size, the saved options
are absolute pixels as the server keeps them (often written by a retail client at another size), and the automatic file
is the one named for that size. The player module comes from the session's PlayerDescription: the native session's own,
or with the retail client the core's shadow of its inbound messages. The world's name comes from the login's WorldInfo
(`0xF7E1`). The layout commands (above, "Commands") typed into the hosted chat are handled there and go no further, so
the layout files never reach the retail client, whose layout is its own; `@lockui` turns the lock as the radar's lock
button does (below). A refused one's line is shown locally as the session's own transient lines are.

With the retail client the bridge also reads the client's own state on its frame thread (protocol v182, the
`retail_ui` block; offsets in `re/offsets/ui-layout-state.md`). It publishes the world's name (`Client::m_worldName`,
UTF-16) and, for each of the 16 windows, the position and size its options record currently hold, so the hosted layout
sees what the shadow cannot (a login before the ring was read, and windows moved since). A new set of values bumps the
block's generation, and the hosted layout reads the options again without loading `#auto` again. A window dragged on the
host is placed there at once and the move goes to the client as a request. The bridge finds the client's window by its
element id under the gameplay root and calls that window's own `MoveTo` (vtable `+0x2C`) or `ResizeTo` (`+0x30`). The
window stores its box in the module as a drag in the client does, and the client sends `SetGameplayOptions` (`0x01A1`) at
its usual times. The native session stores the move in its own module (`SetUiWindowPosition`), and its next save (480 s,
or logoff) sends the same message.

Automatic and named layout-file loads use that same writeback path for the windows the file names, with the effective
boxes after each window's screen bounds are applied. Native submits them together as `FAcNativeWindowLayout`; the worker
merges those boxes into its latest module rather than replacing it with the UI's snapshot. Admission retries retain
only the imported windows, and an acknowledged import is not repeated on ordinary options updates.

Each hosted window carries its own controls (above, "Window controls"):
- **Drag and resize bars**: a handle lies on each bar the window shows.
  - A drag by a drag bar follows `MouseMoveElement`'s arithmetic.
  - A drag by a resize bar follows `MouseResizeElement`'s arithmetic, bounded by the window's own limits. The window is
    resized (its children re-anchored) as it goes.
  - The box is stored once, at the release, where retail stores at every step; the box it ends at is the same. A
    resize goes to the retail client as a resize and then a move request, so the client's window calls its own
    `ResizeTo` and then `MoveTo`; the native session stores the size and then the position.
- **The panels window**: its owner draws only its page (the inventory, layout `0x21000023`). Its frame is the panels
  window's own layout (`0x2100006E`, root `0x100005FE`), built without what its page container holds and shown while the
  page is. That layout hides the window until it opens, so the host shows its root. The page stands in the container
  `0x10000180` (at (5, 5), 300 x 362) and takes the container's size when the window is resized.
- **The UI lock**: it swaps each window's bars for its locked frame as `UpdateLockedStatus` does. On the native session
  it is the module's bit. With the retail client it is player option 51 from the bridge's player-option snapshot,
  because the lock changes in the client without a message in.
- **The radar's lock button**: it turns the lock the other way.
  - On the native session, `SetLockUI` sends option 51 at once.
  - With the retail client, the button sends retail's own `@lockui`, which turns the client's lock and sends the
    option.

Visibility follows retail's rule (above, "Saved options in the player module"):
- **Seeding**: the saved visibility shows or hides only the eight windows that keep it (`IsUiWindowVisibilityKept`),
  when a PlayerDescription is read. Every other window opens at its layout default; the panels window no longer takes
  its open state from the field. A native session counts its PlayerDescriptions from the start, so a logoff and login
  is read as a new description by the session it came from, and nothing is seeded until that session's arrives.
- **The host's state**: each frame in world the host notes which of the eight it shows. A floating chat shows while the
  chat hosts it, the power bar while its owner hosts it, and the main chat, the toolbar and the indicators as they are
  placed.
- **Native session**: a change goes to the session as one command, a known mask and a shown mask by window id bit
  (`FAcNativeWindowVisibility`). The session only keeps it; a toggle writes nothing to the module. At logoff
  (`FlushPlayerOptions`) it stores each known window's byte (`SetUiWindowVisibility`) before the logoff `0x01A1` save,
  as retail's windows write theirs then.
- **Retail client**: a floating chat the player shows or hides on the host (its button on the main chat, its close
  button) goes to the client as a window request (`AC_RETAIL_UI_WINDOW_OP_SET_VISIBLE`, protocol v195). The bridge
  calls the window's own `SetVisible` (vtable `+0x18`), so the client's window shows or hides and stores the byte, and
  the client's logoff saves it. The seed at login sends nothing, and the power bar is never forwarded: it follows the
  combat mode on both sides.
- **Published state**: the bridge publishes, beside the layout and under its seqlock (`retail_ui_display`), each
  window's saved byte (`InqChatWindowOption`, `0x1000008A`), its live `UIElement::IsVisible` (VA `0x4603A0`) and, for
  the five chat windows, the `ChatInterface` opacities (`+0x600`, `+0x604`). The saved byte joins the options the
  hosted layout reads.

Opacity: each hosted chat window fades between its resting and active values as `ChatInterface` does: a floating chat
0.5 and 1.0 and the main chat 1.0 and 1.0, with the global opacities applied through the setters' rules when this
login's PlayerDescription carried them (the native session), or with the retail client the values the bridge read from
the client's own window. No per-window opacity is applied anywhere.

## Verification

The visibility was checked live on both backends (2026-12-01), on a generated character:
- **Native:** floating chat 1 closed and chat 2 opened on the host; after a logoff and a login in the same play
  session, chat 2 showed and chat 1 did not. A retail client logging in next read the same bytes.
- **Retail client:** the same toggles on the host showed and hid the client's own windows and changed their saved
  bytes at once; after the client's own logoff and a login it showed chat 4 and hid chat 2, as hosted.
- **Opacity:** the client published 1.0/1.0 for its main chat and 0.5/1.0 for each floating chat.

On the installed DATs the core builds the gameplay layout at 1024 x 768 and places all 16 windows of the table where a
file the live client saved at that size (`@saveui`) has them; the one window moved and resized in the client first (the
toolbar, to 310 x 132 at (714, 598)) differs as expected. Fixture tests cover the per-window options (creation, growth,
unchanged values, a wire round trip), the lock bit, the file reader (spacing, skipped lines, unknown tags), the writer's
order and line ends, the three file names and the order the sources apply in.

The automatic file's name was checked by login: with `UI-ACEmulator-+Futigofe-1024-768.txt` and the reversed
`UI-+Futigofe-ACEmulator-1024-768.txt` both present, each placing the toolbar somewhere else, the client logged in with
the first one's toolbar box (world name first, then the character's name with its `+`). None of the existing windows'
scrollbars (inventory, chat, vitals, radar) has fill-part children (ids 4 to 7), so the fill-part layout leaves them
unchanged.

The write-back was checked live on the retail client. `#auto` was written at the hosted screen size, and the hosted
radar stood at its box. A drag by the hosted radar's move bar moved the client's own radar to the same point, and the
published options then held that position. A second drag put it back.

The window controls were checked live too.
- **Main chat, retail client**: a drag by the hosted main chat's top bar moved the client's chat to the same box.
- **Lock button, retail client**: the hosted radar's lock button locked the client (option 51 set). Host and client
  then drew the same locked frames: the chat's bars gone and the radar's move handle hidden. A second press unlocked
  both.
- **Native session**:
  1. A drag by the chat's top bar moved it to (100, 468).
  2. A logoff saved it.
  3. The next login's PlayerDescription placed the chat there again.
- **Resize, retail client**:
  - A drag by the hosted chat's right edge widened it to 560 x 100, and the client's chat took the same box.
  - The panels window, in its frame, moved by its left side to (1322, 508). Its bottom edge then grew it to 310 x 472,
    and the backpack list gained rows as its anchors give.
  - The client stored each box, and each was put back.
- **Resize, native session**: the chat widened to 560 kept that width over a logoff and the next login.

## Not covered

- The chat windows' other options (`0x1000008D`, a string each floating chat writes after login).
- Whether the 480-second save or the options page's save also writes the windows' visibility; only the logoff was
  observed.
- The other children of the gameplay root (`0x100004D1`, 416 x 400, and the hidden `0x100004A8`).
- Windows that are not children of the gameplay root (dialogs, the character-creation screens).
