#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

#include "AcUiTheme.generated.h"

class FJsonObject;
class UAcUiThemeOverlay;

/**
 * ADR 0046 P2 UI theme: the colours every Mattekar surface paints with, loaded from
 * Content/Mattekar/UI/Theme/theme.json (mod-facing format: docs/ui-mods.md "Theme colours").
 *
 * The schema below IS the contract. Each group is a JSON object keyed by the lowerCamel
 * name of its property here ("color", "button", ...), each field likewise ("panelInset"),
 * and a token is "<group>.<field>" ("color.panelInset"). The schema is additive only:
 * fields are added, never renamed, removed, or repurposed, and a file with an unknown
 * key still loads its known ones. The comment on each field below is that token's meaning
 * and is part of the contract: a mod picks a token by it, and a later build may change the
 * token's colour but never what it is for. Meanings are roles. Where a more specific token
 * exists for a use, it takes that use and the general token covers the rest, so adding a
 * more specific token narrows a general one without repurposing it. Uses named after
 * "today:" are examples of first-party screens, not part of the contract.
 *
 * Colours are FString references, never FLinearColor, so the JSON converter cannot misread
 * a palette name as hex or convert sRGB twice. The grammar is
 * `#rrggbb | #rrggbbaa | <palette-name> | <base>@<alpha>`, where <base> is a hex or palette
 * colour (a base cannot itself carry an alpha suffix): hex and palette colours are sRGB,
 * converted to linear exactly once by AcUiTheme::ResolveReference; `@<alpha>` (0 to 1)
 * replaces the alpha. The C++ defaults below are the missing-file fallback and the value a
 * rejected field keeps; they are hex only, so they never depend on the palette file.
 */

/** One colour token: a reference for each contrast variant. */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeColor
{
	GENERATED_BODY()

	FAcUiThemeColor() = default;
	FAcUiThemeColor(const TCHAR* InNormal, const TCHAR* InHighContrast)
		: Normal(InNormal), HighContrast(InHighContrast) {}
	/** One reference for both variants (a colour High Contrast does not change). */
	explicit FAcUiThemeColor(const TCHAR* Both) : Normal(Both), HighContrast(Both) {}

	UPROPERTY()
	FString Normal;
	UPROPERTY()
	FString HighContrast;
};

/** `color`: the semantic palette (AcTextStyle::EAcPaletteRole, plus the scrim). */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeColors
{
	GENERATED_BODY()

	/** Opaque ground of a full-screen surface with no world behind it. */
	UPROPERTY() FAcUiThemeColor Backdrop{TEXT("#1a140e"), TEXT("#000000")};
	/** The backdrop at low alpha, dimming a live world without hiding it. */
	UPROPERTY() FAcUiThemeColor Scrim{TEXT("#1a140e@0.35"), TEXT("#000000@0.55")};
	/** Framed panel fill (the console variable `ac.Ui.PanelOpacity` overrides its alpha). */
	UPROPERTY() FAcUiThemeColor Panel{TEXT("#2a2017@0.92"), TEXT("#0d0a07@0.98")};
	/** Recessed rows, wells, badge backdrops, and empty or unavailable slots. */
	UPROPERTY() FAcUiThemeColor PanelInset{TEXT("#1a140e"), TEXT("#000000")};
	/** Nested content one step lighter than the panel. */
	UPROPERTY() FAcUiThemeColor PanelRaised{TEXT("#3a2d20@0.94"), TEXT("#2a2017")};
	/** Destructive areas (never an empty or merely unavailable slot: that is panelInset). */
	UPROPERTY() FAcUiThemeColor PanelDanger{TEXT("#5a2a22"), TEXT("#6a2218")};
	/** Affirmative action fills. */
	UPROPERTY() FAcUiThemeColor PanelPositive{TEXT("#34482c"), TEXT("#2c5226")};
	/** Titles, rules, outlines, and slider and check marks (today: a selected roster row's edge). */
	UPROPERTY() FAcUiThemeColor Accent{TEXT("#c9a86a"), TEXT("#f0cf86")};
	/** Active or selected emphasis. */
	UPROPERTY() FAcUiThemeColor AccentStrong{TEXT("#e2bd72"), TEXT("#ffd98a")};
	/**
	 * Emphasis plate behind the active tab of a small tab strip and behind a featured action
	 * (today: chat's CHAT and COMBAT tabs, the character sheet's recall and property buttons,
	 * and, until P3 moves it to selection, the inventory dropdown's selected row). In high
	 * contrast a bronze, 3:1 against the panel (it has no edge, so the plate alone marks an
	 * active toggle) and a different colour from selection.
	 */
	UPROPERTY() FAcUiThemeColor AccentPlate{TEXT("#5c4521"), TEXT("#72682e")};
	/** Body text. */
	UPROPERTY() FAcUiThemeColor Text{TEXT("#efe5cf"), TEXT("#ffffff")};
	/** Secondary and annotation text. */
	UPROPERTY() FAcUiThemeColor TextMuted{TEXT("#b3a58a"), TEXT("#d6c8a8")};
	/** Lore prose. */
	UPROPERTY() FAcUiThemeColor Lore{TEXT("#f6eedb"), TEXT("#fffaf0")};
	/** Warning and destructive-action text. */
	UPROPERTY() FAcUiThemeColor Warning{TEXT("#f08a4a"), TEXT("#ffa066")};
	/** Affirmative status. */
	UPROPERTY() FAcUiThemeColor Positive{TEXT("#8fcf7a"), TEXT("#a8f09a")};
	/** Adverse status. */
	UPROPERTY() FAcUiThemeColor Negative{TEXT("#f07a62"), TEXT("#ff9784")};
	/** Informational status and cool highlights. */
	UPROPERTY() FAcUiThemeColor Info{TEXT("#9cc8e0"), TEXT("#b8e4ff")};
	/**
	 * Selected-state plate behind a selected row or the active tab of a list-and-detail view,
	 * outlined in selectionEdge, the filled part of a value track, and a control that opens
	 * or confirms a choice (today: the character sheet's rows and tabs, the journal's page
	 * list, and inventory settings and transfer confirm). Every text colour a row draws
	 * (body, muted, accent, and the status colours) stays at least 4.5:1 on it, hovered too.
	 * In the normal variant it is a deep plate, darker than an idle row, and the edge marks
	 * the selection; in high contrast the plate also stands about 2:1 above the panel, a step
	 * the eye catches while the saturated status colours (red debuffs, orange warnings) still
	 * hold 4.5:1 on it. The 2 px edge carries the 3:1.
	 */
	UPROPERTY() FAcUiThemeColor Selection{TEXT("#30230d"), TEXT("#57421f")};
	/**
	 * The 2 px outline of a selected plate (selection), which carries the selected state's
	 * contrast (at least 3:1 against the plate and the panel). An idle row's hairline is muted
	 * text, never this gold.
	 */
	UPROPERTY() FAcUiThemeColor SelectionEdge{TEXT("#c9a86a"), TEXT("#f0cf86")};
	/**
	 * (9) The plate behind text the player has selected to copy on a dark log (today: Chat's selection), a cool
	 * blue apart from the warm grounds and plates: at least 1.4:1 against the log's ground (color.panelInset at
	 * 0.92) and every chat.* colour at least 3:1 on it (selected text is read for a moment, then copied).
	 */
	UPROPERTY() FAcUiThemeColor TextHighlight{TEXT("#24406a"), TEXT("#2c5288")};
	/**
	 * (10) Portal violet, the colour a portal glows in the game (the map's portal hubs, portal space): a portal drawn
	 * as a glyph (the world tooltip's restriction badges), at least 3:1 against the panel.
	 */
	UPROPERTY() FAcUiThemeColor Portal{TEXT("#b98cff"), TEXT("#d0b0ff")};
	/**
	 * (11) Lifestone blue, the colour a lifestone's crystal glows in the game: a lifestone drawn as a glyph (the dungeon
	 * map's), at least 3:1 against the panel.
	 */
	UPROPERTY() FAcUiThemeColor Lifestone{TEXT("#5ea4ff"), TEXT("#8cc4ff")};
};

/** `meter`: the three vitals' colours and the attack-power track. */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeMeters
{
	GENERATED_BODY()

	/** Health: its bar's fill (vitals, target) and any mark that stands for health. */
	UPROPERTY() FAcUiThemeColor Health{TEXT("#e55959"), TEXT("#ff7c6c")};
	/** Stamina: its bar's fill and any mark that stands for stamina. */
	UPROPERTY() FAcUiThemeColor Stamina{TEXT("#f1dd65"), TEXT("#ffed59")};
	/** Mana: its bar's fill and any mark that stands for mana. */
	UPROPERTY() FAcUiThemeColor Mana{TEXT("#76aaf1"), TEXT("#a0cbff")};
	/** The filled part of the action bar's attack-power track: bright, to read at a glance. */
	UPROPERTY() FAcUiThemeColor PowerTrack{TEXT("#8eafce"), TEXT("#a8c8ea")};
};

/** `button`: button and selectable-row plates (the kit button, AcTextStyle::StyleRosterRow). */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeButtons
{
	GENERATED_BODY()

	/** An ordinary action. */
	UPROPERTY() FAcUiThemeColor Fill{TEXT("#3a2d20")};
	/** The screen's affirmative action. */
	UPROPERTY() FAcUiThemeColor PrimaryFill{TEXT("#6b4f24")};
	/** A small stepper or nudge control. */
	UPROPERTY() FAcUiThemeColor CompactFill{TEXT("#33271b")};
	/** A destructive action. */
	UPROPERTY() FAcUiThemeColor DestructiveFill{TEXT("#5a2a22")};
	/** A destructive action's outline. */
	UPROPERTY() FAcUiThemeColor DestructiveEdge{TEXT("#f07a62@0.8")};
	/** An idle page tab. */
	UPROPERTY() FAcUiThemeColor TabFill{TEXT("#241b13")};
	/** The selected page tab. */
	UPROPERTY() FAcUiThemeColor TabSelectedFill{TEXT("#5c4521")};
	/** Any disabled button. */
	UPROPERTY() FAcUiThemeColor DisabledFill{TEXT("#2e2924")};
	/** Tint over a button's content while it holds keyboard or controller focus. */
	UPROPERTY() FAcUiThemeColor FocusTint{TEXT("#fff8dd")};
	/** A selectable row (the character roster). */
	UPROPERTY() FAcUiThemeColor RowFill{TEXT("#2a2017@0.9")};
	/** The selected row. */
	UPROPERTY() FAcUiThemeColor RowSelectedFill{TEXT("#5c4521")};
	/** A row that cannot be chosen. */
	UPROPERTY() FAcUiThemeColor RowUnavailableFill{TEXT("#2e2a26@0.9")};
	/**
	 * The hairline outline of an ordinary (secondary) action and a stepper: the edge that
	 * shows it is a button (at least 3:1 against the panel and its own fill).
	 */
	UPROPERTY() FAcUiThemeColor Edge{TEXT("#c9a86a@0.65"), TEXT("#f0cf86@0.5")};
};

/** `control`: sliders, check boxes, and text fields. */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeControls
{
	GENERATED_BODY()

	/** A slider's track. */
	UPROPERTY() FAcUiThemeColor TrackFill{TEXT("#1a140e")};
	/** A disabled slider's track. */
	UPROPERTY() FAcUiThemeColor TrackDisabledFill{TEXT("#2e2a26")};
	/** An unchecked box. */
	UPROPERTY() FAcUiThemeColor CheckFill{TEXT("#1f1811")};
	/** An unchecked box under the pointer. */
	UPROPERTY() FAcUiThemeColor CheckHoverFill{TEXT("#3a2d20")};
	/** A text entry field. */
	UPROPERTY() FAcUiThemeColor FieldFill{TEXT("#1a140e")};
	/** The edge of a slider thumb and a checked box. */
	UPROPERTY() FAcUiThemeColor MarkEdge{TEXT("#f6eedb")};
	/**
	 * (3) The prompt an empty text field shows ("Search learned spells"): at least 4.5:1 on
	 * fieldFill, and quieter than typed text (color.text), so it never reads as an entry.
	 */
	UPROPERTY() FAcUiThemeColor Placeholder{TEXT("#9c8e74"), TEXT("#bfb294")};
	/**
	 * (3) The 1 px edge of a text field at rest, which shows where the field is (at least 3:1
	 * against the panel). A focused field's edge is color.accent instead.
	 */
	UPROPERTY() FAcUiThemeColor FieldEdge{TEXT("#98835f"), TEXT("#a89878")};
};

/**
 * (4) `document`: vellum pages, the one place the interface is light (ADR 0046 section 3):
 * journal pages, contract text, and the documents that follow them. What sits on a page is
 * painted from this group, never from the dark HUD's text colours.
 */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeDocument
{
	GENERATED_BODY()

	/**
	 * The page itself (vellum), opaque: a document's ground and the well of a field on it. Toned
	 * down from the brand's snowfield in the normal variant, so a page does not glare in a dark HUD.
	 */
	UPROPERTY() FAcUiThemeColor Ground{TEXT("#e6dac0"), TEXT("#f6eedb")};
	/** Text on a page: what was written, and a field's typed text (at least 4.5:1 on ground). */
	UPROPERTY() FAcUiThemeColor Ink{TEXT("#2a2017"), TEXT("#000000")};
	/** Captions, units and placeholders on a page (at least 4.5:1 on ground, quieter than ink). */
	UPROPERTY() FAcUiThemeColor InkMuted{TEXT("#5a4630"), TEXT("#3d2f20")};
	/**
	 * The hairlines on a page: its edge, the rules between its parts, and a field's edge at rest
	 * (at least 3:1 on ground; the HUD's horn is too pale for vellum).
	 */
	UPROPERTY() FAcUiThemeColor Rule{TEXT("#8a6a2e"), TEXT("#5a4630")};
	/**
	 * The page's one accent (the brand's eye): a link, the edge of the field that holds the
	 * keyboard, and a page's warning (at least 4.5:1 on ground).
	 */
	UPROPERTY() FAcUiThemeColor Link{TEXT("#8e2a1e"), TEXT("#7a1e12")};
	/**
	 * (8) The place on a page the player has picked up something from, washed toward this under the thing
	 * held, so it reads in the margin left round it and apart from ground and rule (the HUD's horn selection
	 * is lost on vellum). Today: the Chess board's held piece.
	 */
	UPROPERTY() FAcUiThemeColor Selection{TEXT("#76aaf1"), TEXT("#a0cbff")};
};

/**
 * (5) `slot`: an item slot's states (UAcUiItemSlot), drawn inside its tile over the item's art, so
 * tiles abut with no frame between them: the dark line that keeps a mark legible on any art, the
 * washes a state lays over the art, and an empty slot's edge. A slot's gold ring is
 * color.selectionEdge, a refused drop's ring color.negative, and an empty slot's well color.panelInset.
 */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeSlots
{
	GENERATED_BODY()

	/**
	 * (5) The dark keyline that separates a slot's marks from the art: 1 px just inside a selected or
	 * dropped-on slot's ring, the outline of its count, a check mark's tick and rim, the discs under its
	 * favourite and protected marks, and the edge of a container's fullness bar. color.selectionEdge and
	 * color.negative stand at least 3:1 on it, and color.text 4.5:1.
	 */
	UPROPERTY() FAcUiThemeColor Keyline{TEXT("#2a2017"), TEXT("#000000")};
	/** (5) The wash over a filled slot's art under the pointer (translucent: the art shows through). */
	UPROPERTY() FAcUiThemeColor HoverWash{TEXT("#efe5cf@0.08"), TEXT("#ffffff@0.12")};
	/** (5) The wash over a slot a drag would land on, combine with or go into (inside the gold ring). */
	UPROPERTY() FAcUiThemeColor AcceptWash{TEXT("#c9a86a@0.10"), TEXT("#f0cf86@0.14")};
	/** (5) The scrim over a slot a drag cannot land on (inside the color.negative ring). */
	UPROPERTY() FAcUiThemeColor RejectScrim{TEXT("#000000@0.40"), TEXT("#000000@0.55")};
	/**
	 * (5) The 1 px edge of an empty slot's well (color.panelInset), which shows where the slot is: at
	 * least 3:1 against the panel and against the well.
	 */
	UPROPERTY() FAcUiThemeColor EmptyEdge{TEXT("#937e58"), TEXT("#9a8a6a")};
};

/**
 * `face`: the typefaces text is set in (AcTextStyle's roles pick a slot; the theme picks the
 * face). A face is named by its id: `roboto` (the engine's default font), `firaSans`,
 * `imFellEnglishSc`, or `ebGaramond`; the TTFs ship under Content/Slate/Fonts/Mattekar, and a
 * missing file renders in Roboto. Unlike colours, faces have no contrast variant: each field
 * is a plain JSON string or number.
 *
 * Each slot takes only some faces, so no theme can set a runtime name in small caps:
 * display takes any face; prose takes `ebGaramond`, `roboto`, or `firaSans`; functional
 * takes `roboto` or `firaSans`. A value outside its slot's set, or an id this build does not
 * ship (unknown, or retired by a later build), is rejected and the field keeps its default,
 * so a stale face id or its size-scale field is always harmless.
 */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeFaces
{
	GENERATED_BODY()

	/**
	 * The display face: window titles, tabs, the wordmark, and the shell's titles and headings.
	 * Used only at an effective size (Slate size x Text Scale) of 12 or more (16 px at a 1080p
	 * reference); a smaller request is set in the functional face instead.
	 */
	UPROPERTY() FString Display = TEXT("imFellEnglishSc");
	/** The prose face: lore prose and authoritative identities (character names). */
	UPROPERTY() FString Prose = TEXT("ebGaramond");
	/**
	 * The functional face: everything read mid-play (HUD text, numbers, lists, chat, buttons).
	 * Fira Sans by default; `roboto` stays selectable.
	 */
	UPROPERTY() FString Functional = TEXT("firaSans");
	/**
	 * Size multiplier while `roboto` is the functional face, applied with Text Scale before any
	 * rounding, so faces with different proportions read at the same size. 0.5 to 2.
	 */
	UPROPERTY() float RobotoSizeScale = 1.0f;
	/** As robotoSizeScale, while `firaSans` (the default) is the functional face (it sets smaller than Roboto). */
	UPROPERTY() float FiraSansSizeScale = 1.06f;

	/** The size multiplier for a face in the functional slot (1 for a face with no field). */
	float FunctionalSizeScale() const;
};

/**
 * (6) `chat`: the colour of each kind of chat line, on the chat log's ground (color.panelInset). The
 * normal values are retail's chat colours (acclient.exe's colour table, re/offsets/chat.md) except
 * where a retail red is too dark to read at 4.5:1 on the ground; high contrast mixes each a quarter
 * toward white. A line kind a later build adds takes the nearest existing token until it has its own.
 */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeChat
{
	GENERATED_BODY()

	/** (6) Local speech (chat.speech). */
	UPROPERTY() FAcUiThemeColor Speech{TEXT("#ffffff")};
	/** (6) Tells to the character, its sent tells and admin tells (chat.tell). */
	UPROPERTY() FAcUiThemeColor Tell{TEXT("#ffff3f"), TEXT("#ffff6f")};
	/**
	 * (6) The game's own lines not given a more specific chat token below (chat.system), and
	 * Mattekar's notification lines in Chat.
	 */
	UPROPERTY() FAcUiThemeColor System{TEXT("#80ff7f"), TEXT("#a0ff9f")};
	/** (6) A system line that marks the character's advancement (a skill or level raised). */
	UPROPERTY() FAcUiThemeColor Advancement{TEXT("#3fdcdc"), TEXT("#6fe5e5")};
	/** (6) A system line announcing an event (retail's system type). */
	UPROPERTY() FAcUiThemeColor SystemEvent{TEXT("#ff7fff"), TEXT("#ff9fff")};
	/** (6) A system line refusing what the character tried (retail's transient refusals). */
	UPROPERTY() FAcUiThemeColor Refusal{TEXT("#ff4d4d"), TEXT("#ff7a7a")};
	/** (6) The game's magic lines (chat.magic). */
	UPROPERTY() FAcUiThemeColor Magic{TEXT("#3fbfff"), TEXT("#6fcfff")};
	/** (6) The character's attacks (combat.outgoing). */
	UPROPERTY() FAcUiThemeColor CombatOutgoing{TEXT("#f57572"), TEXT("#f89895")};
	/** (6) Attacks on the character (combat.incoming). */
	UPROPERTY() FAcUiThemeColor CombatIncoming{TEXT("#ff5c5c"), TEXT("#ff8585")};
	/** (6) Emotes (chat.emote). */
	UPROPERTY() FAcUiThemeColor Emote{TEXT("#d2d2c8"), TEXT("#ddddd6")};
	/** (6) Spell words and other casting lines (chat.spellcasting). */
	UPROPERTY() FAcUiThemeColor Spellcasting{TEXT("#3fbfff"), TEXT("#6fcfff")};
	/** (6) The fellowship channel (chat.fellowship). */
	UPROPERTY() FAcUiThemeColor Fellowship{TEXT("#ffff3f"), TEXT("#ffff6f")};
	/** (6) The allegiance channel and room (chat.allegiance). */
	UPROPERTY() FAcUiThemeColor Allegiance{TEXT("#ee921e"), TEXT("#f2ad56")};
	/** (6) The General room (chat.general). */
	UPROPERTY() FAcUiThemeColor General{TEXT("#b4dcf0"), TEXT("#c7e5f4")};
	/** (6) The Trade room (chat.trade). */
	UPROPERTY() FAcUiThemeColor Trade{TEXT("#b4dcf0"), TEXT("#c7e5f4")};
	/** (6) The LFG room (chat.lfg). */
	UPROPERTY() FAcUiThemeColor Lfg{TEXT("#b4dcf0"), TEXT("#c7e5f4")};
	/** (6) The Roleplay room (chat.roleplay). */
	UPROPERTY() FAcUiThemeColor Roleplay{TEXT("#b4dcf0"), TEXT("#c7e5f4")};
	/** (6) The society rooms (chat.society). */
	UPROPERTY() FAcUiThemeColor Society{TEXT("#b4dcf0"), TEXT("#c7e5f4")};
	/** (6) The other channels and their echoes (chat.channel). */
	UPROPERTY() FAcUiThemeColor Channel{TEXT("#ff9696"), TEXT("#ffb0b0")};
	/** (6) Appraisal lines (chat.appraisal). */
	UPROPERTY() FAcUiThemeColor Appraisal{TEXT("#80ff7f"), TEXT("#a0ff9f")};
	/** (6) Command errors and help (chat.help). */
	UPROPERTY() FAcUiThemeColor Help{TEXT("#ff5c5c"), TEXT("#ff8585")};
};

/**
 * (7) `damage`: the colour of a floating combat number you deal, by its damage type (#2409, review 25). Drawn
 * over the world with a dark outline, so each reads at 4.5:1 on near-black; high contrast mixes each a quarter
 * toward white. A hit whose type is unknown (a spell hit before the bridge publishes its type, a mixed mask)
 * takes `unknown`, which is color.text's value. A crit keeps color.accentStrong whatever its type.
 */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeDamage
{
	GENERATED_BODY()

	/** (7) Slashing (damage.slashing): steel. */
	UPROPERTY() FAcUiThemeColor Slashing{TEXT("#d8e4ec"), TEXT("#e2ebf1")};
	/** (7) Piercing (damage.piercing): straw. */
	UPROPERTY() FAcUiThemeColor Piercing{TEXT("#f2dfa6"), TEXT("#f5e7bc")};
	/** (7) Bludgeoning (damage.bludgeoning): tan. */
	UPROPERTY() FAcUiThemeColor Bludgeoning{TEXT("#d9b08c"), TEXT("#e2c4a9")};
	/** (7) Fire (damage.fire). */
	UPROPERTY() FAcUiThemeColor Fire{TEXT("#ff9a4d"), TEXT("#ffb37a")};
	/** (7) Cold (damage.cold). */
	UPROPERTY() FAcUiThemeColor Cold{TEXT("#8fe6ff"), TEXT("#abecff")};
	/** (7) Acid (damage.acid). */
	UPROPERTY() FAcUiThemeColor Acid{TEXT("#b8e65c"), TEXT("#caec85")};
	/** (7) Lightning, retail's electric (damage.lightning). */
	UPROPERTY() FAcUiThemeColor Lightning{TEXT("#a9b8ff"), TEXT("#bfcaff")};
	/** (7) Nether (damage.nether). */
	UPROPERTY() FAcUiThemeColor Nether{TEXT("#d488e8"), TEXT("#dfa6ee")};
	/** (7) A type not known (damage.unknown): the neutral fallback. */
	UPROPERTY() FAcUiThemeColor Unknown{TEXT("#efe5cf"), TEXT("#ffffff")};
};

/**
 * (12) `window`: each first-party window's own accent (#7636): its title's rule, and in the Colorful
 * style its title and header icon, so a window is told apart at a glance. Every one is color.accent's value in
 * the shipped theme (one horn for every window); a style or overlay gives each its own. At least 3:1 against
 * the panel, and 4.5:1 where the style sets a title in it.
 */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeWindows
{
	GENERATED_BODY()

	/** (12) The Inventory, and the loot, Salvage and trade windows that dock beside it. */
	UPROPERTY() FAcUiThemeColor Inventory{TEXT("#c9a86a"), TEXT("#f0cf86")};
	/** (12) The Character sheet. */
	UPROPERTY() FAcUiThemeColor Character{TEXT("#c9a86a"), TEXT("#f0cf86")};
	/** (12) Magic: the spellbook and effects. */
	UPROPERTY() FAcUiThemeColor Magic{TEXT("#c9a86a"), TEXT("#f0cf86")};
	/** (12) Social: fellowship, allegiance, friends. */
	UPROPERTY() FAcUiThemeColor Social{TEXT("#c9a86a"), TEXT("#f0cf86")};
	/** (12) The Vendor. */
	UPROPERTY() FAcUiThemeColor Vendor{TEXT("#c9a86a"), TEXT("#f0cf86")};
	/** (12) The Journal: quests, contracts, notes. */
	UPROPERTY() FAcUiThemeColor Journal{TEXT("#c9a86a"), TEXT("#f0cf86")};
	/** (12) The Map. */
	UPROPERTY() FAcUiThemeColor Map{TEXT("#c9a86a"), TEXT("#f0cf86")};
};

/** The whole file below its `schema`/`version` header. */
USTRUCT()
struct ACBRIDGE_API FAcUiThemeSchema
{
	GENERATED_BODY()

	UPROPERTY() FAcUiThemeColors Color;
	UPROPERTY() FAcUiThemeMeters Meter;
	UPROPERTY() FAcUiThemeButtons Button;
	UPROPERTY() FAcUiThemeControls Control;
	UPROPERTY() FAcUiThemeFaces Face;
	UPROPERTY() FAcUiThemeDocument Document;
	UPROPERTY() FAcUiThemeSlots Slot;
	UPROPERTY() FAcUiThemeChat Chat;
	UPROPERTY() FAcUiThemeDamage Damage;
	UPROPERTY() FAcUiThemeWindows Window;
};

/** Both contrast variants of one token, in linear space. */
struct FAcUiResolvedColor
{
	FLinearColor Normal = FLinearColor::White;
	FLinearColor HighContrast = FLinearColor::White;
};

/** Where one colour token's value came from, per variant: "built-in", the theme file's name, or an overlay's path. */
struct FAcUiTokenSources
{
	FString Normal;
	FString HighContrast;
};

/** A theme resolved once at load: an immutable snapshot, swapped whole on reload. */
struct ACBRIDGE_API FAcUiResolvedTheme
{
	/** The theme file read, or a label (a test, or "built-in" with no file). */
	FString Source;
	/** False when no file was read: every value is its C++ default. */
	bool bFileLoaded = false;
	/** The file's `version`; 0 when no file was read. */
	int32 FileVersion = 0;
	/** The references in effect: the file's where it was valid, the defaults elsewhere. */
	FAcUiThemeSchema Refs;
	/** Every colour token, resolved. */
	TMap<FName, FAcUiResolvedColor> Colors;
	/**
	 * "<token> (<variant>)" for each file colour, or "<token>" for each face field, rejected; one an
	 * overlay caused ends " [<overlay path>]", and a listed overlay that did not load is "<path>: <why>".
	 */
	TArray<FString> Rejected;
	/** Where each colour token's value came from, per variant. */
	TMap<FName, FAcUiTokenSources> ColorSources;
	/** Where each `face` field's value came from ("face.display" -> source). */
	TMap<FName, FString> FaceSources;
	/** The overlays merged, in order: each asset's path. */
	TArray<FString> Overlays;
	/**
	 * Legibility shortfalls the overlays cause, "<colour> (<variant>) on <ground> is <r>:1 (needs <n>)
	 * [<overlay path>]": warnings, never rejections (ADR 0046 Contracts).
	 */
	TArray<FString> Warnings;

	/** The colour for a token, or null when this build has no such token. */
	const FLinearColor* Find(FName Token, bool bHighContrast) const;
	/** As Find, for a token the caller knows exists; an unknown one ensures and is magenta. */
	FLinearColor Get(FName Token, bool bHighContrast) const;
};

/**
 * #7636: the interface theme the player picks (Settings > Interface > Theme, saved as
 * UMattekarPlayerSettings' UiStyle: its values are persisted, so they never change meaning). Mattekar is the
 * shipped look; Colorful keeps it and adds meaningful colour (its palette in theme.colorful.json); Classic leans
 * toward retail, drawing retail's own window art from the player's DATs where it can (theme.classic.json).
 */
enum class EAcUiStyle : uint8
{
	Mattekar = 0,
	Colorful = 1,
	Classic = 2,
};

namespace AcUiTheme
{
	/** The interface theme in effect (AcUiPresentation::GetUiStyle). */
	ACBRIDGE_API EAcUiStyle GetStyle();
	/** The theme the ac.Ui.Style console variable forces (a developer's capture switch), unset while it is negative. */
	TOptional<EAcUiStyle> GetForcedStyle();
	/**
	 * #7636: whether themes are offered at all: the picker, its first-run offer and world hint, the Settings row, and
	 * any theme but the shipped look (off, a saved choice is kept and waits). The ac.Ui.Themes console variable: 0
	 * off, 1 on; negative (the default) is AreThemesOnByDefault for this process's install.
	 */
	ACBRIDGE_API bool AreThemesEnabled();
	/**
	 * The default while themes are a work in progress (the release runbook's "Risky features behind a switch"): on
	 * for a build not run from an install (development) and for the test channel, off for beta and stable.
	 */
	bool AreThemesOnByDefault(bool bInstalled, const FString& Channel);

	/** The theme file's `schema` string. */
	inline constexpr const TCHAR* SchemaName = TEXT("mattekar.ui.theme");
	/** The schema version this build reads; mods gate on it (UAcUiThemeLibrary). */
	inline constexpr int32 SchemaVersion = 12;

	/** Every colour token this build knows, in schema order (the `face` group is Refs.Face). */
	ACBRIDGE_API const TArray<FName>& GetTokens();

	/**
	 * Resolve one reference against a palette (name -> sRGB colour). False, with the reason,
	 * for anything outside the grammar or a name the palette lacks.
	 */
	ACBRIDGE_API bool ResolveReference(const FString& Reference, const TMap<FString, FColor>& Palette,
		FLinearColor& OutLinear, FString& OutReason);

	/** Parse a codex_palette.json document into name -> sRGB colour; false with a reason. */
	ACBRIDGE_API bool ParsePalette(const FString& PaletteJson, TMap<FString, FColor>& OutPalette,
		FString& OutError);

	/**
	 * Resolve a theme document (empty: the C++ defaults) against a palette document. Pure: it
	 * reads no file and changes no state. Each rejected value is logged and keeps its default.
	 */
	ACBRIDGE_API TSharedRef<const FAcUiResolvedTheme> Resolve(const FString& ThemeJson,
		const FString& PaletteJson, const FString& Source);

	/**
	 * As Resolve, then each overlay in order (null ones skipped): per token and variant, the last
	 * valid value wins; a value an overlay gets wrong is rejected for that token alone, tagged with
	 * the overlay, and legibility shortfalls with overlays merged are warnings.
	 */
	ACBRIDGE_API TSharedRef<const FAcUiResolvedTheme> Resolve(const FString& ThemeJson,
		const FString& PaletteJson, const FString& Source, TConstArrayView<const UAcUiThemeOverlay*> Overlays);

	/** As Resolve with overlays, with a style document (StyleJson, a partial theme file) read over the theme file first. */
	ACBRIDGE_API TSharedRef<const FAcUiResolvedTheme> Resolve(const FString& ThemeJson,
		const FString& PaletteJson, const FString& Source, TConstArrayView<const UAcUiThemeOverlay*> Overlays,
		const FString& StyleJson, const FString& StyleLabel);

	/**
	 * The theme in effect, loading the shipped files on first use. The reference is valid
	 * until the next Apply or Reload; hold GetShared() across anything that may reload.
	 */
	ACBRIDGE_API const FAcUiResolvedTheme& Get();
	ACBRIDGE_API TSharedRef<const FAcUiResolvedTheme> GetShared();

	/**
	 * Resolve theme.json and codex_palette.json from Content/Mattekar/UI/Theme, with the overlays
	 * the last load point loaded (it loads no asset itself).
	 */
	ACBRIDGE_API TSharedRef<const FAcUiResolvedTheme> LoadFromDisk();
	/** #7636: as LoadFromDisk, for Style rather than the theme in effect (the theme picker's swatches). */
	ACBRIDGE_API TSharedRef<const FAcUiResolvedTheme> LoadFromDisk(EAcUiStyle Style);

	/**
	 * Make a theme current and repaint every registered widget, matching legacy text
	 * colours against the previous snapshot (AcTextStyle::RefreshPresentation).
	 */
	ACBRIDGE_API void Apply(const TSharedRef<const FAcUiResolvedTheme>& Theme);

	/**
	 * Load the overlays (the explicit load point: UAcUiThemeSettings' list, and the session
	 * overlay), then LoadFromDisk and Apply: `ac.Ui theme reload`.
	 */
	ACBRIDGE_API void Reload();

	/** Reload once the engine is up (post-engine-init), unless nothing is painted (a commandlet or server). */
	ACBRIDGE_API void LoadAtStartup();

	/** A theme as JSON: `ac.Ui theme dump`. */
	ACBRIDGE_API TSharedRef<FJsonObject> ToJson(const FAcUiResolvedTheme& Theme);
}
