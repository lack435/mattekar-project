# UI options and help

How the 2015 client's Options window and its F1 help work. Checked on stock with the factory keymap's actions
dispatched through `CInputManager::SendActionToListeners` (`0x431440`; [ui-spellbook.md](ui-spellbook.md), "The F5 and
F6 keys") and the frame captured. VAs are from the disassembly.

## The Options window

F11 (`ToggleOptionsPanel`, UICommands action `0x1000001A`) opens the panels window's page 10, `OptionsPanel_Field`
(base `0x10000208` in layout `0x2100002B`; [ui-panels.md](ui-panels.md), "The panels window"). Its root
`RootOptions_Field` is a tab panel (type 8, 300 x 600) with four tabs over four pages, each page at (2, 25), 298 x 575:

| Tab | Page | Page layout |
|---|---|---|
| `GameplayOptionsTab` (0, 0) 106 x 25 | `GameplayOptionsPage` | `0x2100002A` |
| `CharacterSettingsTab` (106, 0) 64 x 25 | `CharacterSettingsPage` | `0x21000028` |
| `ChatTab` (172, 0) 50 x 25 | `ChatPage` | `0x2100005C` |
| `ConfigTab` (222, 0) 56 x 25 | `ConfigPage` | `0x21000029` |

`CloseOptionsPanelButton` sits at (276, 0), 24 x 25. The tabs use the spellbook's tab template (`0x1000043A` in
`0x2100004D`). The first open shows Gameplay. Reopening keeps the last selected tab in the client session.

The Gameplay page is fixed: seven 240 x 32 buttons (template `0x10000618` in `0x21000040`) at x 26, from the top:
Exit to Character Selection (`GameplayOptions_LeaveWorld_Button`, y 20), Exit Game (`_Quit_`, 60), Configure Keyboard
(`_Keyboard_`, 110), Use Mouse Turning Settings (`_MouseTurning_`, 150), In-Game Help Files (`_Help_`, 190), Urgent
Assistance (`_UrgentAssistance_`, 240) and Report Abuse (`_ReportAbuse_`, 280).

In a stock in-world capture, Exit to Character Selection opened the same Yes/No
logoff confirmation as the small-bar Logoff button. The character stays in the
world until Yes. No dismisses the confirmation. The opening click plays local
UI sound `0x0A0003B3`.

The other three pages are not fixed layouts. Code fills them from the row templates in `0x2100002B`: a header, a
separator, a check box (`BoolOptionTemplate`), a slider with or without min / max labels, a check box with a slider,
a drop-down menu (`MenuOptionTemplate`) and a 64-bit check-box group (`Bitfield64Template`). `PlayerOptionPage` builds
the Character page's player options, `gmChatOptionsUI` the Chat page's per-window message filters (the 64-bit
groups), and the Config page the client's graphics and sound settings.

## Configure Keyboard

In stock, Configure Keyboard opens its own window. The Movement, Camera,
Combat, UI, CharacterSettings and Emotes tabs each show three mapping slots
per command. The window shows the current keymap name and offers Load File,
Save As, Defaults, Revert, OK and Cancel. In Cragstone, rebinding Move Forward
to a key already assigned to Lay Down prompted for confirmation. Accepting
changed the draft, which Cancel then discarded.

## Use Mouse Turning Settings

Gameplay button `0x100005CC` sends global UI message `0x0C` with argument zero
at `0x49E525`. The keyboard rows listen at `0x488D00`. In camera map 5 the
move-toward and move-away rows apply the two wheel directions through
`0x488A20`. Each row captures its wheel direction as a keypress into slot 0
would, with the conflict prompt suppressed: the wheel replaces the command's
first binding (factory Numpad - and Numpad +), keeps its other bindings, and
changes nothing when the wheel is already bound. The options listener at
`0x49EE10` applies and saves the settings inside the same broadcast. The action
needs no confirmation or Apply click.

| Option | Preset |
|---|---|
| Camera Stiffness | 0.95 |
| Camera Adjustment Speed | 50 |
| Mouse Look Sensitivity | 0.70 |
| Align to Slope | Off |
| Invert Mouselook | On |
| Turn to Face Camera | On |

In hidden stock simulation, the preset changed all six settings from a
staged baseline. A second press retained the result. A normal shutdown wrote
the six values and wheel bindings to the disposable preferences and keymap.

## Help

F1 (`ToggleHelp`, action `0x7B`) reaches `ClientUISystem::OnAction` (`0x565930`), which calls
`KeyStone_OpenHelp` (`0x557C50`) for string `0x10000001`. That opens Turbine's KeyStone browser
(`Keystone.dll`) only when its instance (`0x870C2C`) and open callback (`0x870C44`) are set. In the stack's
client both are null and `Keystone.dll` is not loaded, so F1 does nothing there; the frame shows no window.

The help itself is the install's `helpcontent` folder: 127 KSML pages (UTF-16 XML with `h2`, `ol`, `li`, `br` and
links), a contents page and an index page (`ac-help-tab-contents.ksml`, `ac-help-tab-index.ksml`), and their
images. It is Turbine's text from the player's install, like the DATs: never committed or shipped. Hosting it would
mean a small KSML browser (contents, index, pages and links), not one layout page.

## How Original View hosts it

`UAcRetailOptionsDomain` draws the page from the player's DATs while the host shows retail's UI, as a panels-window
page (`UAcRetailUiDomain::HostPanelPage`). F11 (`ui.options`) toggles the window and keeps its tab for the session.
Outside Original View it opens Mattekar's Settings. Exit to Character Selection
uses the shared Original View logoff confirmation. Exit Game uses the shared quit
action. Use Mouse Turning Settings
saves the preset from Gameplay. It puts the wheel on the two zoom commands in the
Original View keymap, as retail does. The wheel uses those bindings and respects HUD scroll
ownership. The hosted Config page shares Mattekar's sensitivity setting, and
saves the five other values to the retail preferences file. Invert Mouselook is
Original View's own: Mattekar's invert drives only the Remastered camera (#7159).
Turn to Face Camera decides whether native Original View mouselook steers
the character or rotates the camera around them.
Configure Keyboard opens the [retail keyboard window](ui-keyboard.md). In-Game Help Files is
inactive here and in stock. Urgent Assistance and Report Abuse are inactive while their pages are unhosted. The
[Character tab](ui-options-character.md) previews changes through the shared
player settings authority. The [Chat and Config tabs](ui-options-chat-config.md#original-view-implementation) preview
the player module's chat options and Mattekar's own settings; their Apply saves, and Reset or leaving the tab reverts.
