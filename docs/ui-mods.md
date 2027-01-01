# UI mods: authoring, packaging, and player installation

Status: mods work end to end (ADR 0050). Authors cook a mod against a release's published mod
kit; players drop it into `%LocalAppData%\Mattekar\Mods\`, where the host checks it and
passes it to the game, and setup lists it. This page is the technical reference. Start with
the guides in [modding/](modding/README.md): [Installing UI mods](modding/getting-started-players.md)
for players and [Making a UI mod](modding/getting-started-authors.md) for authors.

## The contract mods build against

- **API surface:** `UAcUiModel` (the versioned Blueprint mod API,
  [AcUiModel.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiModel.h)).
  `UiModelVersion` (in `AcUiModel.h`) is its version; the surface is additive-only (delegates,
  getters, and actions are added, never renumbered or removed). Mods should call
  `GetUiModelVersion()` and degrade gracefully if the running build is older
  than what they need.
- **Panel base:** every mod widget MUST derive from `UAcHudPanel`
  ([AcHudPanel.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcHudPanel.h)).
  `UAcUiModDomain` refuses (warn + skip) any configured class that does not.
  `UAcHudPanel::GetUiModel()` is the one way in; there is no raw memory or
  protocol surface exposed to mods.
- **Layout on the first paint (#2475):** a `UAcHudPanel` lays itself out on the paint that
  shows a change: on its first paint, when shown again, when its canvas or a resizable frame
  changes size, and after `RequestLayoutSettle()` (C++). The pass gives each visible
  `AutoWrapText` text block with no wrap width of its own (a kit composite's own text too) and
  each wrap box that wraps at its allotted width the width it is arranged at, so text wraps on
  its first frame instead of a frame late, and gives the window frame its width for the
  footer. A C++ panel calls `RequestLayoutSettle()` after it rebuilds what it shows, and
  `KeepScrollBarRoom(ScrollBox)` for a list that can switch between fitting and overflowing, so
  its content keeps one width. A C++ panel that sizes part of its layout from its own geometry
  (a grid's columns, empty slots, a height cap) overrides `NativeSettleMeasure()` and reads
  this paint's geometry with `FindSettleGeometry(Widget, Geometry)`, never the last paint's in
  `NativeTick`. `ac.UiLayoutSettle 0` turns the pass off (diagnostic).
- **Two integration shapes:**
  1. **Extension widgets** (new panels) load through `UAcUiModDomain`'s
     config-driven `ModWidgetClasses` array. The window manager presents them
     (`UAcUiWindowManager::Present`) in the shared mod band
     (`AcUiZBands::ModHud`, z 50; `ModHudEdit`, z 460, in Edit HUD mode): above
     every first-party HUD element, below every window with the HUD locked and above
     them (with the edited HUD) while editing. Mod panels share that one z,
     so a later-loaded mod paints above an earlier one where they overlap.
     **Panel ids:** a mod panel's id (`HudPanelId`, or its class name) is its
     layout persistence key and its `ac_ui` id. An extension whose id is a
     registered first-party id (`Inventory`, `Vitals`, ...) is logged and keyed
     `Mod.<id>` instead, so it never takes over that panel's saved layout or
     registry entry. Other ids are first come, first served: pick one unique to
     your mod. To replace a first-party panel, use a replacement skin (below),
     which keeps the first-party id.
     A panel that overrides `NativeOnPreviewMouseButtonDown` must call `Super`
     first: the base class raises a pressed window to the front there.
     **Mod windows:** an extension whose widget tree holds a window frame (the kit's
     `UAcUiWindowFrame`, below) is a window, not a HUD extension: the window manager
     presents it in the window band, where it stacks and comes to the front when pressed;
     it is always movable by its title bar (the HUD lock does not apply); Escape and the
     frame's close control collapse it (`SetVisibility(Collapsed)`). The collapse is the only
     close: watch `OnVisibilityChanged`, or bind the frame's `OnCloseClicked` for your own
     close logic (it fires before the collapse). It opens at the default window placement,
     not where the designer put it: in the window band between the HUD columns, cascaded from
     the windows already open, and placed again whenever the viewport changes size until the
     player moves it; the player's drag is then saved to their layout profile.
  2. **Replacement skins** for first-party panels go through the owning domain's
     config class seam instead: subclass the native widget the seam names and set the
     seam in its Game config section (`[/Script/AcBridge.<Class>]`). A class that does
     not load, or is not a subclass of the native widget, falls back to the native one.
     Every first-party seam:
     - `UAcTargetHudDomain::HudWidgetClass` (`UAcTargetHudWidget`),
       `UAcVitalsDomain::HudWidgetClass` (`UAcVitalsWidget`), `UAcRadarDomain::RadarWidgetClass`
       (`UAcRadarWidget`) and `UAcActionBarDomain::ActionBarWidgetClass` (`UAcActionBarWidget`):
       a skin authors its own tree and binds the widget's `BindWidgetOptional` names (in its
       header). No skin ships (ADR 0046 P4-2): each seam is empty, so the native widget is the
       default. The target HUD's names are `NameText`, `HealthBar`, `ExamineButton`,
       `AppraisalDetailsPanel` (shown only with an appraisal of the selection; keep it
       hit-testable for its own controls) and `AppraisalDetailsText` (the Details lines as plain
       text); a plate named `InnerPanel` is painted from the theme.
     - `UAcChatDomain::ChatWidgetClass` (`UAcChatWidget`): binding names, with the Chat
       tabs rule below.
     - `UAcInventoryDomain::InventoryWidgetClass` (`UAcInventoryWidget`) and
       `UAcCharacterDomain::CharacterSheetWidgetClass` (`UAcCharacterSheetWidget`): windows
       on the kit. The native build owns the tree and honours no binding names; it builds
       only into an empty tree, so a subclass leaves the tree empty and adds behaviour
       around it.
     - `UMattekarMapSubsystem::MapWindowClass` (`UAcMapWindow`): the Map, below.
     - `UMattekarSettingsSubsystem::SettingsWidgetClass` (`UAcSettingsWidget`; shipped
       `WBP_AcSettings`): the native layout builds into an empty tree or into an authored
       tree's `MattekarSettingsContent` named slot; a full authored tree is used only when
       the class returns true from `SupportsAuthoredPresentation`, else it is logged and
       replaced by the native layout (Settings is not on the kit yet, ADR 0046 Phasing).

     Leave `HudPanelId` as the
     native class sets it: the id places the skin in its band, the window stack,
     Escape and its saved layout. A skin that changes it is presented in the mod
     band as an unregistered panel (logged `has no HUD row or window row`). The id also
     places a HUD skin by its zone (ADR 0046 section 4, P4): while the panel is at its
     authored place, its frame's canvas slot takes the zone's anchor, alignment and offset
     for the viewport (its size and auto-size stay the skin's), so where the designer put
     the frame does not hold; the player's own move, saved in their layout, does. A skin
     whose frame slot stretches (anchors that are not one point) keeps its own slot.
     **Chat tabs (ADR 0046 P3):** Chat's tabs are generic, each with its filters, and the
     native build owns Chat's tab strip: a Chat skin's `ChatTab`, `CombatTab`,
     `ChatTabLabel`, `CombatTabLabel` and `WindowTitle` are no longer bound (they stay in the
     skin's tree and do nothing). A skin may bind `ChatTabs`, a `UAcUiTabStrip`, which Chat then
     fills with its tabs; without one it shows no tabs. Chat's other binding names
     (`ChatLogText`, `ChatEntry`, `ChatScroll`, `DetachedCloseButton`) are unchanged. The native
     log draws each line in its kind's `chat.*` colour (P3-27c); a skin's `ChatLogText` shows the
     same lines joined in one block, uncoloured, and its speakers' names do not act (P4-8: a name
     acts on the native log's own line blocks), so they show without the native log's brackets (#2319).
     **Map (ADR 0046 P3-25):** the Map's seam is `UMattekarMapSubsystem::MapWindowClass`
     (config `[/Script/AcBridge.MattekarMapSubsystem]`), a subclass of `UAcMapWindow`. The native
     build owns the Map's tree on the kit, and no binding names are honoured: a skin that authors
     its own tree is refused (logged) and the native Map opens instead. A subclass that leaves the
     tree to the native build may add behaviour around it.
- **Theme:** colours come from `UAcUiThemeLibrary` by token name, gated on
  `GetThemeSchemaVersion()` (see "Theme colours" below).
- **Kit (ADR 0046):** designer widgets under the **Mattekar** palette category. The kit
  left `Experimental` at the end of P3 (ADR 0046 "Kit exit"), and its reflected surface is
  now a promise to mod authors: the designer properties, the Blueprint-callable functions and
  Blueprint events, the kit's enums and structs, and the class, property and control names
  and behaviour this document describes change only additively. A property, function, event,
  enum value or struct field is added, never renamed, repurposed or removed. C++-only members
  are outside the promise and may change, because a mod is content-only (no native code): the
  tab strip's drag gestures, `UAcUiListRow::MakeHeader`, `ColumnWidth`, `ArrangePlainRow` and
  `SetDragProvider`,
  `UAcUiPage::MakeText` and `MakeRule`, and every other member a Blueprint cannot reach (a
  plain `UFUNCTION()` callback included): the promise covers `BlueprintCallable` and
  `BlueprintPure` functions, Blueprint events and assignable delegates, and editable or
  Blueprint-visible properties. Two classes stay `Experimental` on their own, each until a PR of
  its own lifts it: `UAcUiContextMenu` (its items, opening and choice are C++ only so far),
  `UAcUiColorWheel` (one consumer so far, Chat Settings) and `UAcUiLevelColumn` (one consumer so far, the Map's
  dungeon view). A kit class added later starts
  `Experimental` too. `Mattekar.UI.Kit.NotExperimental` holds the list.
  - `UAcUiWindowFrame` ([Kit/AcUiWindowFrame.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiWindowFrame.h)),
    "Window Frame (Mattekar)": the standard window frame. Its content is the window's body.
    `Title` (a fixed title, set in the display face; never a runtime name), `bShowClose`,
    and its own tab strip (`GetTabStrip()`). It paints the panel fill with a horn double
    rule under the title and, when its panel is resizable, a resize grip. A `UAcHudPanel`
    adopts the first frame in its widget tree: the panel then gets no Edit HUD name bar (an
    unframed panel gets one in Edit HUD: its display name on a horn plate above its frame,
    `HudDragHandle`, with the `HudElementSettings` button beside it; a panel that binds its
    own `HudDragHandle`, a `BindWidgetOptional` on `UAcHudPanel`, keeps it and still gets
    the settings button), drags by the frame's title bar (not its close control or tabs), and the close control closes it
    through the window manager. Put the frame inside the panel's movable root (the one
    child of its full-viewport canvas). The close control is a `UAcUiButton` in the Icon
    role named `WindowClose`, which reads "Close <title>" to a screen reader and in its
    tooltip. `SetStatus(Text, Tone)` shows a status line under the body (a short sentence:
    counts, or why a list is empty), coloured by its `EAcUiTone`; empty text hides it.
    Use it instead of a status text block of the window's own. `SetStatusTooltip(Text)`
    gives the line a tooltip with the exact values it rounds ("Unassigned XP: 1,250,000");
    the line takes the pointer only while it has one. Its `HeaderActions` named slot
    (`SetHeaderActions`, or the slot in the designer) holds the window's own controls for the
    title row, left of the close control (the Inventory's settings): one widget, a button or a box
      of them. A press on it is its own, never a drag of the window, and it belongs to the panel's
    widget tree, so audio, conformance and tooling reach its controls by their plain names. Its
    `FooterActions` named slot (`SetFooterActions`) does the same for the footer (the Vendor's
    Clear and Buy): right of the status line and clear of the resize grip, never wider than the
    footer; with no status it takes the footer's width, its content kept to the right (a kit
    confirmation asking there wraps its question in it). With neither a status nor actions the
    footer takes no room.
    `SetDockedEdges(Seams, bDrawsSeamLine)` (ADR 0046 P3 docking; the window manager sets it on a
    docked pair, and a mod window never needs to): each `FAcUiFrameSeam` is a span of one side
    (`EAcUiFrameSide`, from and to in local layout units) that another frame shares. Every corner
    a span reaches is square; with `bDrawsSeamLine` the frame keeps its hairline along the span
    (the host's, the one line between the two), without it the fill runs to the edge there (the
    guest's). No seams, the default, is a window standing alone. `SetDockTarget(Target)` and
    `ClearDockTarget()` (P3-17b; the window manager sets it too): while a window being dragged would
    dock to this frame if released, a 3-unit bar in `color.selectionEdge` along `Target`'s span.
  - `UAcUiButton` ([Kit/AcUiButton.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiButton.h)),
    "Button (Mattekar)": a `UButton` that paints itself from the theme by role
    (`EAcUiButtonRole`: `Secondary` for an ordinary action, `Primary` for the window's
    affirmative action, `Destructive`, `Ghost` for a quiet action with no plate at rest,
    `Icon` for a glyph-only control with no plate at rest (a window's close), `Compact` for a
    small plated glyph control: a stepper's "-" and "+", paging arrows, `Swatch` (#2156) for a
    colour to pick: no label, the button's content is the colour (a well you set with `SetContent`),
    inset 2 units in a ring that is the `button.edge` hairline at rest and a solid `color.accent`
    ring while toggled, the colour chosen; it needs an accessible label as a glyph does). `SetLabel` gives it its
    label (a short Title Case verb, or one glyph for `Icon` and `Compact`);
    `SetAccessibleLabel` sets what a screen reader says and its tooltip, and an `Icon` or
    `Compact` button needs one (a button shown without it logs a warning). A plain tooltip keeps a
    220-unit minimum width. A C++ caller calls `SetTooltip(Text, bFitsText)` for a tooltip whose words differ
    from the accessible label (the menu bar's "Map (M)" while a screen reader hears "Map (M), open") and,
    with `bFitsText`, a panel that fits its words (`UAcTooltipWidget::ApplyFitToText` does that for any
    widget); `SetAccessibleLabelWithoutTooltip(Text)` sets what a screen reader says and shows no tooltip
    (#2397: Settings' word buttons, whose tooltip would only repeat the row; a `SetTooltip` still shows,
    and it survives a rebuild). The label is one line:
    given less room than it wants (a long label, Text Scale 1.5, a narrow window) it scales down
    uniformly to fit its button, and never wraps, clips, elides or grows it; a label that fits paints
    at its own size, so the button asks for its label's full size. `GetContentSlot` holds that fit
    box, not the label; `GetLabelText` is the label. Add no wrap or fit of your own. The fit fills
    the slot's padded room and centres the label there, so padding set on that slot (room kept for a
    mark beside the label) leaves the label centred in the room that is left (#2225). C++ only:
    `SetImageLabel(Texture, Size)` (#2247) labels an `Icon` or `Compact` button with an image glyph in
    place of its text (the menu bar's authored icons): a white-on-transparent texture drawn Size x Size
    units, centred inside the role's padding, tinted by the button's foreground (`color.text` at rest,
    the role's muted colour disabled) and in `color.accent` while toggled, at every Text Scale;
    `GetLabelImage` is that image, and a null texture returns the text label.
    `SetSkinPlated(true)` (C++ only) has a skin (ACUI) draw a `Compact` button as its grey button in place of a round
    gem, for a label of more than one character (the character creator's skill costs, "+12") and the "-" beside it.
    `SetToggled(bool)` / `IsToggled()` (#2038) show a button as on, for a mode it switches (the
    Map's Follow while the map follows you): an `Icon` or `Compact` button is lit on the
    active-toggle plate (`color.accentPlate`, a `color.accent` edge, `color.accentStrong` under the
    pointer, the glyph in `color.text`) in both contrasts, and a disabled one paints as its role. A
    word role keeps its paint (use a check box or tab strip for a word toggle). A click does not
    toggle it: set it from your window's state. Say the state in the accessible label too ("Following
    your position"); the plate is not announced. A button never toggled paints as before.
    The plated roles read on a vellum page as on a panel; keep `Ghost` and `Icon` buttons off a page.
    `SetPayload` attaches an `FAcUiPayload` (`Key`, `Id`, `Aux`, `Text`), which every click
    carries back in `OnClickedPayload(Button, Payload)` (`OnClicked` still fires), so one
    handler serves a row of buttons. Name it `<Window><Control>` (`MagicNext`): tooling finds
    it by that name. It never takes keyboard focus, so neither Space nor Enter presses it --
  unless it is built shell-focusable (`SetShellFocusable(true)` before it is built; refused after,
  with a warning), which only the shells do (the pre-world, the System Menu and Settings): then it takes the keyboard (Enter and Space
  press it), draws the shell focus edge (its own plate's edge, 2 px `color.text`) while it holds
  it from the keyboard (a focus a click gave it draws none, #7714), sets its label at the shell's text size (a word button on the shell's larger plate), and owns `UButton`'s single-cast `OnReceivedFocus`
  and `OnLostFocus`. C++ only: `SetShellFocusable(true, Surface)` sets its label and glyph on that text surface (#2397:
  the System Menu and Settings keep their 13 pt `Settings` surface; the one-argument form is `Shell`), and `SetLabelSize`
  gives one button's label or glyph another base size before Text Scale (the character screens' primary action and their
  arrows, #9476), `SetLuminous(bool, bStill)` lights a screen's one Primary action from within (a bright gold plate, dark
  ink and a slow glow, still for reduced motion; the Mattekar theme in normal contrast only) and `SetQuietLabel` mutes a
  plateless word button until the pointer is on it. A window never sets it (`Kit.Conformance` flags `shell_focusable_in_window`).
  - `UAcUiTextField` ([Kit/AcUiTextField.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiTextField.h)),
    "Text Field (Mattekar)": a single-line `UEditableTextBox` that paints itself from the theme
    (the well `control.fieldFill` with a 1 px `control.fieldEdge`, a 2 px `color.accent` edge
    while it holds the keyboard, text in `color.text`). `SetPlaceholder` sets the prompt it shows
    while empty, in `control.placeholder` (Title Case, "Search Learned Spells"); leave the
    engine's hint text empty. `SetRole` (`EAcUiTextFieldRole`): `Entry` for free text, `Search`
    for a filter over the window's list, `Numeric` for a whole number (it refuses anything but
    digits and digit grouping, right-aligned). Unlike the other kit controls it takes keyboard focus: typing is text
    entry, which Enter and Escape hand back to the game (Escape keeps the text, except in a `Search`
    field with text, whose first Escape empties it and keeps the keyboard). A `Search` field shows a
    clear control (an x, a kit `Icon` button, `<Field>/Clear` to tooling) at its end while it has text;
    it and `ClearSearch()` empty the field and fire `OnTextChanged`, so the window's filter follows. The window's
    search key (`ui.window_search`, Ctrl+F by default) focuses the first shown `Search` field in
    the window's widget tree, unless the panel overrides `HasSearchField`/`FocusSearchField`
    (Magic does, to show its Spellbook tab first). Name it `<Window><Control>` (`MagicSearch`).
    `SetSurface(Vellum)` paints it for a vellum page (`UAcUiPage`) from the `document` tokens: a
    well a shade darker than `document.ground` with a `document.rule` edge, `document.link` while
    it holds the keyboard, `document.ink` text and a `document.inkMuted` placeholder.
    `SetLeadingGlyph` (C++ only, before the field is built) puts a white glyph, a search's magnifier, before the
    text in the text's colour; it grows with Text Scale.
  - `UAcUiTextArea` ([Kit/AcUiTextArea.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiTextArea.h)),
    "Text Area (Mattekar)": a multi-line `UMultiLineEditableTextBox` for notes, painted from the
    theme as the text field is (the same well, edges and text, and the kit's list scroll bar) and
    wrapping by default. It takes keyboard focus like the text field and Escape hands the
    keyboard back with the text kept, but Enter inserts a new line. `SetSurface(Vellum)` paints it
    for a vellum page, as the text field. Name it `<Window><Control>` (`JournalNotes`).
  - `UAcUiStepper` ([Kit/AcUiStepper.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiStepper.h)),
    "Stepper (Mattekar)": a whole number between two bounds. `SetRange(Minimum, Maximum)`,
    `SetValue` (clamped, no event), `GetValue` (what the field shows now, typed or not, clamped;
    an empty field is the minimum), `Step(Delta)`, and `OnValueChanged(Stepper, Value)`, fired by
    a step or a typed value committed (Enter, or the field losing the keyboard), which then reads
    back clamped. The field shows the value grouped as an item slot's count is ("12,345"), and a
    typed value reads with or without the separators. A Numeric text field sits between two `Compact` buttons, "-" and "+"; the one
    that would pass a bound is off at it. `SetSurface(Vellum)` paints its field for a vellum page. `SetValueName` names what it counts ("days"), which the
    buttons' accessible labels and tooltips say ("Increase days"). The field takes the keyboard;
    the buttons never do. A click into the field selects its number, so typing replaces it.
    `SetRepeatOnHold(true)` (C++ only, off by default) makes a held arrow repeat its step after
    0.4 s, faster the longer it is held, until it is let go or turns off at a bound; a held press
    is not stepped again by its release. `SetWidestValue(Value)` (C++ only) makes the numeric field keep
    room for that value as well as the range's ends, so a column of steppers whose ranges differ keeps one
    width. Its controls are its own: tooling reaches `<Stepper>/Decrease`,
    `<Stepper>/Value` and `<Stepper>/Increase` (`JournalTimerDays/Increase`). `SetMode(Choice)`
  (build time) makes it step through a list the window owns instead: the choice's name
  (`SetChoiceText`) sits between "<" and ">", an arrow only asks to move
  (`OnStepRequested(Stepper, Direction)`, -1 or +1, with the stepper's `SetPayload`) and never
  changes what it shows (the window sets the value the game confirms), `SetStepsAvailable` turns
  off an arrow with nowhere to go, the arrows say "Previous {name}" and "Next {name}", and there is
  no field (`Value` is the name's text block). A handler may rebind the stepper, or take it out of
  its panel and add it back, inside its own click. `SetShellFocusable` (build time; the shells
  only) builds its arrows shell-focusable and sets a choice's name at the shell's text size; C++ only,
  `SetShellFocusable(true, Surface)` sets them on that text surface (#2397). C++ only, `BuildControls()`
  creates its arrows (and field or name) without building its Slate, for a window that needs them first
  (#2511). C++ only, `SetShrinksChoice()` shrinks a choice's name that is too long for the room between the
  arrows, as a kit label does, instead of ending it in an ellipsis.
  - `UAcUiCurrency` ([Kit/AcUiCurrency.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiCurrency.h)),
    "Currency (Mattekar)": an amount of money. `SetAmount` (shown grouped by the culture, its
    sign kept: `UAcUiCurrency::FormatAmount`), `SetIcon` (the currency's own item art, 16 layout
    units after the amount, which Text Scale leaves alone), `SetUnitLabel` (muted text after the
    amount while there is no icon: "pyreals"), `SetCurrencyName` (its tooltip: "Pyreals") and
    `SetTone` (the number's colour: a total the player cannot pay reads `Warning`). It takes no
    clicks. Name it `<Window><Control>` (`VendorPurse`).
  - `UAcUiLevelFrame` ([Kit/AcUiLevelFrame.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiLevelFrame.h)),
    "Level Frame (Mattekar)", Experimental: a creature's or player's level in retail's framed box, a muted
    "Level" caption over the number in strong horn on the inset plate in a 1 px horn edge. `SetLevel` (grouped:
    `UAcUiLevelFrame::FormatLevel`; 0 or less collapses it, so an owner sets what it knows), `SetUnknown` ("???" in
    muted text, for something that has a level not known yet) and `SetFrameSize`
    (`EAcUiLevelFrameSize`: `Regular`, the target frame's header, `Compact`, a tooltip's title line, or `Large`, a
    page's header); in C++ `SetCaption` names it otherwise (the Character sheet's "Character level") and `SetUnknownText`
    replaces "???" (character select's dash, #9476). It takes no
    clicks. Name it `<Window><Control>` (`TargetLevel`).
  - `UAcUiLevelColumn` ([Kit/AcUiLevelColumn.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiLevelColumn.h)),
    "Level Column (Mattekar)", Experimental (its levels and choice are C++ only so far; one consumer, the Map's
    dungeon view, ADR 0058): an elevator column of levels, highest at the top. `SetLevels(Count, Selected, Marked)`
    builds one pooled kit button per level, `Level0`, `Level1`, ... from the top, showing "1", "2", ...;
    the selected level is lit (a toggled Compact button: the accent plate in a horn edge), the others are Ghost
    buttons (no plate until the pointer is over one), and the marked level (where the player stands) has a red
    `color.negative` dot at its leading edge and says "Level 3 of 8, where you are" in its accessible label. A click raises
    `OnLevelChosen` with the level's index; the window decides what to show. With more levels than its room it scrolls,
    and a newly shown level is brought into view. It never takes the keyboard. Name it `<Window><Control>` (`MapDungeonLevels`).
  - `UAcUiButtonPrompt` ([Kit/AcUiButtonPrompt.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiButtonPrompt.h)),
    C++ only (#9506): the picture of the button to press. `SetKeys` takes the pad's button and the keyboard's short key
    name, and the control shows the one for the device in use, changing as the player does; with nothing for that device
    it takes no room. While `ac.Gamepad` is off it always shows the key. Every picture is drawn by the control from
    shapes, letters and theme colors (`Private/Kit/SAcUiButtonPrompt.cpp`), for a pad with the Xbox layout.
    `SetPictureHeight` is 24 layout units by default and grows with Text Scale. `ShowOnly` keeps it on one device's
    button whatever the player uses.
  - `AcOnScreenKeyboard` (`Private/Kit/AcOnScreenKeyboard.h`), C++ only and private to the plugin (#9506): the
    gamepad's keyboard. `Open(Field, Viewport, Options)` types into the text field that holds the keyboard focus, so the
    field keeps its own rules (its limit, a password's dots) and the keyboard never holds the text. `Options` give the
    Done key's word, what Done does, what up from the top row does, and whether names start with a capital. The shells
    open it when A is pressed on a field; a mouse click, a real key or the field losing the focus closes it.
  - `UAcUiItemSlot::ShowItemOf`, C++ only (#9506): show what another slot shows of its item (art, count, cooldown,
    fades, marks), for a second view of a slot another widget owns.
  - `AcUiKitTypes.h` ([Kit/AcUiKitTypes.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiKitTypes.h))
    holds the shared types: `FAcUiPayload`, `EAcUiButtonRole`, `EAcUiTone` (`Normal`,
    `Muted`, `Positive`, `Warning`, `Negative`: body text, muted text and the three status
    colours; `Accent`: something selected or in force, such as an active spell, in
    `color.accent`), `EAcUiTextFieldRole`, `EAcUiTabStripStyle`, `EAcUiLevelFrameSize`, `FAcUiListColumn` with
    `EAcUiCellKind`, `EAcUiStateKind`, `EAcUiClaim`, `EAcUiSurface` (`Panel`, the default,
    or `Vellum`: what a control is drawn on), and `EAcUiVital` (`Health`, `Stamina`, `Mana`).
  - `UAcUiTabStrip` ([Kit/AcUiTabStrip.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiTabStrip.h)),
    "Tab Strip (Mattekar)": `SetLabels`, `SetSelectedIndex` (no event), `SelectTab`, and
    `OnTabSelected(TabIndex)`, fired by a click. The selected tab is marked in horn. A frame's
    strip is its subobject, not a designer variable, so bind its event in the graph (on
    Construct: `GetTabStrip`, then bind `OnTabSelected`), not from the Events panel.
    `SetLabels` keeps the buttons of the tabs that stay, and is safe from an `OnTabSelected`
    handler (tab counts): the change lands once the click returns. `SetStyle`
    (`EAcUiTabStripStyle`): `Tabs` (the default, a frame's page tabs) or `Segmented`, for a
    filter or a mode inside a page: joined segments on one track (`button.tabFill` with a
    `button.edge` hairline), labels in the functional face, the selected segment on the
    `color.selection` plate with a 2 px `color.selectionEdge` edge. Use a segmented strip
    instead of a row of buttons plus a "Showing: ..." line: the selected segment says it.
    A strip short of room never elides, reorders or clips a tab: page tabs keep their full
    padding while they fit on one line, then compress their padding and gaps, then wrap whole
    tabs onto more lines, in order. A wrapped strip takes height from the window's body, so
    give a window with long tab labels room to grow (a resizable frame). A segmented strip is
    one control and never wraps: it asks for its whole one-line width, so give it the room (a
    menu or a row that sizes to its content does); given more than that (a menu widened by a
    longer line), its segments share the width equally. `SetTabCount(Index,
    Count)` shows a count beside a tab's label (a list's length; `-1`, the default, shows none),
    and `SetTabAlert(Index, bAlert)` a small mark in the notification red (the `Negative`
    tone's colour) while the tab wants the player's attention, such as an incoming request.
    Both are safe from an `OnTabSelected` handler. Two C++-only tab gestures (Chat's tabs use
    them): `OnTabContextRequested()` (tab index, screen point) is a right press on a tab, handled
    (no selection, no press, nothing captured) only while something listens; with
    `SetTabsDraggable(true)`, a tab pressed and moved 12 units is a drag: `OnTabDragStarted()`
    (tab index, where it was pressed), `OnTabDragMoved()` (tab index, pointer) on every move after,
    and then exactly one of `OnTabDragReleased()` (tab index, release point, the gap on this strip
    it was released over or `INDEX_NONE` off it) or `OnTabDragCancelled()` (tab index; the mouse
    capture was taken away). The dragged tab is dimmed until it ends, and a drag never selects.
    `IsPointOnStrip` says whether a screen point is on the strip; `FindInsertIndex` (0 before the
    first tab ... the tab count after the last, wrapped lines read line by line) where a drop there
    lands; `UpdateInsertMarker` / `ClearInsertMarker` show or hide the 2-unit insert bar (horn) in
    that gap (P3-27c). Windows that are groups of tabs (Chat's and the split spell bar's; C++ only, #2590) build on three kit
    pieces: `AcUiTabGroups` ([Kit/AcUiTabGroups.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiTabGroups.h):
    the gap a moved tab lands in and each window's main tab after an edit), `IAcUiTabGroupWindow` (a window's
    strip as the drag sees it; `IsMovedByMainTab` false makes its first tab drag alone, as the spell bar's does) and `FAcUiTabGroupDrag` (a tab dragged off into its own window, onto another
    strip, or a main tab moving its whole window, driven by these drag events), with `UAcHudPanel`'s window
    follow (`BeginDragPreview` ... `CancelWindowDrag`) moving the window. For something dragged over a tab (C++ only, #2196: a spell over a spell-bar
    tab number), `FindTabAt` names the tab under a screen point (or `INDEX_NONE`) and
    `SetTabDropVerdict(Index, EAcUiItemSlotDrop)` rings that one tab, 2 px, in horn for `Accept` or
    `Into` and in the notification red for `Reject` (`None` clears it); the owner decides the verdict.
    Its tabs never take keyboard focus unless the strip is built
    shell-focusable (`SetShellFocusable(true)`, C++ only, before it is built; refused after, with
    a warning), which only the shells do (the pre-world shell; Settings' segmented rows with
    `SetShellFocusable(true, EAcTextSurface::Settings)`, at the Settings rows' text size): then each tab takes the keyboard (Enter and
    Space select it as a click does), draws the shell focus edge (2 px `color.text`) while it
    holds it from the keyboard (not after a click, #7714), and sets its text at the shell's size. The strip adds no arrow keys; its owner
    moves the focus. A window never sets it (conformance flags `shell_focusable_in_window`).
    C++ only, `SetKeepsOneLine(true)` keeps page tabs on one line however little room they are given.
    `SetTabEnabled(Index, bEnabled, DisabledReason)` turns one tab off (C++ only; safe before the
    strip is built and kept across `SetLabels` for the tabs that stay): a click, `SelectTab` and the
    keyboard pass it by, a segment draws on the `button.disabledFill` plate (the Classic theme's
    disabled bar) with its label in `color.textMuted`, and `DisabledReason`, when given, is its
    tooltip. `SetSelectedIndex` never shows it selected (the call changes nothing); an owner whose value
    is such a tab calls `ClearSelection()` (C++ only) to show none, and `GetSelectedIndex` then returns
    `INDEX_NONE` until the next `SetSelectedIndex` or `SelectTab`. `IsTabEnabled(Index)` reads it back
    (false for an index out of range).
  - `UAcUiListRow` ([Kit/AcUiListRow.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiListRow.h)),
    "List Row (Mattekar)": a row of a list, in columns. `SetColumns` takes `FAcUiListColumn`s
    (`FixedWidth` in layout units, which grows with Text Scale for a text, number or currency
    column, or zero to share the rest by `FillWeight`; `Align`; `bEllipsis`; `Kind`: `Text`,
    `Number`, `Icon`, `Currency` or `Item`). `SetCells` sets each column's text, `SetCellIcon` an
    icon column's texture (null clears it), `SetCellCurrency(Column, Amount, Icon)` a currency
    column's grouped amount with its currency's icon after it (`SetCellText` there shows text, a
    reason there is no price, with no icon), `SetCellItem(Column, Art, bFavorite, bProtected)` an
    item column's art on a kit item slot at 32 units (the row's own control, `<Row>/Item`, taking
    no pointer; `GetCellItemSlot` reaches it, for a count), `SetCellSwatch(Column, Color)` an icon column's colour
    swatch in a 1 px `control.fieldEdge` hairline instead of a picture (a colour setting's row; set it
    again after a contrast change), `SetCellTone` a cell's `EAcUiTone`,
    `SetRowTooltip` its tooltip. An idle row is
    the raised plate in a 1 px muted hairline; `SetSelected` marks the window's choice with the
    selection plate and a 2 px selection edge; `SetUnavailable` mutes its text (it still selects). A click carries its payload
    (`OnClickedPayload(Row, Payload)`), and it never takes keyboard focus. A left double-click
    carries it too (`OnDoubleClickedPayload`): while something listens it is the row's (one click,
    then the double-click, never a second click); a row nobody listens to takes it as a second
    click, as a plain button does. In C++, `OnPayloadHovered()` and `OnPayloadUnhovered()` carry
    the payload as the pointer enters and leaves the row (the Vendor appraises the goods a player
    reads). `SetActionCursor(true)` asks for the action cursor while the
    pointer is over a row that acts when used (a vendor's goods). `SetQuiet(bQuiet, HeadlineSize)` (C++ only)
    draws it as character select's rows over a scene: no plate or hairline until hovered or selected, its first
    cell in the display face at that size. `SetDragProvider` (C++) lets
    the row start a UMG drag and drop (the Magic window's learned spells drag onto the action
    bar); unbound, the default, the row never drags. Pool rows by slot:
    name them `<Window><List>Row<n>` (`MagicSpellRow0`), keep them, and rebind their cells,
    payload, tooltip and selection when the list changes; the payload says which data a row
    shows. `SetNote` (C++ only) puts a few words in a tone of their own, and a small bar, after one
    column's text. `UAcUiListRow::MakeHeader(Tree, Name, Columns, Labels)` builds the column header
    (muted captions over a rule, taking no clicks), and `UAcUiListRow::ColumnWidth(Columns,
    Index, RowWidth)` tells a plain row container (one holding a stepper or a remove button,
    which a row may not) where each column falls, so it lines up under the same header;
    `UAcUiListRow::ArrangePlainRow(Row, Columns, Cells)` lays such a container out in those columns
    (a fixed column's cell is a `USizeBox`, given the column's width; call it again after a Text
    Scale change). A cell
    with an ellipsis that is too narrow for its text is reported `elided` by the text check,
    not as overflow. C++ only, `SetFlat(true)` draws no plate at rest, for a long list on a panel of its
    own, and `SetTextSize(Size)` sets its cells' text size before Text Scale (0, the default, is the HUD's).
    `SetShellFocusable(true)` (build time) lets a shell surface's row take the keyboard; the shell selects
    the row it focuses, and the selection plate is its focus mark.
  - `UAcUiItemSlot` ([Kit/AcUiItemSlot.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiItemSlot.h)),
    "Item Slot (Mattekar)": one square tile that shows an item's art (`SetArt` with an
    `FAcUiItemArt`: its type's backdrop, the magical effect as a flat texture or a rim material,
    underlay, base and overlay; `bMissingBase` shows a diagnostic mark) or nothing (`ClearArt`: an
    empty slot, a `color.panelInset` well in a 1 px `slot.emptyEdge`; the well, its edge and the
    state rings sit on whole physical pixels, so an edge is the same width everywhere at a fractional
    UI Scale: 1 unit rounds to a whole number of pixels, at least one). `SetEmptyArt(Texture)` gives
    an empty slot art of its own in the item's place instead of the well (the paper doll's places
    show retail's slot-type underlays), on whole pixels, the inset margin left clear; a filled or
    locked slot ignores it, `ClearArt` keeps it, null brings the well back. It paints every state inside
    the tile and nothing around it, so tiles abut on a zero-gap grid: at rest a filled slot is its
    art alone. `SetTileSize` (32, 48 or 64 on a grid) and `SetArtInset` (a margin, 2 in a 36 cell
    of 32 px art); `SetCount` (a stack's count, outlined in `slot.keyline`, shortened to fit:
    "25k"; below 0 none). Counts fit the allotted tile at its rendered scale on one line;
    if even the shortest count is too wide, only its font size is reduced. `SetMarks(bFavorite, bProtected)` (a star and a padlock on keyline
    discs), `SetFullness(Ratio, Tone)` (a container's bar over the art's trailing edge; below 0
    none), `SetKeyLabel(Text)` (the key that uses the slot, "1" or "Ctrl+1", in its top-left corner in
     `color.accent` outlined in `slot.keyline`, its face shrunk until the whole chord fits the tile on one
     line; empty shows none; `ClearArt` keeps it, so an empty slot still shows its key),
     `SetCooldown(Ratio, RemainingSeconds)` (a `color.panelInset` scrim over `Ratio` of the art from the
     bottom with the whole seconds left, rounded up, in its centre; a ratio of 0 or less, or `ClearArt`,
     hides it; `GetCooldownRatio` reads it back), `SetCooldownEdge` (`EAcUiItemSlotCooldownEdge`: `Bottom`,
     the default, or `Top`, the scrim coming down from the art's top, as a pinned effect drains; `ClearArt`
     keeps it), `SetCooldownGreyed` (the cooldown's share drawn as `SetDesaturated` draws the whole art, in
     greys and lightly darkened, in place of the scrim, the rest in colour, so a full share looks exactly like
     `SetDesaturated`, as a pinned effect drains; the scrim where the material is missing; off by default,
     `ClearArt` keeps it; `IsCooldownGreyed` reads it back), `FAcUiItemArt::BackdropColor` (a flat fill under the art
     where it has no `Backdrop` texture; first-party spell art passes retail's level bubble as `Backdrop` instead, #2334; clear, the default,
     draws none), `SetLabel` (a list row: the tile at its leading end, the label beside it, the states over
    the row). States: `SetSelected` (a 2 px `color.selectionEdge` ring inside the edge with a 1 px
    `slot.keyline` inside it), `SetOpen` (a container whose contents show: the gold ring alone),
    `SetCheckMark` (`EAcUiItemSlotCheck`: selection mode's corner mark, hollow or checked),
    `SetLootTier` (C++ only, `EAcUiLootTier`: an item's best cantrip, a glow in its `loot.*` colour rising from the
    art's foot behind the art, under every other state; `Unexamined`, a magic item not yet appraised, a dashed 1 px
    `color.textMuted` edge; `None` and `Plain` draw nothing, nor does an empty slot; `ClearArt` clears it),
    `SetPending` (its art faded while a request runs), `SetDimmed` (its art faded by the window's own rule, as salvaging dims another material; the pointer still reaches it), `SetStagedMark(bStaged, Art)` (the item set aside for a trade, as on the vendor's sell list: `Art`, retail's sell-state overlay, over the item's art at full strength even while dimmed, else the kit's `color.positive` wedge in the art's leading top corner; never on an empty slot, cleared by `ClearArt`; `IsStagedMarked`, `GetStagedMarkArt`), `SetDesaturated` (the item not in effect now, as an inactive effect pin: its art in greys and lightly darkened at full opacity, through the kit's `M_ItemDesaturate` material, faded as `SetDimmed` where that is missing; the pointer still reaches it), `SetDropFeedback(Drop, DropArt)` (`EAcUiItemSlotDrop`:
    `Accept`, the gold ring over `slot.acceptWash`; `Into`, the same with an arrow; `Reject`, a
    `color.negative` ring over `slot.rejectScrim` -- or, for these three, `DropArt` drawn over the
    item in their place (first-party windows pass retail's verdict art; High Contrast keeps the
    ring under it); `InsertBefore` and `InsertAfter`, a
    `color.accent` bar on its leading or trailing edge; `Legal`, a 2 px gold ring with no keyline or wash), `SetLocked` (a
    place not open to items: empty, a dimmed well under a `color.textMuted` padlock; filled, a
    `color.warning` ring with its keyline, below a drop verdict or the selection), and under the
    pointer a `slot.hoverWash` (not on an empty or pending slot), where a filled slot also takes the
    action cursor. A click, a double-click and a right-button press carry its payload
    (`OnSlotClicked`, `OnSlotDoubleClicked`, `OnSlotRightPressed` with the screen point); an empty
    slot takes no press. `SetDragProvider` builds the drag a press starts (its source is the user
    widget the slot is built in), and `SetDropHandler` takes a drop (false leaves it to the
    slot's parents). It never takes keyboard focus. Pool slots by place (`InventoryEmpty0`); inside
    a composite the slot is that composite's control: the Inventory's item widgets reach theirs as
    `<Item>/Slot` (`InventoryItem3/Slot`).
  - `UAcUiContextMenu` ([Kit/AcUiContextMenu.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiContextMenu.h)),
    "Context Menu (Mattekar)", still `Experimental`: a menu a window opens at the pointer (`OpenAt`,
    `OpenAtCursor`: an item's right-click) or under one of its controls (`OpenBelow(Anchor, bAlignRight)`). Put it in the window's
    tree as a zero-size anchor (collapsed while closed): the walks that bind interface audio, check
    conformance and read the text reach its entries through it, and tooling names them
    `<Menu>/Item<n>` (`InventoryItemMenu/Item0`). While open its plate (`color.panel` in a 1 px
    `color.accent` edge) shows above every window on the game viewport's overlay, at the viewport's
    UI Scale, beside its anchor and kept inside the viewport, and it counts as HUD for the pointer.
    `SetItems` takes `FAcUiMenuItem`s (a Title Case label, the payload a choice carries,
    `bEnabled` and a `DisabledReason` shown as its tooltip, a button role -- Ghost, or Destructive only
    for what cannot be undone -- and `bSeparatorBefore` for a rule starting a group); they are pooled
    Ghost kit buttons `Item0..N`; their text and rows follow Text Scale, and the menu sizes to
    its widest row up to the viewport width (the kit label-fit rule handles narrower space).
    Or `SetContent` shows the
    window's own controls (a settings panel), which become the menu's (`InventorySettingsMenu/InventoryIconSize/Tab0`).
    A choice closes the menu, then fires `OnItemChosen(Menu, Payload)`; it also closes on a press
    anywhere outside it and its opener, on Escape before any window's own step, when another kit
    menu opens, and through `Close`; `OnClosed` fires once each time. One kit menu is open at a
    time (`GetOpenMenu`). It never takes keyboard focus.
  - `UAcUiVitalMeter` ([Kit/AcUiVitalMeter.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiVitalMeter.h)),
    "Vital Meter (Mattekar)": a thin meter for one vital of someone a window lists (a fellow).
    `SetVital` (`EAcUiVital`) picks its fill, `meter.health`, `meter.stamina` or `meter.mana`,
    on a `control.trackFill` track in a 1 px `control.fieldEdge` edge, so an empty meter still
    shows where it is. `SetValues(Current, Maximum)` fills their share (nothing while the maximum
    is 0). It takes no clicks: put it under a list row, not in one. Name it by slot
    (`SocialFellowHealth0`).
  - `UAcUiColorWheel` ([Kit/AcUiColorWheel.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiColorWheel.h)),
    "Color Wheel (Mattekar)", still `Experimental`: a colour picker. A disc of hue (around it, red to
    the right) and saturation (out from its centre), drawn from the engine's colour-wheel picture darkened to the
    value, beside a strip of value (full at the top). A left press on either picks the colour under
    the pointer and follows it while held; `OnColorChanged(Wheel, Color, bCommitted)` fires as it
    moves (not committed) and once more when the press ends (committed). The pointer is never
    hidden, scaled or moved. `SetColor`/`GetColor` take an opaque sRGB `FColor`; a grey or black
    keeps the hue shown. The selector is a 2 px `color.text` ring with a 1 px `slot.keyline` ring
    inside it; the disc and strip have a `control.fieldEdge` hairline. It never takes keyboard
    focus: pair it with a kit text field for "#rrggbb" (the keyboard's and tooling's way in). The
    HSV mapping is pure (`HsvFromColor`, `ColorFromHsv`, `DiscOffsetFromHsv`, `HsvFromDiscOffset`).
    Name it `<Window><Control>` (`ChatSettingsWheel`).
  - `UAcUiCheckBox` ([Kit/AcUiCheckBox.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiCheckBox.h)),
    "Check Box (Mattekar)": a `UCheckBox` that paints itself from the control tokens (a
    `control.checkFill` box with a horn edge, lifted to `control.checkHoverFill` under the
    pointer, and a check mark in `control.markEdge` when checked) and owns its label
    (`SetLabel`, body text). `SetPayload` attaches an `FAcUiPayload`, which every change carries
    in `OnCheckChangedPayload(CheckBox, bIsChecked, Payload)`. It never takes keyboard focus, so
    Space never toggles it in-world. Its label fills the width beside the box, so a long label set
    to wrap (`GetLabelText()`, `SetAutoWrapText`) wraps at the row's width. Name it
    `<Window><Control>` (`MagicSchool1`). `SetBoxSize` (`EAcUiCheckBoxSize`, also designer-editable)
    picks the box: `Regular` (16 units, the default) or `Large` (24, its corners, edges and check mark
    scaled with it; Settings' rows use it beside their stepper arrows); Text Scale leaves both alone.
    `SetShellFocusable` (build time; the shells only, C++ only) makes it take the keyboard and draw the
    shell focus edge just outside itself (keyboard focus only, as a button's). On Classic it draws retail's
    gem, ringed just outside in the horn so the dark unchecked gem reads on a dark ground (#7714).
  - `UAcUiSlider` ([Kit/AcUiSlider.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiSlider.h)),
    "Slider (Mattekar)", Experimental (its first consumer is Settings): a `USlider` that paints itself
    from the theme (a `control.trackFill` track in a horn edge, `control.trackDisabledFill` when off,
    and a `color.accent` thumb in a `control.markEdge` rim, lifted under the pointer) and repaints on a
    High Contrast, Text Scale or theme change. The rest is `USlider`'s: `SetMinValue`, `SetMaxValue`,
    `SetStepSize`, `SetValue`, `OnValueChanged`, and `OnMouseCaptureBegin`/`OnMouseCaptureEnd` for a
    drag's start and end. It never takes keyboard focus; `SetShellFocusable` (build time; the shells
    only, C++ only) makes it take the keyboard and draw the shell focus edge. Show its value in a text
    readout beside it. Name it `<Window><Control>` (`UiScaleSlider`).
  - `UAcUiStateBlock` ([Kit/AcUiStateBlock.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiStateBlock.h)),
    "State Block (Mattekar)": what a list or page shows when it has nothing to show, instead of
    a "0 items" line. `SetState(Kind, Title, Detail)` (`EAcUiStateKind`: `Empty`, `Loading`,
    `Unavailable`, `Error`, which colours the title and the short rule over it), and
    `SetAction(Label, Payload)` for an optional kit button under the text (an empty label
    removes it), whose click reaches `OnActionClicked(Block, Payload)`. The action is the
    block's own control: tooling reaches it as `<Block>/Action` (`MagicSpellState/Action`).
    `SetSurface(Vellum)` paints it for a vellum page: `document.ink` under a `document.rule` for
    `Empty`, muted ink for `Loading`, and `document.link` for `Unavailable` and `Error` (the HUD's
    warning and negative colours do not read on vellum). Its title and detail wrap to its width on the
    paint that shows it inside a HUD panel (the panel's settle pass reaches them through the C++-only
    `ForEachWrappingText`).
  - `UAcUiSection` ([Kit/AcUiSection.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiSection.h)),
    "Section (Mattekar)": a collapsible section of a list, a header over its content (one
    widget: the section's rows). The header reads as a heading, not another row: a chevron and
    `SetTitle` in horn (`color.accent`, as Settings' section headings; Title Case, the
    functional face), `SetCount` muted and grouped after it (`-1`, the default, shows none), and
    a 1-unit horn rule across the section under the header, collapsed or not. Give a section more
    room above it than the rule leaves below. A header click expands or collapses the section and fires
    `OnExpansionChanged(Section, bExpanded, Payload)`; `Toggle()` does the same. `SetExpanded`
    restores a state the window keeps (a saved preference, a search that opens a section with
    matches) with no event, and `SetPayload`'s `Key` names the section for the window. A
    collapsed section collapses its content, so tooling reports what is inside `no_geometry`
    until it is expanded. The header is the section's own control, a `Ghost` kit button that
    reads "Not acquired (12), expanded" to a screen reader and in its tooltip: tooling reaches it as
    `<Section>/Header` (`CharacterSectionAugmentationsNotAcquired/Header`). Name a section
    `<Window>Section<Name>` and keep it: a window that rebuilds its content re-adds the same
    sections.
  - `UAcUiPage` ([Kit/AcUiPage.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiPage.h)),
    "Page (Mattekar)": a vellum page, the one light surface in a dark interface (ADR 0046
    section 3): journal pages, contract text and the pre-world's lore. A `UBorder` that paints its ground
    (`document.ground`) in a 1 px `document.rule` edge and pads its one child; it passes the
    pointer through to its window. Everything on it paints from the `document` tokens: kit
    fields, text areas, steppers and state blocks take `SetSurface(Vellum)`, and its own words
    come from `UAcUiPage::MakeText(Tree, Name, Text, Role, bMuted, bWrap, Surface)`, in
    `document.ink` (or `document.inkMuted` for captions and units), repainted by role on a
    contrast or theme change. `Surface` defaults to the HUD (a window's page); the pre-world
    passes `Shell`. The `Lore` role sets prose, on the HUD a step larger than the HUD's own.
    `UAcUiPage::MakeRule(Tree,
    Name)` draws a `document.rule` hairline across it between its parts.
  - `UAcUiConfirmation` ([Kit/AcUiConfirmation.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiConfirmation.h)),
    "Confirmation (Mattekar)": the inline confirmation. Its content is the control that asks
    (an Abandon button, a row of actions). `Ask(Question, ConfirmLabel, ConfirmRole, Payload,
    Claim)` puts the question in the content's place, on a raised plate with a horn edge, with
    two buttons: Confirm (labelled with the action, "Abandon", in its role: `Destructive` for
    what cannot be undone) and Cancel (`SetCancelLabel`, "Cancel" by default). The answer puts
    the content back and fires `OnConfirmed` or `OnDismissed` with the question's payload.
    `EAcUiClaim::Confirmation` (the default) claims the keyboard for the prompt while it asks:
    Enter confirms, Escape dismisses it before anything else, and every other key (Space too)
    reaches the game; a claim asked for while the player types is granted when the typing ends.
    `EAcUiClaim::None` leaves the keyboard alone (an invite that must not take Enter from chat),
    so only a click answers it. Either way the window's Escape dismisses a pending question
    before the window closes, and closing the window dismisses it. Its buttons never take
    keyboard focus. Asked inside a scroll box, it scrolls the nearest one it is in the least that
    shows the whole question and both answers once they are laid out (a question asked at the fold
    is taller than the control it replaces). The prompt is its own (`IAcUiKitChrome`): tooling reaches
    `<Confirmation>/Confirm`, `<Confirmation>/Cancel` and `<Confirmation>/Question`
    (`JournalAbandonPrompt/Confirm`). Name it `<Window><Action>Prompt`.
    `AskQuantity(Question, ConfirmLabel, Minimum, Maximum, Value, ValueName, ...)` asks for a
    quantity ("Drop how many Pyreals?"): a stepper sits between the question and the buttons,
    and the answer's handler reads `GetQuantity()`; tooling reaches it as `<Confirmation>/Quantity`.
    `SetPadFocusable(true)` (C++ only, also on `UAcUiButton` and `UAcUiListRow`) lets a shell's gamepad focus its two
    answers, starting on Cancel when the pad leads. The keyboard reaches them too, unless `ac.Gamepad` is 0.
    `Reword(Question)` (C++ only) changes a pending question's words and nothing else (a name
    that arrived after it was asked: "Take how many Pyreal?" becomes "... Pyreals?").
  - `UAcUiDropdown` ([Kit/AcUiDropdown.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiDropdown.h)),
    "Dropdown (Mattekar)": a choice of one option from a short list (a sort order, a filter).
    `SetOptions` takes keyed options (`FAcUiDropdownOption`: `Key`, `Label`), so the window acts
    on keys and relabelling changes nothing; `SetSelectedKey` shows one without an event, and
    `OnKeyChanged(Dropdown, Key)` fires only for the player's pick (`SelectKey` picks as the
    player does, for a test). Re-setting the key it shows, or the same options, leaves an open list
    open, so a window may re-assert both on every refresh (#2467); showing another key closes it.
    The closed box paints as a `Secondary` button with its arrow; the
    open list's chosen row sits on the selection plate. `SetAccessibleLabel` ("Sort items") is
    also its tooltip. While any dropdown's list is open no kit tooltip shows (its own included).
    In a window it takes no keyboard focus from a click. In a shell, unless `ac.Gamepad` is 0 (#9506), the focus
    reaches the closed box: left and right choose the option before or after, A opens the list, up and down mark an
    option in it, A takes the marked one and B shuts the list with nothing chosen (#3782). `ac_ui` does not pick from
    an open list.
    `SetTextSize` (C++ only) sets its text at a shell's size.
  - `UAcUiRichTooltip` ([Kit/AcUiRichTooltip.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiRichTooltip.h)),
    "Rich Tooltip (Mattekar)": a tooltip's body laid out from an `FAcUiRichTooltipContent`: a
    title, subtitles, section headings, label-and-value rows (the value in its `EAcUiTone`, and
    an optional small icon before the label: `AddRow(Label, Value, Tone, Texture)`, a spell's
    icon), wrapping notes (a note may set words apart in the accent, as a key's name is on an item
  slot: the line's `Emphasis`, `AddNote(Text, Tone, Emphasis)`, "Ctrl" in "Hold Ctrl for more
  detail.") and rules (`AddTitle(...).AddRow(Label, Value)`). A title may take a theme colour in place of
  `color.text` (the line's `ColorToken`, `AddTitle(Text, ColorToken)`: an item's name in its cantrip's `loot.*`
  colour; a token the theme lacks draws `color.text`). A line of badges stands in for
  words (`AddBadges`, line kind `Badges`), at the line's end: each `FAcUiRichTooltipBadge` is `Layers` of
  white textures drawn over each other, each tinted with its `ColorToken`'s theme colour (none: `color.text`),
  at 20 units (`AcUiKitMetrics::RichTooltipBadgeSize`). Its `Label` is never drawn, but screen readers and
  `ToText` read it (the world tooltip's portal badges: a violet portal under a red strike beside a hand or an
  arrow). `AddColumnBreak()`
    starts another column beside the one before for content too tall for one (a second break starts
    a third) (each column is at most as wide
    as a one-column tooltip; a break never leads, never doubles, and drops a rule just before
    it; `ToText` skips it). To give a widget one, call
    `UAcTooltipWidget::ApplyRich(Widget, Provider)`: the shared tooltip surface asks the provider
    for content when the widget is hovered, and a few times a second while it stays shown, so
    data that arrives meanwhile appears (the Inventory's item details). `UAcTooltipWidget::GetText`
    reads its words, and `ac_ui tooltip` renders it. No tooltip shows while a drag is in progress
    (the drag carries its own picture and hint). A provider may read
    `UAcTooltipWidget::IsFullDetailHeld()` (Ctrl held, or `ac_ui tooltip full_detail:true`) to show
    more; the surface asks it again at once when Ctrl is pressed or released (the Inventory's item
    tooltips add each spell's description). A C++ window that places one in a frame of a set width
    calls `SetFillsWidth(true)`: one column fills the frame, the lines wrap at its width, and a row's
    label and value share it, each taking what it needs while both fit on one line, else the shorter
    keeping its width and the other wrapping in the rest (`SplitRowWidths`; the target frame's
    Details, 320 wide at every Text Scale). A C++ provider fitting tall content to the screen (#2238; the Inventory's
    item tooltips) reads `UAcTooltipWidget::GetRichTooltipRoom(Source)` (the viewport in layout units
    less the panel's padding and a margin), measures with `UAcUiRichTooltip::MeasureLineHeight` (a
    line's height at a column measure, wrapped as Slate wraps it), `GetDefaultColumnWidth` and
    `GetColumnSpacing`, may narrow every column with `FAcUiRichTooltipContent::ColumnMeasure` (before
    Text Scale; 0 is the kit's 360), and may cut a note at a word with `ShortenNote(Text, MaxLines,
    Width)`, which ends it in "...". These are C++ only.
  - `IAcUiKitChrome` ([Kit/AcUiKitChrome.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiKitChrome.h)):
    a composite that owns controls outside the panel's widget tree (the frame's title, close
    control, status line and tabs; a tab strip's tabs; a section's header) lists them through `ForEachKitControl` and
    finds one by name through `FindKitControl`. Interface audio binds those controls, conformance
    checks them, and tooling clicks them by name. **Qualified names:** a control inside a
    composite is `<Composite>/<Control>`, one segment per composite level, resolved left to right
    (`MagicEffectFilter/Tab2` is the third segment of Magic's effect filter strip). The window
    frame is the exception: its own controls keep their plain names, so `WindowClose` and `Tab0`
    always mean the frame's, never a standalone strip's `Tab0`. Interface audio: a kit button,
    list row, item slot, tab or slider binds its own press or release cue when it is built, however
    late its panel adds it; a plain `UButton` or `USlider` has the cue only when it is in the panel
    as the panel is constructed (no panel walks its tree per tick).
  - `AcUiKitGlyphs` ([Kit/AcUiKitGlyphs.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiKitGlyphs.h)):
    C++ only, glyph labels for a `Compact` or `Icon` button beyond the stepper's own "<", ">", "-" and "+":
    `SetStepDown(Button)` and `SetStepUp(Button)` (#2228) label it with a down or an up arrow, the stepper's ">"
    or "<" turned a quarter clockwise, for lowering or raising a value a step (the creator's Skills page);
    `SetDisclosure(Button, bOpen)` (#7751) labels it as a drawer pull's arrow, down while what it shows is folded
    and up while it is open (the target frame's Details). They
    match the stepper's arrows at every Text Scale; the button still needs its accessible label. Glyphs are only
    ever added.
  - `FAcUiDeferredRebuild` ([Kit/AcUiDeferredRebuild.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/Kit/AcUiDeferredRebuild.h)):
    not a widget, a window's guard for a rebuild that takes pooled widgets out of a panel and
    adds them back. Taking a widget out releases its Slate handles, and while Slate routes a
    click, drop or key the event's widget path still holds its tree, so a widget added back from
    inside its own event reuses that tree and never repaints its text or style again (#1928).
    Start the rebuild with `if (ContentRebuild.DeferWhileRoutingInput(*this, [this]() {
    RebuildContent(); })) { return; }`: outside input it rebuilds at once, and inside it the
    rebuild runs once on the next tick. Keep the helper a member of the window. A window that
    builds fresh widgets each time, or updates its pooled ones in place, needs none.
  - All of them repaint on a High Contrast, Text Scale or theme change, and none but the text
    field, the text area and a stepper's field take keyboard focus (a button or stepper built
    shell-focusable for the pre-world is the one exception; a window never builds one).
- **Failure policy:** mods are optional extensions. A missing or invalid entry
  logs a warning and is skipped; it never breaks the first-party HUDs and there
  is no native fallback for an extension widget. `ac.UiMods 0` disables the
  loader entirely.

## The player's own character (v17)

`UAcUiModel::GetPlayer()` (`UiModelVersion` 17, #10576) returns `UAcUiPlayer`
([AcUiPlayer.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiPlayer.h), types in
[AcUiPlayerTypes.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiPlayerTypes.h)), under
**Mattekar > UI > Player** in the Blueprint palette. It is what a mod that keeps the character
buffed, or acts for the player in other ways, reads and asks for. It has its own structs, so
the game's internal models are not part of the contract; like `UAcUiModel` it only grows.
Automating play with it is the player's own choice: nothing limits or flags a mod for it.

- **Not loaded is not none.** Each getter returns a bool: false while its data is not loaded
  (at login, between worlds, out of the world), true with an empty list when there is nothing.
  A mod must not read a false answer as "no buffs". The getters are callable nodes rather
  than pure ones, so a loop over a list does not fetch it again for each step.
- **Getters:**
  - `GetActiveEffects(Effects)`: each enchantment on the player (`FAcUiEffect`): its spell,
    name, `Category` and `Power`, helpful or harmful, and for a timed one `DurationSeconds`
    and `RemainingSeconds`, the time left as of this call (never below 0). A spell cast
    again over a weaker or stronger one leaves both as entries (layers); in one `Category`
    the highest `Power` is the one in force. `bSustained` marks a worn item's spell
    (`SourceIid` is the item), which lasts as long as the item is worn.
  - `GetKnownSpells(Spells)` and `FindSpell(SpellId, Spell)`: the learned spells
    (`FAcUiSpell`: level 1 to 8, school, category, power, base mana, duration,
    `bSelfTargeted`, `bHelpful`). `FindSpell` also finds a spell the player has not learned
    (`bKnown` false) and answers false for an id the client does not know.
  - `GetAttributes`, `GetMaximumVitals` (the most health, stamina and mana; what the player
    has now is still `GetVitals`) and `GetSkills` (`FAcUiSkill` with its `Training`): each
    with the base value and the value with enchantments and vitae.
  - `GetItems(Items)` and `FindItem(Iid, Item)`: every owned item, in any pack or worn
    (`FAcUiItem`: kind, name, item type mask (`0x8000` a wand, staff or orb), the pack that
    holds it, whether and where it is worn, where it can be worn, stack and uses).
  - `GetActivity(Activity)`: the combat mode, the mode a change is on its way to, whether a
    cast is under way (`bCasting`, `CastingSpellId`) and whether an item action is pending.
    It is read live: right after a `CastSpell` that answered true, `bCasting` is already
    true. `bCastingKnown` false means this client cannot tell casts (the retail backend):
    then `bCasting` stays false and `OnCastEnded` never comes.
- **Events** (no parameters, read the getter): `OnEffectsChanged` (an effect came, went or
  was renewed; time running down is no change, so a countdown never broadcasts),
  `OnKnownSpellsChanged`, `OnStatsChanged`, `OnItemsChanged`, `OnActivityChanged`. Each also
  comes when its data loads and when the player leaves the world. `OnCastEnded(Result)` comes
  once for each cast that ended (any player or mod cast, and any plugin cast that was sent to
  the server; a plugin's pre-send refusals are not reported): `Outcome` is `Succeeded`,
  `Fizzled`, `Refused` (no mana, no target, too busy, the wrong mode, called off) or `Unknown`
  (the server never said; a sent cast left unanswered for 15 seconds ends so), and `Message`
  gives a refusal in the player's words, for display only.
- **Actions** answer true when the request went, by the same gated path as the game's own
  windows; the server still decides, so read the getters or events for the outcome. All are
  refused out of the world.
  - `EquipItem(Iid)`: wear or wield an owned item where it belongs; refused for one already
    worn, and while another item action is pending.
  - `UnequipItem(Iid)`: put a worn item back in the pack.
  - `UseItem(Iid)`: use an owned item (a potion, a mana stone). An item used on something (a
    healing kit) asks the player for its target, as using it from the pack does; refused
    while such a question is open.
  - `RequestCombatMode(Mode)`: enter `Peace`, `Melee`, `Missile` or `Magic`; asking for the
    current mode changes nothing. Magic needs a wielded caster, and without one the player is
    told so. It answers false on the retail backend.
  - Casting stays `UAcUiModel::CastSpell(SpellId)`.
- **Not covered yet:** the result of an item action, using an item on a chosen target, an
  item's burden, value or icon, level and experience, item cooldowns, cast results and mode
  requests on the retail backend.

## Nearby world objects (v18)

`UAcUiModel::GetNearby()` (`UiModelVersion` 18, #10580) returns `UAcUiNearby`
([AcUiNearby.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiNearby.h), types in
[AcUiNearbyTypes.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiNearbyTypes.h)), under
**Mattekar > UI > Nearby** in the Blueprint palette. It exposes the named objects the session
knows around the character -- up to 240 m and the 512 nearest named objects on the native
client, or the radar's contacts on retail (where kind, class id, item type and stack size are
not known). It is what the session knows, never the whole world. Like `UAcUiModel`, its types
are its own and only grow.

- **Not loaded is not none.** `IsLoaded()`, `GetObjects(OutObjects)` (nearest first) and
  `FindObject(Iid, OutObject)` each answer `false` while the list is not loaded (before the
  first gather, during a portal transition, or outside the world), and `true` with an empty list
  when loaded and nothing is nearby. `GetObjects` and `FindObject` are callable nodes rather
  than pure ones so loops do not re-fetch the list on every step.
- **Each `FAcUiNearbyObject`** carries `Iid`, `Name`, `Kind` (`EAcUiNearbyKind`: `Other`,
  `Player`, `Corpse`, `Portal`, `Lifestone`, `Vendor`, `Monster`, `Npc`, `Door`, `Sign`,
  `Container` for placed chests/vaults apart from corpses, and `Item` for loose ground items
  that can be picked up; a fellow is `Player` with `bFellow` true), `Wcid` (class id; 0 when
  unknown), `ItemType` (0 when unknown), `StackSize` (1 for non-stackable or unknown),
  `bAttackable`, `bPet`, `bFellow`, `Distance` (AC meters, as of the call), and `Relative`
  (`+X` right, `+Y` ahead, `+Z` up in AC meters, same frame and unit as
  `FAcUiRadarContact::Relative`).
- **Events:** `OnObjectAppeared`, `OnObjectLeft`, `OnObjectChanged` (name, kind, stack size or
  flags changed on the same live object), and `OnLoadedChanged`. Movement alone never
  broadcasts; read `Distance` and `Relative` when needed. A reused object id with a different
  instance or class id leaves and appears again rather than updating in place. The list clears
  on leaving the world and across portals so nothing from the old place remains.
- **Demand-gated shared gather (how it starts and stays alive):** the gather does not run
  until a mod (or Find Target) asks for it. The first call to `IsLoaded`, `GetObjects`, or
  `FindObject` -- or binding any nearby event -- starts the gathering, and `OnLoadedChanged`
  fires with `true` once the first list is ready. What keeps the list alive:
  - **Binding any nearby event** (`OnObjectAppeared`, `OnObjectLeft`, `OnObjectChanged`, or
    `OnLoadedChanged`) keeps the gather running continuously with no timeout until your panel
    unbinds or is destroyed. A mod that only listens to events keeps hearing without ever
    calling a getter.
  - **Polling without a bound event** keeps the gather alive for a **5-second lease** after
    the last `IsLoaded`, `GetObjects`, or `FindObject` call. Once 5 seconds pass with no bound
    event and no getter call, the list drops back to unloaded so the next call restarts it
    from `false`. A mod that checks on a slower timer (for example every 10 seconds) should
    bind `OnLoadedChanged` (or another nearby event) to keep the list warm, or wait for
    `OnLoadedChanged(true)` after its first call.
  - The shared gather never opens Find Target or changes its options.

## Chat commands, local lines and system messages (v19)

`UAcUiModel::GetChat()` (`UiModelVersion` 19, #10581) returns `UAcUiChat`
([AcUiChat.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiChat.h), types in
[AcUiChatTypes.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiChatTypes.h)), under
**Mattekar > UI > Chat** in the Blueprint palette. It lets a Blueprint-only mod register its own
slash commands, print local-only output into the player's chat, and read recent game system
messages. Like `UAcUiModel`, its types are its own and only grow.

- **Slash-only mod commands (`/` vs `@`):**
  - `RegisterCommand(Owner, Word, HelpText, Handler, OutStatus)` registers a lowercase ASCII
    command word (`1..32` characters, starting with a letter, body `[a-z0-9_-]`; an optional
    leading `/` is stripped, while `@` is refused as `InvalidWord`). `Owner` defaults to `Self`
    in Blueprint. `HelpText` is a one-line display description (clamped to 160 characters).
  - **Slash only:** when the player types `/word rest of line`, Mattekar invokes only that
    command's `Handler` with `FAcUiChatCommandInvocation` (`Word`, `Arguments`, `RawLine`), and
    the line is **not** sent to the server. `/help <word>` (for a registered mod word that is
    not a built-in help topic) shows the mod's help line locally.
  - **`@` always bypasses mods:** a line starting with `@` (`@word ...`, `@help ...`) never
    dispatches to any mod and always continues to plugins and the server. This guarantees the
    player always has a way round any clash with a loaded Decal/RynthCore plugin or a custom
    server's own command.
  - **Order with built-in commands, Decal and RynthCore:** typed chat lines are checked in order:
    (1) Mattekar's local chat commands (`/feedback`, `/bug`, `/rui`, `/clear`, `/title`,
    `/lockui`), (2) Original View layout commands (`@saveui`, `@loadui`, ...), (3) registered
    mod slash commands (leading `/` only), and (4) `SendChatWithRecipient` (Decal plugins,
    RynthCore plugins, native/retail client, server). Because mod slash commands run before
    Decal and RynthCore offers, a mod's `/word` behaves identically whether or not Decal or
    RynthCore plugins are loaded (authors should still avoid well-known plugin prefixes such as
    `vt`, `ub`, `mt`, `ib`). Lines sent by a mod via `UAcUiModel::SendChat` bypass typed entry
    dispatch and never trigger mod commands, preventing mod-to-mod loops.
  - **Clash policy (refusal, never silence):** registration returns `false`, sets
    `EAcUiChatCommandStatus`, and logs a `LogAcUi` warning when:
    - not in the world (`NotInWorld`), invalid `Owner` (`InvalidOwner`), unbound `Handler`
      (`InvalidHandler`), or malformed word (`InvalidWord`);
    - `Word` is a built-in Mattekar local command, retail/native client command, or stock ACE
      server command (`ReservedCommand`);
    - another live mod already owns `Word` (`AlreadyRegistered`, first come, first served).
      Re-registering the same word by the same live `Owner` updates its `HelpText` and `Handler`
      in place (`Registered`).
  - **Automatic cleanup:** `UnregisterCommand(Owner, Word)` (owner-checked so another mod cannot
    unregister your command) and `UnregisterAllCommands(Owner)` remove commands explicitly.
    `UAcHudPanel::NativeDestruct` also unregisters all commands for that panel immediately when
    the panel is removed, hidden via `ac.UiMods 0`, or destroyed; leaving the world clears all
    commands and fires `OnCommandsChanged`. Once gone, typing `/word` falls through to the server
    and reports as an unknown command in the usual way.
  - **Where typed commands work:** Remastered Chat, Original View's native-hosted main Chat, and
    Original View's four floating chat windows all route through `SubmitChatEntry` and support
    mod commands. Exception: on the retail backend (`ac.NativeBackend 0`) in Original View, raw
    keyboard input goes directly to `acclient.exe`'s own chat box and bypasses Mattekar's chat
    entry.
  - `GetRegisteredCommands(OutCommands)` returns `false` while out of the world, and `true` with
    the sorted list of `FAcUiChatCommandInfo` (`Word`, `HelpText`, `ModName`) while in the world.
- **Mod-attributed local chat lines:**
  - `WriteLocalLine(Owner, Text, Tone)` (`EAcUiChatLineTone`: `Normal`, `Positive`, `Warning`,
    `Error`) shows a local-only line in Remastered Chat and Original View's main chat window. It
    never reaches the server or other players, parses no links, sets no speaker, and does not
    fire `OnChatMessage` or `OnSystemMessage`.
  - **Visual distinction:** Mattekar authoritatively prefixes every line with `[Mod: <ModName>] `
    derived from `Owner` (plugin name, panel id, or class name -- never caller-supplied) and
    draws it in the theme's semantic tone token (`color.info`, `color.positive`, `color.warning`,
    `color.negative`), so a mod cannot pass off a line as a tell, player speech, or server text.
  - **Display-text limits and anti-flood:** line breaks and control characters are flattened to
    spaces so a mod cannot forge a second unprefixed line; lines longer than 300 characters are
    shortened to 300 characters ending in `...`; empty text returns `false`. Rate-limited per mod
    (burst of 50 lines, refilling at 2 lines/second) and across all mods (burst of 100 lines,
    matching Chat's 100-line view, refilling at 5 lines/second). When throttled, `WriteLocalLine`
    returns `false` and prints one warning notice in chat saying output is paused briefly.
- **Recent system messages and refusal flag:**
  - `GetRecentSystemMessages(OutMessages)` returns `false` while not in the world (not loaded),
    and `true` with up to the 100 most recent `FAcUiSystemMessage` entries in arrival order
    (oldest first, cleared on logoff). Display text only.
  - `FAcUiSystemMessage::bRefusal` is Blueprint-readable as of v19 on both `OnSystemMessage` and
    `GetRecentSystemMessages` (true on native-backend refusals of the player's own actions).

## Background object appraisal (v20)

`UAcUiModel::GetAppraisals()` (`UiModelVersion` 20, #10582) returns `UAcUiAppraisals`
([AcUiAppraisals.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiAppraisals.h), types in
[AcUiAppraisalTypes.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiAppraisalTypes.h)), under
**Mattekar > UI > Appraisal** in the Blueprint palette. It lets a mod appraise any object the
session knows -- an item in a pack or worn, a ground item, a corpse, a container, a vendor's
goods, a creature, or another player -- without changing the player's target, opening a window,
changing Target Details, or posting busy notices. Like `UAcUiModel`, its types are its own and
only grow.

- **Unknown is never zero.** Every optional group and field in `FAcUiAppraisalResult` carries an
  explicit `b*Known` flag (`bNameKnown`, `bItemTypeKnown`, `Item.bValueKnown`, `Item.bBurdenKnown`,
  `Item.bWorkmanshipKnown`, `Item.bMaterialKnown`, `Item.bTinkersKnown`, `Item.bUsesKnown`,
  `Item.bEquipmentSetKnown`, `Item.bRatingsKnown`, `Item.bImbuesKnown`, `Item.bItemLevelKnown`,
  `Item.bRareKnown`, `Item.bPropertiesKnown`, `Item.bBondedKnown`, `Item.bAttunedKnown`,
  `Item.bSalvagedCountKnown`, `Item.bEquipLocationsKnown`, `Item.bSlayerKnown`,
  `Item.bInscriptionKnown`, `Item.bDescriptionKnown`, `Weapon.bKnown`, `Weapon.bWeaponTypeKnown`,
  `Weapon.bDefenseKnown`, `Weapon.bMissileDefenseKnown`, `Weapon.bMagicDefenseKnown`,
  `Weapon.bManaConversionKnown`, `Weapon.bElementalDamageKnown`, `Weapon.bElementalDamageBonusKnown`,
  `Weapon.bCasterDamageTypeKnown`, `Weapon.bMaxRangeKnown`, `Weapon.bAmmoTypeKnown`,
  `Armor.bArmorLevelKnown`, `Armor.bProtectionsKnown`, `Magic.bSpellsKnown`,
  `Magic.bManaKnown`, `Magic.bMaxManaKnown`, `Magic.bSpellcraftKnown`, `Magic.bManaRateKnown`,
  `Magic.bManaCostKnown`, `Requirements.bKnown`, `Creature.bKnown`, `Creature.bLevelKnown`,
  `Creature.bAttributesKnown`, `bRawPropertiesKnown`). An empty `Magic.Spells` array with
  `bSpellsKnown` true means the item genuinely has no spells; with `bSpellsKnown` false the
  spells were not read or the appraisal failed.
- **Request lifecycle and pacing:**
  - `Request(Iid, Owner)` queues a background appraisal for `Iid` (in Blueprint `Owner` defaults
    to `Self`) and answers `true` if queued or joined onto an already-pending request, or `false`
    out of the world, during a portal transition, for an invalid id, or when the shared queue is
    full (`MaxQueueSize` = 64). All mods share one FIFO queue; duplicate requests for the same
    `Iid` join one server request and broadcast `OnAppraisalFinished` once.
  - Requests are paced at most one in flight and at least 0.25 s apart on ACE / modern GDLE, and
    routed through the native appraisal pacer at `Plugin` priority on Classic GDL (where the server
    drops `IdentifyObject` packets sent closer than 0.5 s apart).
  - **Player examine always goes first.** When the player examines anything, background mod
    requests yield until the player's examine answers (or a 2.5 s safety window expires).
  - `Cancel(Iid, Owner)` and `CancelAll(Owner)` drop `Owner`'s interest in pending requests (a
    joined request stays queued while another owner still wants it). `UAcHudPanel::NativeDestruct`
    cancels a panel's requests and unbinds its `OnAppraisalFinished` handler automatically.
  - **Clear end for every request:** `OnAppraisalFinished(Result)` fires with
    `EAcUiAppraisalStatus::Succeeded`, `Failed` (server answered but the character failed to assess
    the object; fields the server still sent such as creature `Level` keep their `b*Known` flags),
    `TimedOut` (no answer within 5 s after send), or `Gone` (the object is no longer known to the
    session, or the character portaled or left the world).
  - `GetCached(Iid, OutResult)` returns the last `Succeeded` or `Failed` result from the bounded
    session cache (up to 256 objects, cleared on leaving the world or character change; `TimedOut`
    and `Gone` are not cached). `IsPending(Iid)` and `GetQueueCount()` inspect queue state.
- **Structured groups on `FAcUiAppraisalResult`:**
  - `Item` (`FAcUiAppraisalItem`): value, burden, workmanship, material id/name, tinker count,
    uses (`bUnlimitedUses`, `UsesRemaining`), equipment set id/name, ratings (`Damage`,
    `DamageResist`, `Crit`, `CritResist`, `CritDamage`, `CritDamageResist`, `HealBoost`,
    `NetherResist`, `LifeResist`, `Vitality`, `PkDamage`, `PkDamageResist`, `Overpower`,
    `OverpowerReduction`), imbues, item level / max level, rare id, flags (`bCannotBeSold`,
    `bRetained`, `bDyeable`, `bIvoryable`, `bUnenchantable`), bonded/attuned, salvaged count,
    equip locations, slayer, inscription/scribe, description.
  - `Weapon` (`FAcUiAppraisalWeapon`): damage type, weapon skill/type, damage, speed, variance,
    damage/offense/defense/missile-defense/magic-defense/mana-conversion/elemental-damage
    modifiers, elemental damage bonus, caster damage type, max range, ammo type.
  - `Armor` (`FAcUiAppraisalArmor`): armor level and the eight damage-type protection modifiers
    (slash, pierce, bludgeon, cold, fire, acid, electric, nether).
  - `Magic` (`FAcUiAppraisalMagic`): `Spells` (`SpellId` with active-enchantment bit stripped,
    `Name`, `bEnchantment`), current/max mana, spellcraft, mana rate, mana cost.
  - `Requirements` (`FAcUiAppraisalRequirements`): wield requirements (`Wield`, slots 1 to 4 with
    `Kind`, `RawKind`, `StatId`, `Difficulty`, `Name`), arcane lore, activation skill, min/max/use
    level, use skill, specialized skill, allegiance rank, heritage.
  - `Creature` (`FAcUiAppraisalCreature`): `bCharacter`, `Level`, `Health`/`HealthMax`,
    `Stamina`/`StaminaMax`, `Mana`/`ManaMax`, primary attributes (`Strength`, `Endurance`,
    `Coordination`, `Quickness`, `Focus`, `SelfAttribute` -- named `SelfAttribute` because
    Blueprint reserves the pin name `Self`), and retail's display-only `Examine` lines.
- **Raw property lookup by property id:** on the native client (`bRawPropertiesKnown` true),
  `UAcUiAppraisals::FindIntProperty`, `FindInt64Property`, `FindFloatProperty`,
  `FindStringProperty`, and `FindBoolProperty` look up any raw server property by its numeric AC
  property id (returning `true` when the server sent that property -- even if its value is 0,
  false, or empty -- and `false` when absent or when raw properties are unavailable, such as on
  the retail backend). This lets loot tools and custom-server mods read any property without
  waiting for a new named field.

## World containers and taking items (v21)

`UAcUiModel::GetInventory()` (`UiModelVersion` 21, #10610) returns `UAcUiInventory`
([AcUiInventory.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiInventory.h), types in
[AcUiInventoryTypes.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiInventoryTypes.h)), under
**Mattekar > UI > Containers** and **Mattekar > UI > Inventory** in the Blueprint palette. It lets
a mod open and close corpses, chests, housing storage, and other world containers without changing
the player's target, read their contents (including sub-packs and items inside sub-packs), watch
container lifecycle events, and take full or partial stacks into the backpack or a named pack.
Like `UAcUiModel`, its types are its own and only grow.

- **Reading the open container (`BlueprintPure = false`, returning `false` while not loaded):**
  - `IsLoaded()` (`BlueprintPure`): true while in the world with a loaded inventory session (false
    out of world or during portal transitions).
  - `GetOpenContainer(OutContainer)` -> `FAcUiOpenContainer` (`Iid`, `Wcid`, `Name`, `ItemType`,
    `bLoading`, `bHouseStorage`, `bHouseHook`, `ItemCapacity`, `ContainerCapacity` [-1 when
    unlimited], `DirectCount`, `TotalCount`). Returns `false` when not loaded or no world container
    is opening or open.
  - `GetContainerContents(OutItems)` -> `TArray<FAcUiContainerItem>` (`Iid`, `Wcid`, `Name`,
    `ItemType`, `ParentIid`, `bContainer`, `Ordinal`, `Depth`, `StackSize`, `MaxStackSize`, `Uses`,
    `MaxUses`, `ItemCapacity`, `ContainerCapacity`). Returns `false` while not loaded, when no
    container is open, or while `bLoading` is true (including while late item descriptions are
    still arriving). Returns `true` with an empty list once an empty container has finished loading.
  - `FindContainerItem(ItemIid, OutItem)`: looks up one entry inside the loaded open container.
  - **No poll-lease expiry:** unlike `GetNearby`, open-container state is mirrored continuously
    from the active inventory session with no inactivity timeout; getters stay ready for as
    long as the container remains open whether or not a mod polls or binds events.
- **Container events:**
  - `OnContainerOpened(Container)`: fires when a world container starts opening or opens
    (`Container.bLoading` may still be true while contents arrive).
  - `OnContainerContentsChanged(Container)`: fires when a loading container finishes loading
    (`bLoading` flips to false) or when items/stacks inside it change.
  - `OnContainerClosed(Event)` -> `FAcUiContainerClosedEvent` (`ContainerIid`, `Reason`:
    `EAcUiContainerCloseReason::Closed`, `OutOfRange`, `Server`, `Replaced`, or `LeftWorld`).
- **Queued actions and exact-once completion:**
  - `OpenContainer(ContainerIid, OutRequestId, Owner)`: opens a world container without changing the
    player's target and waits until its contents finish loading (`bLoading == false`). On the retail
    backend (where object use always selects), returns `false`.
  - `CloseContainer(OutRequestId, Owner)`: closes the open world container.
  - `TakeItem(ItemIid, DestinationPackIid, Quantity, OutRequestId, Owner)`: takes an item from the
    open container into the backpack (`DestinationPackIid == 0`) or a named owned pack (`PlayerIid`
    for main pack, or a side pack's `Iid`). `Quantity == 0` takes the whole item or stack; a smaller
    positive value splits that part directly into the destination pack.
  - **Accepted means queued:** a `true` return from `OpenContainer`, `CloseContainer`, or `TakeItem`
    means only that the request was accepted into the shared queue (with `OutRequestId` set).
    `OnActionFinished(FAcUiItemActionResult)` **always follows, exactly once per accepted request**,
    including when the owning mod panel is collapsed or hidden (until the panel is destroyed).
  - **End statuses (`EAcUiItemActionStatus`):** `Done`, `Refused` (with `Reason` and `ServerError`
    carrying the AC `WeenieError` code when the server gave one, such as full pack or burden),
    `TimedOut`, `Gone` (item vanished, container closed, portal transition, or logoff), and
    `Interrupted` (the player acted first -- such as opening another container -- or the request was
    cancelled; a loot mod can retry `Interrupted` and give up on `Gone`).
- **Shared queue, pacing, and player-first priority:**
  - All mods share one bounded FIFO queue (`MaxQueueSize` = 64, inspectable via `GetQueueCount()`),
    paced at least `0.25 s` between consecutive sends (measured send-to-send, never added on top of
    the wait for the server's reply).
  - **The player always goes first.** While a player inventory operation or workflow (Loot All, Bulk
    Move, Compaction, Vendor, Target Mode) runs, the mod queue yields. Because only one world
    container can be open at a time, if the player opens another container while a mod waits, the
    player wins and the mod's waiting container requests finish with `Interrupted`.
  - `CancelRequest(RequestId, Owner)` and `CancelAll(Owner)` cancel pending requests owned by
    `Owner` (firing `Interrupted`). `UAcHudPanel::NativeDestruct` unbinds all delegates and cancels
    that panel's pending requests automatically.

## Inventory item actions and protected-item gate (v22)

`UAcUiModel::GetInventory()` (`UiModelVersion` 22, #10610) adds owned-item actions on the same
`UAcUiInventory` facade and shared FIFO queue (under **Mattekar > UI > Inventory** in the Blueprint
palette). Every action returns `true` only to confirm it was queued, and `OnActionFinished` always
follows exactly once (`Done`, `Refused`, `TimedOut`, `Gone`, or `Interrupted`), including while the
panel is hidden.

- **Organizing packs and stacks:**
  - `MoveItem(ItemIid, DestinationPackIid, SlotIndex, OutRequestId, Owner)`: moves an owned
    unequipped item (or moves a side pack within the main pack). `DestinationPackIid` 0 or
    `PlayerIid` targets the main pack; a side pack's `Iid` targets that pack. `SlotIndex < 0`
    uses the first free slot. Refuses full packs, wielded items, and moving a pack into another
    side pack.
  - `SplitStack(ItemIid, Quantity, DestinationPackIid, SlotIndex, OutRequestId, Owner)`: splits
    `Quantity` (`1..StackSize-1`) off an owned stack into `DestinationPackIid` (0 = same pack as
    `ItemIid`) at `SlotIndex` (`< 0` = first free slot).
  - `MergeStacks(SourceItemIid, TargetItemIid, Quantity, OutRequestId, Owner)`: merges `Quantity`
    (`0` = as many as fit) from `SourceItemIid` into `TargetItemIid` (same `Wcid`, stackable,
    unequipped, not offered in trade).
- **Using items without changing target:**
  - `UseItem(ItemIid, OutRequestId, Owner)`: uses an owned item (consumable, scroll, gem,
    wearable) without changing the player's target. Items whose use requires a target (kits,
    keys, salvage bags, dyes) finish `Refused` instead of arming interactive target mode; call
    `UseItemOnTarget` for those.
  - `UseItemOnTarget(SourceItemIid, TargetIid, OutRequestId, Owner)`: uses owned `SourceItemIid`
    on `TargetIid` (an owned item, world object, corpse, creature, or self) without changing the
    player's target or arming target mode.
- **Dropping and giving items (protected-item gate):**
  - `DropItem(ItemIid, Quantity, OutRequestId, Owner)` (`Quantity == 0` = whole item/stack) drops
    an owned item to the ground.
  - `GiveItem(ItemIid, RecipientIid, Quantity, OutRequestId, Owner)` (`Quantity == 0` = whole
    item/stack) gives an owned item to another player or NPC without changing the player's target.
  - **Protected items (`CanActOnProtectedItems()`) and transfer confirmation:** items the player
    marked **Protected** are refused at enqueue (`false`) on `DropItem` and `GiveItem` by default
    (and re-checked at dispatch as `Refused` if protected while queued). Players who want mods to
    drop or give protected items can opt in via **Settings > Interface > Allow Mods to Act on
    Protected Items** (off by default); `CanActOnProtectedItems()` lets a mod inspect that setting
    before queueing. Transfers that require first-party confirmation for other policy reasons
    (equipped, rare, or high-value items) still finish `Refused`, even when that toggle is on.

## Logic, saved settings and hotkeys (v23)

`UiModelVersion` 23 (#10577) is what a mod needs to run without a panel, remember things and have
keys of its own. `ue/Mods/AcSampleUiMod/Logic/BP_AcSampleLogic` uses all three: a count kept for each
character, and a hotkey that adds one. All three work from a mod's logic and from its panels.

**Logic** (`UAcUiModLogic`, **Mattekar > UI > Logic**). Make a Blueprint class of `AcUiModLogic` and
list it in the mod's ini as `+LogicClasses=`. The game makes one object of it and runs it.

- Events, in order: `OnStarted`; `OnEnteredWorld` and `OnLeftWorld` for each character; `OnStopped`.
  All mods' logic has started before any gets `OnEnteredWorld`, and logic runs before the panels are made.
- `Lifetime` (class default): `InWorld` (the default) starts with a character and stops when they leave;
  `Session` stays across characters until the game closes. `ac.UiMods 0` stops both at once.
- `GetUiModel` and `IsInWorld` are on it. It has no tick: use a timer or the model's events. Timers and Delay
  work, and end with it.
- After `OnStopped` the game lets go of all it bound: events, commands, hotkeys, timers and queued requests. A
  widget it put on the screen itself is its own to remove, in `OnStopped`.
- `UAcUiModel::GetModLogic(LogicClass)` finds running logic, so a panel can reach its mod's own.

**Saved settings** (`UAcUiModel::GetModStorage()` -> `UAcUiModStorage`, **Mattekar > UI > Storage**).

- `SetText` / `SetNumber` / `SetBool`, `GetText` / `GetNumber` / `GetBool` (each with a `Default`),
  `HasValue`, `RemoveValue`, `GetNames`. Each mod has its own, found from `Owner` (Self).
- `Scope`: `Character` (the default: this character on this server and account) or `AllCharacters`.
  Character settings need a character in the world (`IsCharacterReady`); they still work in `OnLeftWorld`.
- A getter never fails: a missing name, or a value of another kind, gives the default. The getters are pure nodes,
  so Blueprint reads them again for each node that uses them: after a `Set`, the same wire gives the new value.
- A setter answers false when the value was not kept: over 256 names, 64 characters in a name, 4096 in a text or
  256 KB in all, a number that is not finite, or no character.
- The file is written about two seconds after a change (at most every five), when the character leaves and when the
  game closes: `Saved/Mattekar/ModData/<Mod>/shared.json` and `Characters/<account>-<character>.json`. A
  damaged file is set aside as `.bad` and the mod starts with no settings; a file from a later
  version is left alone and nothing is saved over it. Files stay when the mod is removed. They are plain
  text: never keep a password there.

**Hotkeys** (`UAcUiModel::GetModHotkeys()` -> `UAcUiModHotkeys`, **Mattekar > UI > Hotkeys**).

- Declare each in the mod's ini: `+Hotkeys=(Id="Toggle",Name="Start or Stop",Key="Ctrl+Shift+J")`. `Id` is
  letters, digits and `_`, up to 32, and is what the player's key is saved under: never rename one. `Name` is the
  row's words. `Key` is an Unreal key name, with `Ctrl+`, `Shift+` and `Alt+` before it, and may be left out. At most 16
  hotkeys and 16 logic classes a mod.
- Each is a row under **Mods** in Settings > Controls, where the player changes or clears it. `Key` is
  only a suggestion: when the game has it as a default or the player has it bound, the hotkey starts with no key,
  so show `GetHotkeyText` instead of writing the key into your mod.
- `BindHotkey(Owner, Hotkey, Handler)` calls `Handler(Hotkey, bPressed)` when the key goes down and again when it
  is up, or when the game takes it back (a window opens, the character leaves). It answers false for an `Id` the ini does not
  declare. `UnbindHotkey` ends it; so does the end of the panel or logic that bound it.
  Binding the same hotkey again replaces the handler and starts over: a key held then sends it nothing until its next press.
- Hotkeys work in the world as the game's own do: not while the player types, and not in Original View. With the
  mod removed or `ac.UiMods 0` its keys are free, and the player's choices come back with it.

## Theme colours

Mods read the UI theme so their panels match the first-party ones, including the
player's High Contrast setting. This is a second versioned surface beside `UAcUiModel`
(the theme is not UI-model state, so `UiModelVersion` does not change with it).

- **API:** `UAcUiThemeLibrary`
  ([AcUiThemeLibrary.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiThemeLibrary.h)),
  under **Mattekar > Theme** in the Blueprint palette (`Category = "Mattekar|Theme"`):
  - `GetThemeColor(Token, Fallback)` (pure): the token's colour, as a linear
    `FLinearColor` ready for a UMG tint, in the variant High Contrast selects. An unknown
    token returns `Fallback` and logs once.
  - `GetThemeFont(Role, Surface, Size)` (pure): the font a first-party text role uses on a
    surface (`Shell`, `Settings`, `Hud`), from the theme's faces at the player's Text Scale;
    `Size` 0 is the role's own size there. Roles: `Title`, `Brand`, `Heading`, `Identity`,
    `Body`, `Lore`, `Caption`, `Button`, `Badge`, `WindowTitle`, `Tab`. An unknown name logs
    once and uses `Body` or `Hud`. Read it again when the panel is rebuilt.
  - `GetThemeSchemaVersion()` (pure): the schema version (`AcUiTheme.h`
    `SchemaVersion`). Gate on it before using a token added after version 1 (marked (2)
    to (15) below).
- **What is contract:** the token names, what each token is for, and the schema version.
  A token's meaning is the comment on its field in
  [AcUiTheme.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiTheme.h); those comments
  are normative. Token values are not contract: they are the look, and they change (the
  shipped look is the Ink Codex: dark ink panels, vellum text, horn gold for selected and
  active state). Read the colour, never hard-code it.
- **Meanings are roles.** Where a more specific token exists for a use, it takes that use
  and the general token covers the rest; a later version may add a more specific token
  that narrows a general one, which is not a repurposing. Uses named after "today:" in
  the comments are examples of first-party screens, not contract.
- **Additive only:** tokens are added, never renamed, removed, or repurposed; a new token
  bumps the schema version.
- **Legibility:** the shipped values keep every text colour at 4.5:1 or more, and every
  indicator (the selection edge, button outlines, a text field's edge) at 3:1 or more, against
  the panel drawn over white (a window over snow in daylight), in both variants, and a text
  field's placeholder at 4.5:1 on `control.fieldFill`; on a vellum page, `document.ink`,
  `document.inkMuted` and `document.link` hold 4.5:1 on `document.ground` and
  `document.rule` 3:1; `color.selectionEdge` and `color.negative` stand 3:1 on `slot.keyline`
  and `color.text` 4.5:1, and `slot.emptyEdge` 3:1 against the panel and `color.panelInset`; every
  `chat.*` colour holds 4.5:1 on the chat log's ground (`color.panelInset` at 0.92) and 3:1 on
  `color.textHighlight`, which stands 1.4:1 against that ground, and every
  `damage.*` colour 4.5:1 on a floating number's outline (black at 0.85), and `color.portal` and
  `color.lifestone` 3:1 against the panel; in
  high contrast the
  `selection` plate stands 2:1 against `panel` and `panelInset` (its edge carries the
  3:1) and `accentPlate`, which has no edge, 3:1. Red never marks a close control. Text
  a mod draws on `color.panel` in a text colour meets the same bar.
- **Tokens** are `<group>.<field>`, the same names the file uses; (2), (3), (4), (5), (6), (7), (8), (9),
  (10), (11) and (12) mark tokens added in those schema versions (the Ink Codex and faces, the text field, the
  vellum pages, the item slot, the chat colours, the damage types, a page's selection, a log's selected
  text, portal violet, lifestone blue, the window accents); the rest are
  version 1:
  - `color.`: `backdrop`, `scrim`, `panel`, `panelInset`, `panelRaised`, `panelDanger`,
    `panelPositive`, `accent`, `accentStrong`, `accentPlate`, `text`, `textMuted`, `lore`,
    `warning`, `positive`, `negative`, `info`, `selection`, `selectionEdge` (2), `textHighlight` (9: the
    plate behind text selected to copy on a dark log, Chat's selection; a cool blue), `portal` (10: the
    violet a portal glows in, for a portal drawn as a glyph), `lifestone` (11: the blue a lifestone's crystal glows
    in, for a lifestone drawn as a glyph). The two
    plates differ by use: `accentPlate` marks emphasis (the active tab of a small tab
    strip, a featured action); `selection` marks the selected item (a selected row or the
    active tab of a list-and-detail view, a value track's fill) and a control that opens
    or confirms a choice (inventory settings, transfer confirm), and is outlined 2 px in
    `selectionEdge`, which carries the selected state's contrast; an idle row's 1 px
    hairline is muted text, never that gold. Every text colour a row draws (muted,
    accent, and status text) stays at 4.5:1 on `selection`, hovered too: in the normal
    variant it is a deep plate, darker than an idle row; in high contrast it is a
    mid-dark amber about 2:1 above the panel, low enough that the status colours stay
    saturated (debuffs read red, warnings orange) and still hold 4.5:1 on it.
    The two plates are never one colour.
  - `meter.`: `health`, `stamina`, `mana`, `powerTrack` (2; the attack-power track's fill),
    `xp` (15; the experience bar's fill)
  - `button.`: `fill`, `primaryFill`, `compactFill`, `destructiveFill`,
    `destructiveEdge`, `tabFill`, `tabSelectedFill`, `disabledFill`, `focusTint`,
    `rowFill`, `rowSelectedFill`, `rowUnavailableFill`, `edge` (2; an ordinary action's
    hairline outline). `tabSelectedFill`, `rowFill`, `rowSelectedFill` and
    `rowUnavailableFill` stay in the schema (additive only) but are no longer drawn: the
    pre-world's page tabs and roster rows paint the kit's selectable plate from the `color`
    group; `tabFill` still paints a segmented strip's track.
  - `control.`: `trackFill`, `trackDisabledFill`, `checkFill`, `checkHoverFill`,
    `fieldFill`, `markEdge`, `placeholder` (3; the prompt an empty text field shows, quieter
    than typed text), `fieldEdge` (3; a text field's 1 px edge at rest; a focused field's edge
    is `color.accent`)
  - `document.` (4): what a vellum page (`UAcUiPage`) and everything on it is painted with;
    the page is the one light surface in a dark interface (journal pages, contract text).
    `ground` (the page, opaque, and the well of a field on it), `ink` (text on the page and
    typed text), `inkMuted` (captions, units, placeholders), `rule` (the page's edge, rules
    between its parts, a field's edge at rest), `link` (the page's one accent: a link, the
    edge of the field that holds the keyboard, a page's warning), `selection` (8; the place on a
    page the player has picked something up from, washed toward it under the thing held so it reads
    in the margin left round it: the Chess board's held piece). Never draw the HUD's text
    colours on a page, or these on the panel.
  - `slot.` (5): an item slot's states (`UAcUiItemSlot`), drawn inside its tile over the item's
    art. `keyline` (the dark line that keeps a mark legible on any art: inside a selected or
    dropped-on slot's ring, round its count, a check mark's tick and rim, the marks' discs, a
    fullness bar's edge), `hoverWash` (over a filled slot's art under the pointer), `acceptWash`
    (over a slot a drag would land on or go into), `rejectScrim` (over a slot a drag cannot land
    on), `emptyEdge` (an empty slot's 1 px edge round its `color.panelInset` well).
  - `chat.` (6): the colour of each kind of chat line on the chat log's ground, retail's chat
    colours by default: `speech`, `tell` (received, sent and admin tells), `system` (the game's
    own lines without a more specific token, and Mattekar's notification lines), `advancement`,
    `systemEvent` and `refusal` (the system lines retail colours apart), `magic`,
    `combatOutgoing`, `combatIncoming`, `emote`, `spellcasting`, `fellowship`, `allegiance`,
    `general`, `trade`, `lfg`, `roleplay`, `society`, `channel` (the other channels),
    `appraisal`, `help` (command errors and help).
  - `damage.` (7): the colour of a floating combat number you deal, by its damage type:
    `slashing`, `piercing`, `bludgeoning`, `fire`, `cold`, `acid`, `lightning` (retail's electric),
    `nether`, and `unknown` (no type, a mixed one, or a spell hit whose type is not published yet:
    plain text's colour). A crit keeps `color.accentStrong`.
  - `face.` (2): `display`, `prose`, `functional` (a face id: `roboto`, the engine's font;
    `firaSans`, the default functional face; `imFellEnglishSc`; `ebGaramond`; each slot
    takes only some, below), and `robotoSizeScale`, `firaSansSizeScale` (0.5 to 2: the
    size multiplier while that face is the functional one and draws; a functional face
    whose file is missing draws Roboto at `robotoSizeScale`). The display face sets window
    titles, tabs, the wordmark, and shell titles and headings, only at an effective size
    (size x Text Scale) of 12 or more, below which the functional face is used; the prose
    face sets lore and character names; the functional face sets everything read
    mid-play. Read them through `GetThemeFont`, not `GetThemeColor`.
  - `window.` (12): each first-party window's own accent, for its title's rule, title and header icon
    (Classic keeps its gold title and has no icon): `inventory` (with the loot, Salvage and trade windows docked beside it),
    `character`, `magic`, `social`, `vendor`, `journal`, `map`. The shipped theme gives each its own; Classic
    sets every one to its gold. At least 4.5:1 against the panel, as a title is set in it.
  - `loot.` (13): an item's best cantrip tier, for Interface > Experimental's Color Items by Cantrip (the item
    slot's `SetLootTier` glow, and the item tooltip's name): `minor` (green), `moderate` (teal), `major` (blue),
    `epic` (purple), `legendary` (orange). At least 4.5:1 against the panel, as a tooltip's name is set in it.
  - `text.` (14): optional per-role typography overrides for HUD and Settings (`title`, `heading`, `body`,
    `caption`, `button`, `badge`, `windowTitle`, `tab`), each an object `{size, weight, letterSpacing, shadow}`
    where unset fields (`0`, empty, `-1`, `false`) keep Mattekar's built-in role metric. Read through
    `GetThemeFont`, not `GetThemeColor`. Shell keeps its own scale.
  - `size.` (14): optional control and spacing metrics in layout units (`buttonHeight`, `buttonMinWidth`,
    `buttonPaddingX`, `buttonGap`, `buttonLowHeight`, `buttonTextGap`, `titleBarHeight`, `tabHeight`,
    `inputHeight`, `inputLowHeight`, `dropdownHeight`, `dropdownRowHeight`, `menuRowHeight`,
    `questionPaddingX`, `questionPaddingY`); `0` keeps Mattekar's built-in metric.
  - `radar.` (15): client-drawn vector compass tokens for themes that draw a vector compass (gvbz's ACUI):
    `discFill`, `ringHighlight`, `ring`, `ringShadow`, `ringEdge`, `graduation` (3:1 on `ring` and `ringHighlight`),
    `cardinal` (4.5:1 on its dark outline), `plateFill` (`color.text` 4.5:1 and `control.fieldEdge` 3:1 on it),
    `playerArrow` (3:1 on `playerArrowEdge` and `discFill`), and `playerArrowEdge`.
  - `hoverCard.` (16): rules, plates, outlines and mana track for the structured hover-card tooltip layout
    (`headRule`, `sectionRule`, `cellFill`, `cellEdge`, `tagFill`, `tagEdge`, `manaTrack`, `iconEdge`), and (17)
    `hotBand`, the translucent band under the spell row or Enchantments line a Shift-held card's pointer rests on.
  - `hoverCardLayout.` (16): optional enable flag (`enabled`, default `false`) and card geometry/type sizes
    (`width`, `sideMargin`, `verticalPadding`, `headGap`, `ruleGap`, `ruleFadeWidth`, `rowHeight`,
    `largeRowHeight`, `iconSize`, `smallIconSize`, `figureCellHeight`, `figureCellGap`,
    `protectionColumnGap`, `ratingCellHeight`, `cellGap`, `tagGap`, `tagPaddingX`, `tagPaddingY`,
    `manaBarHeight`, `columnGap`, `titleSize`, `subtitleSize`, `bodySize`, `sectionTitleSize`,
    `largeValueSize`, `ratingValueSize`, `ratingLabelSize`, `tagSize`, `smallNoteSize`,
    `textShadowAlpha`; (17) `sideGap`, the gap between a held card and its side window, and `sideSpellRise`, how
    far a side spell card's top sits above the hovered row). Enabling it switches item and spell tooltips to the
    structured hover card using the active theme's tokens, and lets Shift hold an item's card: a spell row or the
    Enchantments line under the pointer then opens that spell's card or the Enchantments window beside it.
- **Theme changes:** the engine subsystem `UAcUiThemeEvents`
  ([AcUiThemeEvents.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiThemeEvents.h);
  Blueprint: **Get Engine Subsystem**, then bind `OnThemeChanged`) fires after every
  repaint: a theme applied or reloaded (an overlay, a `theme.json` edit, the player's interface theme,
  `ac.Ui.PanelOpacity`), and a High Contrast or Text Scale change. A panel that painted
  from `GetThemeColor` or `GetThemeFont` at construction re-reads them there.
  `GetChangeCount()` counts the changes, for a panel that polls instead. A listener that
  changes the theme itself (a reload) is not called back into: that change folds into one
  more broadcast, and no more. C++ listeners use `OnThemeChangedNative()`.
- **Theme files vs overlays:** `text.`, `size.` and `hoverCardLayout.` are optional theme-file groups
  (used by `theme.acui.json`; older files and `theme.classic.json` omit them and keep built-in metrics
  unchanged). `UAcUiThemeOverlay` assets currently override `Colors` and `Faces`.

**The file** is `ue/Content/Mattekar/UI/Theme/theme.json` (a plain data file, not a
uasset, staged into the game's pak with `codex_palette.json`, the generated brand
palette, by `DirectoriesToAlwaysStageAsUFS` in
`DefaultGame.ini`). It is the shipped look, not a mod drop-in:

```json
{"schema": "mattekar.ui.theme", "version": 5,
 "color": {"panel": {"normal": "hoof@0.92", "highContrast": "#0d0a07@0.98"}},
 "button": {"fill": "#3a2d20"}}
```

- Groups and fields are nested objects keyed by lowerCamel names, never dotted keys. A
  colour field is `{"normal": ref, "highContrast": ref}` (either may be left out) or one
  `ref` for both variants. A `face` field is a plain string (a face id) or number (a size
  scale), with no contrast variant: `"face": {"functional": "roboto"}`. Each slot takes
  only some faces, so a runtime name is never set in small caps: `display` takes any face,
  `prose` takes `ebGaramond`, `roboto` or `firaSans`, and `functional` takes `roboto` or
  `firaSans`. A face outside its slot's set, an id the build does not ship (unknown, or
  retired by a later build), or an out-of-range scale is rejected for that field alone,
  like a bad colour; so a size-scale field for a face a build no longer ships is harmless.
- A reference is `#rrggbb`, `#rrggbbaa`, a palette name from `codex_palette.json` (its
  `colors` and `tints`, such as `horn` or `fur_shade`), or any of those followed by
  `@<alpha>` (a decimal from 0 to 1 that replaces the alpha). Hex and palette colours are
  sRGB; the theme converts them to linear once.
- A missing field or variant keeps its built-in value (the C++ defaults in
  [AcUiTheme.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiTheme.h)). A malformed
  reference or unknown palette name is rejected for that field alone, which keeps its
  built-in value, with a `Theme: <file> <token> (<variant>) '<value>' rejected` warning.
  An unknown key is ignored with a warning. A file that is not JSON, has the wrong
  `schema`, or has no `version` of 1 or more is ignored whole.
- A file with a higher `version` than the build reads loads the keys the build knows; the
  keys it does not know are expected there, so they are logged without a warning. A file with
  a lower `version` (1 or 2) loads the same way: the tokens it predates keep their built-in
  values.
- **The player's interface theme** (Settings > Interface > Choose Theme: Mattekar or Classic) is a
  second file merged over `theme.json`, in the same grammar: `theme.classic.json` beside it (Mattekar has none).
  It sets only the tokens that theme changes. Every theme shows attribute, vital and skill icons: the Remastered
  ones while Interface Art is Remastered, else retail's with their black ground cleared. Mattekar sets a window's
  title and header icon in its `window.*` colour, a buff's or drain's detail in its tone, and each vital's name in
  its meter's colour; Classic keeps them plain. Classic also draws window frames over a textured ground, retail's vital meters, a document
  page (`UAcUiPage`) on parchment, and skins the kit's controls in
  retail's style (bar buttons, red for a destructive one, with a soft light of the enamel's own hue added over the middle and a gold label under the pointer; a window's title-bar controls, its close and glyph header actions, as square bar buttons centred in the title box; tabs; a segmented strip's choices as bar buttons, the chosen one held down; the 16-unit vertical scroll bar, its
  width from `AcUiKitStyle::ScrollBarThickness`; check boxes; a list's selected row; a close control with no plate,
  its glyph gold under the pointer). The radar takes retail's shape: a bezel ring over a dark disc with the view's
  wedge, the compass letters on plaques riding the ring, no grid, a green plus for the player, contacts at retail's
  size, a selection square without its corners, and the coordinates written as retail's (`42.1N,33.6E`) on a plate.
  The frames, grounds, radar and control pieces are Mattekar's own art in retail's
  style (`/Game/Mattekar/UI/ClassicKit`, from `ue/SourceArt/Mattekar/UI/ClassicKit`; `py -m
  tools.interface_art.classic_kit` checks it). The vital meters, and any piece with no authored texture, are read
  at run time from the player's own game files and kept in memory only; nothing from them is written to disk or
  ships. `ac.Ui.ClassicArt 0` shows retail's art throughout, to compare. A theme's textured art is its *skin*
  (#8689): the theme file's top-level `"skin"` names `Content/Mattekar/UI/Theme/skin.<name>.json`, which lists each
  piece by family and state with its draw (nine-slice, whole, tile), size, margins and glow padding; code asks
  `AcUiSkin::Find(family, state)` and draws with `AcUiSkin::Draw`, which lets the glow overhang the box without moving
  layout. Classic's pieces are in `skin.classic.json`; `skin.acui.json` and `/Game/Mattekar/UI/AcuiKit` are generated
  from gvbz's ACUI by `py -m tools.interface_art.acui_kit build --upstream <clone> --overlay <art>`
  (all five of its sets: 160 is the layout, and `AcUiSkin::Draw` takes each piece from the least dense set at or above
  the scale it lands at -- UI scale times DPI, more for a whole picture stretched past its box -- so a UI or Text Scale
  change sharpens without moving anything); the overlay adds Mattekar-authored controls (stepper, toast, Edit HUD
  handles, colour wheel ring), drawn at every set too.
  `ac.Ui.Skin acui|classic|none` forces a skin under any theme. A text field, a
  slider and a horizontal scroll bar keep the kit's drawing. A mod reads the theme in effect only through its tokens. `ac.Ui.Style 0|2` forces one for a
  capture (negative, the default: the player's). Themes are available on every channel in Settings > Interface >
  Choose Theme. Character select offers the picker once after the other first-run prompts; players using Mattekar
  also receive a one-time hint in the world. Saved choices are respected on every channel.
- `ac.Ui theme reload` re-reads both files and repaints every registered widget without a
  restart (fonts included, so the functional face can be switched live); `ac.Ui theme
  dump` (or `ac_ui` `action=theme op=dump`) prints every colour token's reference and
  resolved sRGB value, the `face` group under `faces`, and the `text` and `size` groups.

### Theme overlays

A mod reskins every surface, with no layout work, by shipping a **theme overlay**: a
`UAcUiThemeOverlay` data asset
([AcUiThemeOverlay.h](../ue/Plugins/AcBridge/Source/AcBridge/Public/AcUiThemeOverlay.h);
in the editor, **Miscellaneous > Data Asset**, then **Mattekar UI Theme Overlay**). A
loose JSON file is not an overlay: a content-only mod cannot stage one.

- **What it holds:**
  - `SchemaVersion`: the theme schema it was written for.
  - `Colors`: a colour token (`color.accent`, `button.fill`: the `<group>.<field>`
    names above) to `{Normal, HighContrast}` references in the theme file's grammar.
    **An empty variant sets nothing**, so the value beneath it stays.
  - `Faces`: a face field (`face.display`, `face.firaSansSizeScale`) to a face id, or a
    size scale written as a number. The same slot rules apply as in the file, so an
    overlay can only choose faces the build ships; it cannot bring a typeface.
- **Registering it:** the mod declares it under `+ThemeOverlays=` in its own
  `Config/Default<Name>.ini` (section A step 4). For development, the explicit list in
  config still works (the shipped list is empty):

  ```
  [/Script/AcBridge.AcUiThemeSettings]
  +ThemeOverlays=/MyUiMod/UI/DA_MyTheme.DA_MyTheme
  ```

  In the editor that list is **Project Settings > Mattekar UI Theme**, but a change there
  saves to `DefaultGame.ini`, the shipped config: do not commit an entry.
- **Merge order:** per token and variant, the built-in defaults, then `theme.json`, then
  the player's interface theme file (above), then each installed mod's declared overlays (mods by name), then the explicit list (the last
  wins; a path named twice merges once, at its first place), then `ac.Ui.PanelOpacity`
  (which still sets the panel's alpha).
- **Mistakes cost one value:**
  - A value an overlay gets wrong (a malformed reference, an unknown palette name, a face
    outside its slot) is rejected for that token and variant alone. It keeps the value
    beneath it, and is reported as `<token> (<variant>) [<overlay path>]`.
  - An unknown token is ignored. That is a warning, or only a note when the overlay's
    `SchemaVersion` is newer than the build's (a token the build predates).
  - An overlay with a `SchemaVersion` below 1 is left out whole.
  - A listed path that does not load as an overlay is left out and reported as
    `<path>: <why>`.
- **Legibility is a warning, not a rejection.** An overlay that pushes a shipped pair
  below its rule (text 4.5:1; edges, meters, check marks and high-contrast state plates
  3:1 or 2:1; measured as `Mattekar.UI.Theme.Legibility` measures its token pairs) still
  applies. The theme logs `Theme: legibility: <colour> (<variant>) on
  <ground> is <r>:1 (needs <n>) [<overlay path>]` and lists it under `warnings`.
- **When it loads:** the list is read at the theme's load points, never while painting:
  - engine start;
  - `ac.Ui theme reload` or `ac_ui` `op=reload`;
  - an edit to the settings list or to an overlay in effect (in the editor).
- **Turning mods off:** `ac.UiMods 0` leaves the list out, as it leaves out the mod
  widgets. Set it, then reload the theme, to see the base theme.
- **Seeing what won:** `ac_ui` `op=dump` names each token variant's `source`
  (`built-in`, `theme.json`, or the overlay's path), the face fields' `face_sources`, the
  `overlays` merged in order, the `rejected` values, the legibility `warnings`, and
  `mods_enabled`.
- **Trying one without config** (development builds only): `ac_ui` `action=theme
  op=overlay value=<object path>` merges that overlay after the listed ones for the
  session. It applies whatever `ac.UiMods` says, is never saved, and ends with play;
  `value=none` clears it.
- **The sample:** `/AcSampleUiMod/UI/DA_AcSampleThemeOverlay` is a verdigris accent
  (`color.accent`, `color.accentStrong`, `color.selectionEdge`) that keeps the legibility
  rules. It is an authoring reference, not listed in shipped config, and is regenerated
  by the `AcBridgeEditor.AcThemeOverlaySampleGen` commandlet.
- **Packaging:** an overlay ships in its mod's pak like a mod widget (below). In a packaged
  build the sample overlay reaches the first-party windows, `ac.UiMods 0` and a reload
  leave it out, and an unloadable path is a `Theme: overlay <path>: did not load; left
  out` warning (#1715).

## A) Authoring a mod (developer) -- works in editor/PIE

Mod authoring happens inside the Mattekar UE project (there is no standalone mod SDK;
one would ship AcBridge headers/binaries against an installed-engine build):

1. Create a CONTENT-ONLY plugin under `ue/Mods/<Name>/`, shaped like
   [`ue/Mods/AcSampleUiMod`](../ue/Mods/AcSampleUiMod/AcSampleUiMod.uplugin):
   `"CanContainContent": true`, `"Modules": []` (no native code -- this is what
   keeps future sandboxing tractable), and a plugin dependency on `AcBridge`.
   A plugin in `Mods/` is enabled by default, so it needs no `Mattekar.uproject` entry, and
   its cook stages exactly the folder a player installs. The sample alone is
   `"EnabledByDefault": false` and enabled by `MattekarEditor.Target.cs` instead: it lives
   in this repo, and a plugin the shipped game's build enables is one the packaged game
   decides about itself, so a player's `Mods/` copy of it would never load.
2. In the editor, create a Widget Blueprint parented to `AcHudPanel` (extension)
   or to the specific native panel class (replacement).
3. Bind only to the versioned surface: `GetUiModel()`, gate on
   `GetUiModelVersion()`, subscribe `OnSelectionChanged` / `OnCombatHit` /
   `OnAppraisal` / `OnChatMessage` / `OnSystemMessage` (v12: a line the game itself
   showed, in its own words, `bScreen` when retail also shows it centre-screen; display
   text only, never parse it; v13: a room line's speaker, `SpeakerStart`/`SpeakerLength` in
   `Text`, `SpeakerIid` (the sender's object id since protocol v120, 0 when unknown) and `SpeakerName`;
   v14: a hit's `Vital`, `Stamina` or `Mana` for a magic drain, else `Health`), read the getters (`GetSelection`,
   `GetLastAppraisal`, `GetRecentCombatHits`, `GetRecentChatMessages`,
   `GetRadar`, `GetActionBar`; v15: its `Endowment`, a wielded caster's built-in spell and the tabs whose
   selection it is; v16: an appraisal's `Examine` lines; v17: `GetPlayer` for the player's effects,
   spells, stats, items and casts, see [The player's own character](#the-players-own-character-v17);
   v18: `GetNearby` for nearby world objects with kind, class id, distance and appear/leave/change
   events, see [Nearby world objects](#nearby-world-objects-v18); v19: `GetChat` for mod slash
   commands, mod-attributed local chat lines and recent system messages, plus
   `FAcUiSystemMessage::bRefusal`, see
   [Chat commands, local lines and system messages](#chat-commands-local-lines-and-system-messages-v19);
   v20: `GetAppraisals` for paced background object appraisal without changing selection or
   opening Details, with full item and creature results plus raw property lookup by id, see
   [Background object appraisal](#background-object-appraisal-v20); v21: `GetInventory` for opening
   and closing world containers without changing selection, reading their contents including
   sub-packs, container lifecycle events, and taking full or partial stacks into the backpack or a
   named pack, see [World containers and taking items](#world-containers-and-taking-items-v21);
   v22: `MoveItem`, `SplitStack`, `MergeStacks`, `UseItem`, `UseItemOnTarget`, `DropItem`,
   `GiveItem`, and `CanActOnProtectedItems` on `GetInventory`, see
   [Inventory item actions and protected-item gate](#inventory-item-actions-and-protected-item-gate-v22);
   v23: a logic class that runs without a panel, `GetModStorage` and `GetModHotkeys`, see
   [Logic, saved settings and hotkeys](#logic-saved-settings-and-hotkeys-v23)), and
   drive actions only through the gated wrappers (`Select` / `Examine` /
   `ExamineSelected` / `SendChat` / `CastSpell`, and v17's `EquipItem` / `UnequipItem` /
   `UseItem` / `RequestCombatMode` on the player).
4. Declare what it contributes in `ue/Mods/<Name>/Config/Default<Name>.ini` (ADR 0050
   section 3); an installed mod registers itself from it, so a player edits no ini:

   ```
   [UiMod]
   MinUiModelVersion=23
   +WidgetClasses=/MyUiMod/UI/WBP_MyThing.WBP_MyThing_C
   +ThemeOverlays=/MyUiMod/UI/DA_MyTheme.DA_MyTheme
   +LogicClasses=/MyUiMod/Logic/BP_MyLogic.BP_MyLogic_C
   +Hotkeys=(Id="Toggle",Name="Start or Stop",Key="Ctrl+Shift+J")
   ```

   A mod whose `MinUiModelVersion` is above the build's `UiModelVersion` contributes
   nothing, with a `LogAcUi` warning. The editor does not register a `ue/Mods` plugin from
   it unless it is a developer mod, so PIE does not always show the sample.
5. Verify in PIE (or an editor-attached live session): name the mod in `ue/Config/UserGame.ini` (yours alone,
   gitignored; create it), which registers all its ini declares as if it were installed, and restart the editor:

   ```
   [/Script/AcBridge.AcUiModDomain]
   +DeveloperMods=MyUiMod
   ```

   Not `ue/Saved/Config/WindowsEditor/Game.ini`: the engine drops these sections from it. Logic logs
   `mod logic <path> started` and `stopped` (`LogAcUiMod`). Panels appear once in-world; the
   editor-toolset `GetMirrorStatus` reports them under the UI-mod fields.

**Packaging the mod.** A packaged build never cooks a mod (it reaches the mod only
through runtime soft loads), so a mod is its own pak: a UAT DLC cook based on a release's
mod kit, which keeps the base's packages out of it.

1. Download the mod kit of the release you target, published beside it at
   `https://download.mattekar.ac/player/releases/<version>/modkit.zip` (the version is in an
   install's `current.json`). It holds that release's `AssetRegistry.bin` and `Metadata/`
   (about 28 MB) and a `modkit.json` naming the engine that cooked it. A mod cooked against
   one release keeps loading in later ones until a class or asset it uses is removed or
   renamed, or the engine changes (then the host skips it until it is cooked again; ADR 0050
   section 5).
2. `py tools/ui_mod_pak.py cook ue/Mods/<Name>/<Name>.uplugin --kit modkit.zip` checks the
   kit's engine against your checkout's (a mod cooked by another engine is skipped by the
   host), unpacks it as release data `ue/Releases/Kit-<hash>/`, and runs the DLC cook
   (`BuildCookRun -DLCName=<Name> -BasedOnReleaseVersion=Kit-<hash> -VersionCookedContent`).
   `--release <name>` cooks against release data already under `ue/Releases/` instead (a
   local `-createreleaseversion` package, [packaging.md](packaging.md)). Versioned (tagged) properties are not optional: an unversioned
   mod crashed a later build whose classes gained a property, at startup (ADR 0050). It
   stages `ue/Mods/<Name>/Saved/StagedBuilds/Windows/Mattekar/Mods/<Name>/`: the
   descriptor and `Content/Paks/Windows/<Name>Mattekar-Windows.pak` with its IoStore
   `.utoc`/`.ucas`. The sample cooks to three packages: its widget, its overlay and its logic.

## B) Installing a mod (player)

The installed folder is the distributable mod (ADR 0050 section 1): the descriptor,
enabled and stamped with the cooking engine's `EngineVersion`; the mod's
`Config/Default<Name>.ini`, loose (the game reads it before the mod's paks mount); and
`Content/Paks/Windows/`.

1. `py tools/ui_mod_pak.py install ue/Mods/<Name>/<Name>.uplugin --root <install root>`
   writes `<install root>/Mods/<Name>/`, the per-player folder a player install keeps
   across updates (`%LocalAppData%\Mattekar\Mods\`); a player unzipping a mod there gets
   the same. At launch the host passes each mod it accepts to the game as
   `-PLUGIN="<install root>\Mods\<Name>\<Name>.uplugin"` (`Mounting External plugin <Name>`
   in the game's log) and logs, in `MattekarHost.log`, `mods: loading <Name>` or
   `mods: skipped <Name>: <why>`. It skips a mod whose descriptor does not parse, declares a
   module, disables itself, names another engine version than the build's, or takes the
   name of a plugin the build ships (the release writes those to `shipped_plugins.json`
   beside the host; without that file no mod loads). `-nomods` on the launcher's command
   line starts the game without any, once; setup's **Your mods** page (linked from Welcome
   on an install and from the done page) lists each installed mod with what the last launch
   did with it (from `MattekarHost.log`), opens the Mods folder, and has **Load mods when
   Mattekar starts**, saved as `update.json`'s `"mods"`, which the host also obeys
   (`mods: turned off in setup`). `--game <game root>` writes `<game root>/Mattekar/Mods/<Name>/`
   instead, which a packaged game scans by itself (`Mounting Mod plugin <Name>`): a
   developer stage's shortcut. A `_P` pak dropped in `Content/Paks/` would mount files, but
   the game would never register the mod's `/<Name>/` content root.
2. Launch. The mod registers itself from its declaration: the overlay applies at engine
   start; once in-world the domain soft-loads each class, checks its ancestry and presents
   the widget. `ac.UiMods 0` drops the widgets at once and the overlays on the next theme
   reload. A missing class is a `LogAcUiMod` warning (`mod class <path> did not load;
   skipping`), a missing overlay a `LogAcUi` one, and the rest still loads.

A developer can still list classes and overlays explicitly, in
`<game root>/Mattekar/Config/UserGame.ini` for a packaged game (merged after the declared
ones). Not `Saved/Config/Windows/Game.ini`: a packaged game loads that file but did not
apply these sections from it, and rewrote it without them on exit (only Epic's
`SectionsToSave` survive there).

## Open work (mod distribution)

ADR 0050 (accepted) is implemented: versioned cooks and self-declared mods, the host's Mods
scan and `-nomods`, the published mod kit and `cook --kit`, and setup's mods page. Still
open:

- An authoring SDK that does not require the full Mattekar project, and signing or
  provenance for downloaded mods.
