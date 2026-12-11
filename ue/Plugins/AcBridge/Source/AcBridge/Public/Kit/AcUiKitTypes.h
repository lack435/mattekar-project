#pragma once

#include "CoreMinimal.h"
#include "Types/SlateEnums.h"

#include "AcUiKitTypes.generated.h"

/**
 * ADR 0046 P3 kit: what a kit control carries back to its window when it is used. A pooled row
 * or a repeated button is named by its slot; the payload says what it stands for (Key names the
 * action, Id the data it acts on, Aux and Text anything else the window needs).
 *
 * Stable (ADR 0046 Contracts: its reflected surface changes only additively).
 */
USTRUCT(BlueprintType)
struct FAcUiPayload
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FName Key;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	int64 Id = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	int32 Aux = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	FString Text;
};

/** What a kit button is for, which decides its paint (ADR 0046 P3 section 4). */
UENUM(BlueprintType)
enum class EAcUiButtonRole : uint8
{
	/** An ordinary action: the button plate with a hairline. */
	Secondary,
	/** The window's affirmative action: a horn plate with a horn edge. */
	Primary,
	/** An action that destroys or gives something up: a dark red plate with a red edge. */
	Destructive,
	/** A quiet action: no plate at rest, the raised plate under the pointer. */
	Ghost,
	/** A glyph-only control (the frame's close): as Ghost, with a muted glyph. Needs an accessible label. */
	Icon,
	/**
	 * A small nudge control (a stepper's - and +): the compact plate (button.compactFill) with a
	 * hairline, tight around its glyph. It reads as a button on a panel and on a vellum page.
	 */
	Compact,
	/**
	 * A colour to pick (#2156: the character creator's swatches and shade stops): no label, its content is
	 * the colour, inset by a thin ring that is the button.edge hairline at rest and a solid color.accent ring
	 * when toggled (the colour chosen). Needs an accessible label, as a glyph does.
	 */
	Swatch,
};

/**
 * What a kit control is drawn on, which decides its paint (ADR 0046 section 3).
 */
UENUM(BlueprintType)
enum class EAcUiSurface : uint8
{
	/** A dark window or HUD panel: the color, button and control groups. */
	Panel,
	/** A vellum page (UAcUiPage): the document group, ink on vellum. */
	Vellum,
};

/** The meaning a line of status text carries, which decides its colour. */
UENUM(BlueprintType)
enum class EAcUiTone : uint8
{
	/** Body text (color.text). */
	Normal,
	/** Secondary information: counts, hints (color.textMuted). */
	Muted,
	/** Something succeeded or is available (color.positive). */
	Positive,
	/** Something needs attention: unavailable, incomplete (color.warning). */
	Warning,
	/** Something failed or was refused (color.negative). */
	Negative,
	/** Selected or in force: an active spell (color.accent, the horn gold of ADR 0046 section 3). */
	Accent,
};

/** What a kit text field is for (ADR 0046 P3 section 4). */
UENUM(BlueprintType)
enum class EAcUiTextFieldRole : uint8
{
	/** Free text: a name, a note, a chat line. */
	Entry,
	/**
	 * A filter over what the window lists. The window's search key (ui.window_search, Ctrl+F by
	 * default) focuses the first one shown, unless the window decides that itself.
	 */
	Search,
	/** A whole number: typed characters other than digits are refused, and it is right-aligned. */
	Numeric,
};

/** What a kit stepper steps (UAcUiStepper::SetMode). */
UENUM(BlueprintType)
enum class EAcUiStepperMode : uint8
{
	/** A whole number between two bounds, in a Numeric text field between "-" and "+". */
	Numeric,
	/**
	 * One of a list the window owns (a heritage, a hair colour): its name between "<" and ">". The
	 * arrows only ask the window to move (OnStepRequested); the window sets what it shows.
	 */
	Choice,
};

/** How a kit tab strip draws its tabs (ADR 0046 P3 section 5). */
UENUM(BlueprintType)
enum class EAcUiTabStripStyle : uint8
{
	/** Page tabs: labels in the display face, the selected one in horn over a 2 px rule. */
	Tabs,
	/**
	 * A segmented choice (a filter, a mode): joined segments on one track, the selected one on
	 * the selection plate with its 2 px edge.
	 */
	Segmented,
};

/** A kit level frame's size (UAcUiLevelFrame::SetFrameSize). */
UENUM(BlueprintType)
enum class EAcUiLevelFrameSize : uint8
{
	/** The target frame's header: the number in the title face. */
	Regular,
	/** A tooltip's title line: the number in the heading face, tighter padding. */
	Compact,
	/** A page's header (the Character sheet's): the number half again the title face, roomier padding. */
	Large,
};

/** A kit check box's box size (UAcUiCheckBox::SetBoxSize); Text Scale leaves both alone. */
UENUM(BlueprintType)
enum class EAcUiCheckBoxSize : uint8
{
	/** 16 units: a window's filters and options, beside their own label. */
	Regular,
	/** 24 units, its corners, edges and check mark scaled with it: a settings row beside its stepper arrows. */
	Large,
};

/** Which vital a meter shows (UAcUiVitalMeter), which decides its fill (the meter group). */
UENUM(BlueprintType)
enum class EAcUiVital : uint8
{
	/** meter.health */
	Health,
	/** meter.stamina */
	Stamina,
	/** meter.mana */
	Mana,
};

/** What a list row's column shows (UAcUiListRow). */
UENUM(BlueprintType)
enum class EAcUiCellKind : uint8
{
	/** A line of text in the functional face (a name, a school). */
	Text,
	/** A number or a time, in the functional face; align it right so the digits line up. */
	Number,
	/** An icon (SetCellIcon), drawn at the kit's icon size; it has no text. */
	Icon,
	/**
	 * An amount of money (SetCellCurrency): the grouped number, right-aligned, with its currency's
	 * icon after it. SetCellText shows text there instead (a reason the row has no price), no icon.
	 */
	Currency,
	/**
	 * An item (SetCellItem): its art on a kit item slot at the list's item size (32), with its
	 * favourite and protected marks. The slot takes no pointer: the row keeps every press.
	 */
	Item,
};

/**
 * One column of a list row (UAcUiListRow), shared by its header (MakeHeader) and by any plain row
 * container that lines up under the same header (UAcUiListRow::ColumnWidth).
 */
USTRUCT(BlueprintType)
struct FAcUiListColumn
{
	GENERATED_BODY()

	/**
	 * A fixed width in layout units. A text or number column's grows with Text Scale, so its
	 * words keep their room; an icon column's does not. Zero: the column shares the width the
	 * fixed columns leave, by FillWeight.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	float FixedWidth = 0.0f;

	/** A shared column's share of the width the fixed columns leave (ignored with a FixedWidth). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	float FillWeight = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	TEnumAsByte<EHorizontalAlignment> Align = HAlign_Left;

	/** Text too long for the column ends in an ellipsis (else it is cut off at the column's edge). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	bool bEllipsis = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mattekar|Kit")
	EAcUiCellKind Kind = EAcUiCellKind::Text;
};

/**
 * Whether a kit confirmation holds the keyboard while it asks (UAcUiConfirmation; ADR 0046 section 6).
 */
UENUM(BlueprintType)
enum class EAcUiClaim : uint8
{
	/**
	 * A Confirmation claim: the prompt takes the keyboard (not while the player is typing), Enter
	 * confirms, Escape dismisses it before anything else, and every other key reaches the game.
	 */
	Confirmation,
	/**
	 * No claim: only a click answers it, and Enter still opens chat (an incoming invite). Escape
	 * still dismisses it before its window closes.
	 */
	None,
};

/** What a state block says about the list or page it stands in for (UAcUiStateBlock). */
UENUM(BlueprintType)
enum class EAcUiStateKind : uint8
{
	/** Nothing to show yet, or nothing matches: a plain title and a hint. */
	Empty,
	/** Waiting for the game to send what goes here: a muted title. */
	Loading,
	/** It cannot be shown now (not connected, not allowed): a warning title. */
	Unavailable,
	/** Something went wrong: a negative title. */
	Error,
};
