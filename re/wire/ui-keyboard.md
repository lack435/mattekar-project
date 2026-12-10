# Configure Keyboard

The 2015 client's Gameplay Options button opens a separate keyboard editor.
The editor occupies a centered 600 x 476 frame over the world. In the
1024 x 768 Cragstone capture it opened at (212, 146), with the Options
page dismissed and the toolbar, radar, vitals and chat still visible.

## Layout

The installed language DAT names layout `0x21000009` `classic_keyboard`.
Its 800 x 600 root is hidden until shown and takes focus on show. The
frame's nominal position is (100, 62). It contains the keyboard control
at (5, 7), 590 x 462, and a 586 x 388 tab panel.

| Element | ID |
|---|---|
| Root, frame, keyboard control | `0x1000001F`, `0x10000451`, `0x10000020` |
| Tab panel | `0x1000049B` |
| Command and three Mapping headers | `0x10000021` through `0x10000024` |
| Mapping list and proportional vertical scrollbar | `0x10000025`, `0x10000026` |
| Load File, filename, Save As | `0x10000027`, `0x10000028`, `0x10000029` |
| Defaults, Revert, OK, Cancel | `0x1000002A` through `0x1000002D` |
| Group header and mapping row templates | `0x1000002E`, `0x1000002F` |
| The row's three mapping buttons | `0x10000030` through `0x10000032` |
| Tab and page templates | `0x100004A6`, `0x100004A7` |

The tabs are 97 x 25. Stock opens on Movement. The IDs below follow the
displayed order, which differs from the DAT's child order.

| Tab | Tab ID | Page ID |
|---|---|---|
| Movement | `0x1000049C` | `0x1000049D` |
| Camera | `0x1000049E` | `0x1000049F` |
| Combat | `0x100004A0` | `0x100004A1` |
| UI | `0x100004A2` | `0x100004A3` |
| CharacterSettings | `0x1000020E` | `0x10000211` |
| Emotes | `0x100004A4` | `0x100004A5` |

Each page's list is 570 x 345, under the column headers. Group headers
and command rows are both 40 units high. Each command has three 100 x 32
mapping buttons starting at x = 270, 370 and 470 in its row. A free slot
draws an empty button. The filename sits between Load File and Save As,
above Defaults and Revert on the left and OK and Cancel on the right.
The command template has type `0x10000034` (`UIOption_ActionKeyMap`),
which draws its own text alongside the three buttons.
The DAT gives the root visibility action `0x1000001F`. OK and Cancel both
dispatch that action from their buttons.

## Command rows

A read-only observation at world entry recorded 306 command rows built by
`gmKeyboardUI::AddActionKeyMap`, grouped by input map. These counts exclude
the visual group headers. The map is part of the identity: Camera's two
groups reuse several action IDs with different meanings. The row builder
looked up a localized label and tooltip for each of the 306 identities.

| Tab | Input maps in build order | Rows |
|---|---|---:|
| Movement | `0x4` | 14 |
| Camera | `0x5`, `0x6` | 22 |
| Combat | `0x10000002` through `0x10000005` | 32 |
| UI | `0x1000000A`, `0x1000000D`, `0x1000000C`, `0x10000007`, `0x10000009` | 103 |
| CharacterSettings | `0x10000008` | 48 |
| Emotes | `0x10000006` | 87 |

The movement actions started in the order `0x29`, `0x32`, `0x2A`,
`0x2B`, `0x2C`, `0x2D`, `0x2E`, `0x2F`, `0x30` and `0x31`, followed by
the four postures. The DAT's `0x23000005` table contains command labels
and tooltips. For example, `0x01903AF5` is Toggle Run/Walk and
`0x07D707F4` is Strafe Left.

## Observed editing behavior

Stock showed `acclient.keymap` between the file buttons. The first part
of Movement displayed Move Forward (W, Up), Toggle Run/Walk (Shift),
Move Backward (Down, S), Stop Moving (empty), Strafe Right (C, Alt+D,
Alt+Right), Strafe Left (Z, Alt+A, Alt+Left), Turn Right (D, Right), and
Turn Left (A, Left). The slot tooltip says left click changes that slot
and right click removes it.

On the generated character, clicking Move Forward's first slot and
pressing B prompted for confirmation because it was assigned to Lay
Down. Confirming put B in the first slot and left Up in the second.
Cancel discarded the draft and the saved stock keymap was kept.

## Stock keymap scope

The [stock startup and shutdown observations](../offsets/retail-keymap.md#where-the-keymap-comes-from)
place the selected keymap in the Windows user's Documents known folder,
under `Asheron's Call`. `UserPreferences.ini` selects it using one
`[Input] KeymapFile` value before character selection. A read-only check
of that preference found `acclient.keymap` in that directory, matching
the filename in the generated character's keyboard window. The file is
shared by the user's accounts and characters on that installation.

## Original View binding authority

The hosted window shows the effective Original View bindings on six tabs
with three mapping columns. The Camera tab shows Num 5 by default for
the primary map's Overhead View and shows the alternate map's fixed
arrows. The window takes keyboard focus and suspends gameplay input
while shown. The view switch keys switch views and dismiss the window.

The editable window opens a draft from the effective Original View
keymap. A left click starts capture for an implemented command. A keyboard
chord, the middle button, Mouse 4 or Mouse 5 fills the slot, and a right
click clears a slot. Default Mouse Look has one editable slot for its
middle-button binding. Right-button steering stays fixed. If a chord
conflicts in an overlapping context, the confirmation moves it from the
conflicting slot to the new slot. A declined replacement leaves both
slots intact.
Defaults restores the shipped Original View keymap in the draft. Revert
reloads the existing live bindings into the draft. As in stock, Revert is
ghosted while the draft holds the live bindings, from the window's open
until a binding changes. Cancel or leaving
the view discards the draft. OK publishes the draft and makes it live
after a successful save.

Keep the three keyboard slots in the Original View keymap. Its defaults
start from the existing native retail mapping, with the third factory
strafe chords Alt+Left and Alt+Right. The fixed alternate-camera arrows
stay visible. Commands with no native input route stay read-only. Keep
G and F7 reserved for switching views during capture as well as in the
world. The default Original View Sit binding is V.

Save to a dedicated Original View section in Mattekar's Windows-user
profile, shared across accounts and characters. Persist explicit clears
as well as assigned chords. The Remastered binding store keeps its own
keys. Load File and Save As are disabled in the hosted editor, which
keeps external stock keymap files untouched.

## World panel command

The stock factory keymap assigns F10 to UICommands action `0x10000016`,
`ToggleWorldPanel`. The installed English command table labels that action
"Show/Hide World Panel". The next action, `0x10000017`, is the separate
"Show/Hide Map Page" command and has no factory chord. The hosted editor
puts the editable World toggle on the former row. That binding opens and
closes the World panel, which includes the Map and House tabs.
