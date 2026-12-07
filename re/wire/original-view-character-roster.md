# Native Original View character roster

The native retail roster and creator also own the shell while they are mounted.
Escape reaches the retail screen or its dialog without opening Mattekar's
System Menu over it.

The retail English DAT contains `charactermanagement` (`0x21000004`), an
800 x 600 layout. The portal mapper `0x2500000E` names it. Reading the
installed layout with `datpipe dump-layout` gives the following controls.

| Element | ID | Role |
| --- | --- | --- |
| CharacterManagementField | `0x1000039A` | Screen root and background |
| WorldName | `0x1000039B` | Current world label |
| CharacterListBox | `0x1000039D` | 160 x 320 vertical list, click selection, 20 rows |
| RestoreCharacterButton | `0x1000039E` | Restore action |
| DeleteCharacterButton | `0x1000039F` | Delete action, shares the restore button's rectangle |
| CreateCharacterButton | `0x100003A0` | Begin character creation |
| EnterGameButton | `0x100003A2` | Enter with the selected character |
| CreditsButton | `0x100003A3` | Credits action |
| ExitButton | `0x100003A4` | Exit action |
| CharacterSlotTemplate | `0x100003A5` | Repeated 160 x 16 character row |

The slot template inherits the `CharacterSlotBox` text and rollover art from
layout `0x21000042`, element `0x10000488`. The repeated rows belong to the
list; the template itself is a separate root in the roster layout. The list
enables selection state changes and the row uses button states. Its selected
state 6 and selected rollover state 7 draw the gold top, middle and bottom.
The root draws JPEG RenderSurface `0x06007576` as the full background.
The stock roster on the Cragstone test world showed `ACEmulator`, the name
sent in WorldInfo (`0xF7E1`), and a gold highlight on the selected row.
Credits has its own layout, `0x21000003`. The standard retail dialogs are in
`0x2100003C`. The warning in table `0x23000002`, row `0x065F1B8E`, asks
the player to type `DELETE` and press Done. The text-input confirmation
template is root `0x2C` with Done `0x2E` and Cancel `0x2F`. These are
DAT observations. The exact credits flow still needs a live check.

## Native presentation

The pre-world domain can host this root while the native session is at the
character list. It gets character names, order, selection and capabilities
from the same native roster model as Remastered. Selection changes locally.
Enter, create, delete, restore and exit go through the existing pre-world
actions. A delete confirmation carries the selected identity and roster
generation until the player confirms it with the stock token. A
presentation change never submits an operation.

G and F7 switch between the two roster presentations. A held key switches
once. A text field owns G while it is typing, and a pending confirmation
owns its input until it closes. Only the visible presentation takes input.
Keep Remastered visible if the target layout cannot be opened. A transition
into the world relinquishes the roster and its input. A subsequent return
shows the character list once the portal transition releases it.

Create opens the creator presentation associated with the current view. Its
installed layout family and presentation switches are documented in
[Original View character creation](original-view-character-creation.md); draft
validation and server operations remain in [Character creation](character-creation.md).
