# UI dialogs

The 2015 client's modal dialogs: the yes/no questions the server asks (fellowship and allegiance invitations, the
confirmation requests of [confirmation-events.md](confirmation-events.md)) and its message popups. Element trees,
anchoring and drawing are in [ui-panels.md](ui-panels.md); which messages open them and how they are answered is in
[confirmation-events.md](confirmation-events.md) and [re/offsets/server-dialogs.md](../offsets/server-dialogs.md).

## The templates

`DialogFactory::MakeDialog` (VA `0x478290`) builds a dialog from a property collection: property `0x8E` names the dialog
class, `0xC5` holds its text (a StringInfo), `0x90` and `0x91` relabel a confirmation's buttons. Every dialog class
registers its own element type, and layout `0x2100003C` holds one template per class, each a root the size of the
800 x 600 layout that stretches with the screen (edges 1111):

| Root | Element type | Class |
|---:|---:|---|
| `0x15` | `0x13` | ConfirmationDialog: Yes and No |
| `0x1F` | `0x14` | ConfirmationMenuDialog |
| `0x2C` | `0x15` | ConfirmationTextInputDialog |
| `0x1B` | `0x16` | MenuDialog |
| `0x24` | `0x17` | MessageDialog: one OK button |
| `0x31` | `0x19` | WaitDialog |

Each root holds the dialog box `0x3D` (400 x 95 for the two below, built from element `0x100002AF` of layout
`0x21000042`) and, inside it, the text `0x3E` (at 15, 15, 370 x 18, stretching with the box; its style from element
`0x10000371` of layout `0x2100003F`) and a button bar anchored to the box's bottom (edges 3231):

| Template | Bar | Buttons (80 x 32 each, from element `0x100002CD` of layout `0x21000040`) |
|---|---|---|
| ConfirmationDialog `0x15` | `0x1000032F` at 0, 48, 400 x 32 | Yes `0x17` at 80, 0; No `0x19` at 240, 0 |
| MessageDialog `0x24` | `0x10000338` at 0, 48, 400 x 32 | OK `0x26` at 160, 0 |

The gameplay confirmations (`gmGamePlayUI::MakeGameplayConfirmationDialog`, VA `0x4EC520`) set only the class (`0x8E`
= 1), property `0xAC` = 1 and the text, so their buttons keep the template's own labels.

## Size and place

`Dialog::UpdatePopupSizeAndPosition` (VA `0x476D70`) runs when the text is set:

1. The text element lays its text out (`RecalculateGlyphList`: the word wrap of [ui-panels.md](ui-panels.md)'s text
   element) and reports the height of all its lines with its margins (its scrollable height).
2. The box grows by what that height exceeds the text element's own height: its new height is the box's height plus
   the scrollable height minus the text element's height, when that is more than the box's height now. The box never
   shrinks, and its width stays. The text, which stretches with the box, grows with it, and the button bar keeps to the
   box's bottom.
3. The box is centred on the root (`UIElement::CenterAt`, VA `0x4600D0`): its left is half the root's width minus half
   its own width, its top half the root's height minus half its own height (each half rounded toward zero). The root
   is the screen, so the box stands at the screen's centre.

In the 1024 x 768 stock Logoff check, the first displayed prompt used the settled box at [312,319,712,450),
with its wording and both buttons already drawn. The box and buttons keep their positions at that viewport size.

## Answers

A ConfirmationDialog's Yes (`0x17`) or No (`0x19`) answers it (`ConfirmationDialog::ListenToElementMessage`, VA
`0x476A30`, writes the answer to property `0x92`); the gameplay confirmation then sends its `0x0275` response. A
MessageDialog's OK (`0x26`) dismisses it. One gameplay confirmation is open at a time (`m_gameplayConfirmationContext`).

## Original View's retail UI

Original View draws these dialogs from their templates on its retail UI host, over the other retail windows, each at its
box's place on the screen; the buttons answer through the same session paths Mattekar's own prompts use.
The image and dialog hit box use the host viewport's pixel scale from the first displayed frame.

## Not covered

- The other dialog classes (menus, text input, wait) and their templates' contents.
- The pending-dialog count (`Dialog::UpdatePendingDialogDisplay`) and a timed dialog's countdown text.
- Property `0xAC`'s meaning.
