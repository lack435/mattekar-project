#pragma once

#include "CoreMinimal.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitTypes.h"
#include "Styling/SlateTypes.h"

/**
 * The kit's paint, resolved from the UI theme in one contrast variant (ADR 0046 P3). Pure over
 * the theme in effect: the controls call it on every repaint (a High Contrast, Text Scale or theme
 * change), and the tests call it to check each role's legibility.
 */
class UScrollBox;

/**
 * #8689: which of a skin's scroll bars a list wears: the standard one (ACUI's ridged gold thumb in its blue track), or
 * the chain (its blue thumb on a gold chain), which ACUI gives item lists (a pack, loot, a vendor's and a trade's
 * rows, salvage) and the effects list. Themes without a skin draw both alike.
 */
enum class EAcUiScrollLook : uint8
{
	Standard,
	Chain,
};

namespace AcUiKitStyle
{
	/**
	 * A button role's colours. A fill or edge with zero alpha is not drawn (the Ghost and Icon
	 * roles have no plate at rest). The label colours reach the button's content as its Slate
	 * foreground, so the pointer and the disabled state recolour it with no event of our own.
	 */
	struct FButtonPaint
	{
		FLinearColor Fill = FLinearColor::Transparent;
		FLinearColor HoverFill = FLinearColor::Transparent;
		FLinearColor PressedFill = FLinearColor::Transparent;
		FLinearColor DisabledFill = FLinearColor::Transparent;
		FLinearColor Edge = FLinearColor::Transparent;
		/** Under the pointer and while pressed. */
		FLinearColor HoverEdge = FLinearColor::Transparent;
		FLinearColor DisabledEdge = FLinearColor::Transparent;
		FLinearColor Label = FLinearColor::White;
		/** Under the pointer and while pressed. */
		FLinearColor LabelHovered = FLinearColor::White;
		FLinearColor LabelDisabled = FLinearColor::White;
		/** #7636: the active toggle (ResolveButton's bToggled), which Classic draws pressed. */
		bool bToggled = false;
	};

	/**
	 * A role's paint in one contrast variant of the current theme. Toggled (UAcUiButton::SetToggled)
	 * lights a glyph role (Icon, Compact) on the active-toggle plate: color.accentPlate with a
	 * color.accent edge (color.accentStrong under the pointer) and the label in color.text; the plate
	 * stays under the pointer and darkens while pressed, and a disabled button paints as its role does.
	 * Any other role, or bToggled false, paints exactly as before.
	 */
	FButtonPaint ResolveButton(EAcUiButtonRole Role, bool bHighContrast, bool bToggled = false);

	/** The button style that draws Paint for Role (plates, outlines, padding, label colours). */
	FButtonStyle MakeButtonStyle(const FButtonPaint& Paint, EAcUiButtonRole Role);

	/** Gap between side-by-side buttons: theme `size.buttonGap` when set, else AcUiKitMetrics::ConfirmationButtonGap. */
	float ButtonGap();

	/** Gap between prompt text and its buttons: theme `size.buttonTextGap` when set, else AcUiKitMetrics::ConfirmationButtonGap. */
	float ButtonTextGap();

	/**
	 * Extra bottom padding inside a themed window footer (above SAcUiWindowFrame's 8-unit status padding) so footer
	 * buttons sit clear of a skinned frame's bottom border (ACUI: 10 units -> 14 inside its 4-unit frame; 0 otherwise).
	 */
	float FooterBottomExtra();

	/**
	 * #7687 Classic: a window's title-bar control (its close, its header actions) drawn as retail's: a square bar
	 * button, pressed while toggled or held, its glyph in body text lighting gold under the pointer, centred with no
	 * padding (the button keeps TitleBarControlSize). False, with Style untouched, outside Classic or without the art.
	 */
	bool ApplyClassicTitleBarControl(FButtonStyle& Style, bool bToggled, bool bHighContrast);

	/** A tone's text colour in one contrast variant of the current theme. */
	FLinearColor ToneColor(EAcUiTone Tone, bool bHighContrast);

	/**
	 * A text field's colours (UAcUiTextField, UAcUiTextArea). On a panel, from the control group; on
	 * a vellum page, from the document group (the parenthesised tokens): the well a shade darker than
	 * the page, a rule edge, and the page's link colour while it holds the keyboard.
	 */
	struct FTextFieldPaint
	{
		/** The well the text sits in (control.fieldFill; document.ground toward document.ink). */
		FLinearColor Fill = FLinearColor::Black;
		/** Its 1 px edge at rest, which carries the field's 3:1 against its ground (control.fieldEdge; document.rule). */
		FLinearColor Edge = FLinearColor::White;
		/** Its edge under the pointer: between the rest edge and the focused one. */
		FLinearColor HoverEdge = FLinearColor::White;
		/** Its edge while it holds the keyboard, 2 px (color.accent; document.link). */
		FLinearColor FocusEdge = FLinearColor::White;
		/** Typed text (color.text; document.ink). */
		FLinearColor Text = FLinearColor::White;
		/** The placeholder shown while the field is empty (control.placeholder; document.inkMuted). */
		FLinearColor Placeholder = FLinearColor::White;
		/** The plate behind selected text (color.selection; document.ground toward document.rule). */
		FLinearColor TextSelection = FLinearColor::Black;
	};

	/** #8689: the surface a control paints as: Sheet is Panel under ACUI, else Vellum; any other is itself. */
	EAcUiSurface ResolveSurface(EAcUiSurface Surface);

	FTextFieldPaint ResolveTextField(bool bHighContrast, EAcUiSurface Surface = EAcUiSurface::Panel);

	/** The text box style that draws Paint (the well, its edges, the text and its padding). */
	FEditableTextBoxStyle MakeTextFieldStyle(const FTextFieldPaint& Paint, const FSlateFontInfo& Font);

	/** A segmented tab strip's colours (UAcUiTabStrip, EAcUiTabStripStyle::Segmented). */
	struct FSegmentPaint
	{
		/** The track the segments sit on (button.tabFill) and its hairline (button.edge). */
		FLinearColor Track = FLinearColor::Black;
		FLinearColor TrackEdge = FLinearColor::White;
		/** An idle segment's label (color.textMuted); no plate at rest. */
		FLinearColor Label = FLinearColor::White;
		/** An idle segment's plate under the pointer (color.panelRaised). */
		FLinearColor HoverFill = FLinearColor::Black;
		/** The selected segment: the selection plate (color.selection), 2 px edge (color.selectionEdge). */
		FLinearColor SelectedFill = FLinearColor::Black;
		FLinearColor SelectedEdge = FLinearColor::White;
		/** The selected segment's label (color.text). */
		FLinearColor SelectedLabel = FLinearColor::White;
		/**
		 * An off segment (UAcUiTabStrip::SetTabEnabled): a button's disabled look, the button.disabledFill plate in a
		 * faint button.edge, its label muted (color.textMuted).
		 */
		FLinearColor DisabledFill = FLinearColor::Black;
		FLinearColor DisabledEdge = FLinearColor::White;
		FLinearColor DisabledLabel = FLinearColor::White;
	};

	FSegmentPaint ResolveSegments(bool bHighContrast);

	/** An off segment's plate: the disabled plate, or #7687 Classic's disabled bar button. */
	FSlateBrush MakeSegmentDisabledPlate(const FSegmentPaint& Paint);

	/** The track brush behind a segmented strip's segments. */
	FSlateBrush MakeSegmentTrack(const FSegmentPaint& Paint);

	/**
	 * One segment's plates: none at rest and the raised plate under the pointer, or the
	 * selection plate with its edge when selected.
	 */
	FButtonStyle MakeSegmentStyle(const FSegmentPaint& Paint, bool bSelected);

	/**
	 * A selectable row's plate (UAcUiListRow). Idle: the raised plate (color.panelRaised) in
	 * a 1 px hairline of muted text, which the gold selection edge never shares and which stands
	 * 3:1 against the plate and the ground; the pointer strengthens it and lifts the plate a
	 * little. Selected: the selection plate (color.selection) with a 2 px color.selectionEdge;
	 * the pointer lifts that edge to body text and, in the normal variant only, the plate (in
	 * high contrast the plate holds still: the status colours sit just above 4.5:1 on it).
	 */
	struct FListRowPaint
	{
		FLinearColor Fill = FLinearColor::Black;
		FLinearColor HoverFill = FLinearColor::Black;
		FLinearColor PressedFill = FLinearColor::Black;
		FLinearColor Edge = FLinearColor::White;
		FLinearColor HoverEdge = FLinearColor::White;
		FLinearColor PressedEdge = FLinearColor::White;
		float EdgeWidth = 1.0f;
		/** #7636: the selected row, which Classic draws on retail's selected-row art. */
		bool bSelected = false;
	};

	FListRowPaint ResolveListRow(bool bSelected, bool bHighContrast);

	/** Replace Style's rest, hovered and pressed plates with Paint's (its padding is kept). */
	void ApplyListRowPlates(const FListRowPaint& Paint, FButtonStyle& Style);

	/** A list row's whole style: Paint's plates (disabled: the rest plate) and the row's padding. */
	FButtonStyle MakeListRowStyle(const FListRowPaint& Paint);

	/** A column header's labels (color.textMuted) and the rule under them. */
	FLinearColor ListHeaderLabel(bool bHighContrast);
	FLinearColor ListHeaderRule(bool bHighContrast);

	/**
	 * A check box's colours (UAcUiCheckBox). The box: a dark well (control.checkFill) with a horn
	 * edge that stands 3:1 against the panel; under the pointer it lifts (control.checkHoverFill)
	 * and its edge goes full horn and 2 px. Checked, a check mark sits in it in control.markEdge.
	 * The label is body text in both states.
	 */
	struct FCheckBoxPaint
	{
		FLinearColor BoxFill = FLinearColor::Black;
		FLinearColor BoxEdge = FLinearColor::White;
		FLinearColor BoxHoverFill = FLinearColor::Black;
		FLinearColor BoxHoverEdge = FLinearColor::White;
		FLinearColor Mark = FLinearColor::White;
		FLinearColor Label = FLinearColor::White;
	};

	FCheckBoxPaint ResolveCheckBox(bool bHighContrast);

	/**
	 * The check box style that draws Paint: the box as the check box's background in each pointer
	 * state, and the check mark (the engine's own glyph, tinted) over it when checked. BoxSize sets the
	 * box's side; its corner radius, edges and the mark scale with it.
	 */
	FCheckBoxStyle MakeCheckBoxStyle(const FCheckBoxPaint& Paint, EAcUiCheckBoxSize BoxSize = EAcUiCheckBoxSize::Regular,
		EAcUiCheckBoxLook Look = EAcUiCheckBoxLook::Check);

	/** A check box's box side in units: 16 Regular, 24 Large (AcUiKitMetrics). */
	float CheckBoxBoxSize(EAcUiCheckBoxSize Size);

	/** #8689: the box a Look draws in: the side square, or a toggle's track ToggleWidthShare times as wide. */
	FVector2D CheckBoxBoxExtent(EAcUiCheckBoxSize Size, EAcUiCheckBoxLook Look);

	/**
	 * #8689: the mark a Radio or Toggle look paints over its box (SAcUiCheckBox), which a style's image cannot place: a
	 * radio's dot while checked, a toggle's knob at the left or right. Unset for the Check look and while a skin's
	 * piece draws the whole box.
	 */
	struct FCheckBoxMark
	{
		EAcUiCheckBoxLook Look = EAcUiCheckBoxLook::Check;
		FSlateBrush Dot;
		FLinearColor On = FLinearColor::White;
		FLinearColor Off = FLinearColor::White;
	};
	TOptional<FCheckBoxMark> MakeCheckBoxMark(const FCheckBoxPaint& Paint, EAcUiCheckBoxLook Look);

	/**
	 * Classic's ring round retail's check gem, drawn ClassicCheckRingOutset outside the box: the unchecked gem is dark
	 * and vanishes on a dark ground (the lobby's, #7714). Unset when Classic's check art is not in use.
	 */
	TOptional<FSlateBrush> MakeClassicCheckRing(const FCheckBoxPaint& Paint, EAcUiCheckBoxSize BoxSize, bool bHovered);

	/**
	 * A slider's colours (UAcUiSlider). The track: a dark well (control.trackFill) in a horn edge
	 * (color.accent, 3:1 against the panel), its fill and edge lifted under the pointer; off, the
	 * disabled well (control.trackDisabledFill) in a faint edge. The thumb: horn (color.accent) in a
	 * control.markEdge rim, a little brighter and larger under the pointer; off, muted text with no rim.
	 */
	struct FSliderPaint
	{
		FLinearColor Track = FLinearColor::Black;
		FLinearColor TrackEdge = FLinearColor::White;
		FLinearColor TrackHover = FLinearColor::Black;
		FLinearColor TrackHoverEdge = FLinearColor::White;
		FLinearColor TrackDisabled = FLinearColor::Black;
		FLinearColor TrackDisabledEdge = FLinearColor::White;
		FLinearColor Thumb = FLinearColor::White;
		FLinearColor ThumbHover = FLinearColor::White;
		FLinearColor ThumbEdge = FLinearColor::White;
		FLinearColor ThumbDisabled = FLinearColor::White;
	};

	FSliderPaint ResolveSlider(bool bHighContrast);

	/** The slider style that draws Paint: the track and thumb in each state, at the kit's sizes. */
	FSliderStyle MakeSliderStyle(const FSliderPaint& Paint);

	/**
	 * A list's scroll bar: no track, a rounded thumb in muted text (3:1 against the panel at rest),
	 * full muted text under the pointer, horn while dragged. On a vellum page the same in
	 * document.inkMuted, and document.link while dragged. Use it with ListScrollBarThickness.
	 */
	FScrollBarStyle MakeScrollBarStyle(bool bHighContrast, EAcUiSurface Surface = EAcUiSurface::Panel);

	/** #7636: the scroll bar's width in the theme in effect (retail's 16 in Classic, on a panel; the kit's 6 otherwise). */
	float ScrollBarThickness(EAcUiSurface Surface = EAcUiSurface::Panel);

	/**
	 * Give ScrollBox the kit's scroll bar for Surface: MakeScrollBarStyle's look and ScrollBarThickness's width; on a
	 * panel under a skin, ApplyScrollBarSkin's in Look.
	 */
	void ApplyScrollBar(UScrollBox& ScrollBox, bool bHighContrast, EAcUiSurface Surface = EAcUiSurface::Panel,
		EAcUiScrollLook Look = EAcUiScrollLook::Standard);

	/**
	 * #8689: a scroll bar style whose track, end slots and thumb draw nothing, at the skin's width, for a bar painted
	 * by AcUiSkinScrollBar (UScrollBox, UAcUiTextArea, UAcUiDropdown).
	 */
	FScrollBarStyle MakeSkinScrollBarNoDrawStyle();

	/**
	 * #8689: under a skin with Look's pieces, ScrollBox's bar painted from them at their own density with their glow
	 * (AcUiSkinScrollBar), its style slots drawing nothing, at the skin's width. False, with any earlier watch cleared
	 * and ScrollBox otherwise untouched, without Look's pieces.
	 */
	bool ApplyScrollBarSkin(UScrollBox& ScrollBox, EAcUiScrollLook Look = EAcUiScrollLook::Standard);

	/** A state block's colours (UAcUiStateBlock): its title and short rule by kind, its detail muted. */
	struct FStateBlockPaint
	{
		FLinearColor Title = FLinearColor::White;
		FLinearColor Rule = FLinearColor::White;
		FLinearColor Detail = FLinearColor::White;
	};

	/**
	 * On a vellum page the kinds keep their weight in the document group: Empty in ink under a rule,
	 * Loading in muted ink, Unavailable and Error in the page's link colour (the HUD's warning and
	 * negative colours do not read on vellum); the detail is muted ink.
	 */
	FStateBlockPaint ResolveStateBlock(EAcUiStateKind Kind, bool bHighContrast,
		EAcUiSurface Surface = EAcUiSurface::Panel);

	/** A vellum page's colours (UAcUiPage): its ground and the 1 px rule around it. */
	struct FPagePaint
	{
		FLinearColor Ground = FLinearColor::White;
		FLinearColor Edge = FLinearColor::Black;
	};

	/** Surface: Vellum (the document group) or Sheet (a window's own page; the window's inset under ACUI). */
	FPagePaint ResolvePage(bool bHighContrast, EAcUiSurface Surface = EAcUiSurface::Vellum);

	/** The page's brush: its ground in a 1 px rule edge, slightly rounded. */
	FSlateBrush MakePagePlate(const FPagePaint& Paint);

	/**
	 * A confirmation's prompt (UAcUiConfirmation): the raised plate (color.panelRaised) in a 1 px horn
	 * edge (color.accent), which marks it out from the panel at 3:1, and its question in body text.
	 */
	struct FConfirmationPaint
	{
		FLinearColor Plate = FLinearColor::Black;
		FLinearColor Edge = FLinearColor::White;
		FLinearColor Question = FLinearColor::White;
	};

	FConfirmationPaint ResolveConfirmation(bool bHighContrast);

	/** The prompt's plate brush: Paint's plate and edge, rounded as a button. */
	FSlateBrush MakeConfirmationPlate(const FConfirmationPaint& Paint);

	/**
	 * A level frame (UAcUiLevelFrame), retail's framed level box: the inset plate (color.panelInset) in a
	 * 1 px horn edge (color.accent), "Level" in muted text (color.textMuted) and the number in strong horn
	 * (color.accentStrong). No new token.
	 */
	struct FLevelFramePaint
	{
		FLinearColor Plate = FLinearColor::Black;
		FLinearColor Edge = FLinearColor::White;
		FLinearColor Caption = FLinearColor::White;
		FLinearColor Number = FLinearColor::White;
	};

	FLevelFramePaint ResolveLevelFrame(bool bHighContrast);

	/** The level frame's plate brush: Paint's plate in its edge, square as retail's box. */
	FSlateBrush MakeLevelFramePlate(const FLevelFramePaint& Paint);
	/** Shows Share of Plate's outline, which no opacity of its widget reaches. */
	void FadeEdge(FSlateBrush& Plate, float Share);

	/**
	 * A collapsible section's header (UAcUiSection), drawn as a heading rather than another row (#2532):
	 * its chevron and title in horn (color.accent, the Settings section headings' colour too), its count
	 * in muted text (color.textMuted), and a gilt rule under it in horn at SectionRuleAlpha. They sit on
	 * the panel at rest and on the Ghost button's raised plate under the pointer, and read on both.
	 */
	struct FSectionPaint
	{
		FLinearColor Glyph = FLinearColor::White;
		FLinearColor Title = FLinearColor::White;
		FLinearColor Count = FLinearColor::White;
		FLinearColor Rule = FLinearColor::White;
	};

	FSectionPaint ResolveSection(bool bHighContrast);

	/**
	 * A dropdown (UAcUiDropdown), from its current style Base: the closed box as a Secondary
	 * button with its arrow in the label colour, and the open list on the raised plate.
	 */
	FComboBoxStyle MakeDropdownStyle(const FComboBoxStyle& Base, bool bHighContrast,
		FName FaceFamily = FName(TEXT("drop")), FName ListFamily = FName(TEXT("drop_list")));

	/** #8689: the skin families a drop-down's face (its arrow drawn in), open list frame and list rows draw from. */
	inline const FName DropdownFaceFamily(TEXT("drop"));
	inline const FName DropdownListFamily(TEXT("drop_list"));
	inline const FName DropdownRowFamily(TEXT("drop_row"));
	/** A dropdown's list rows, from Base: the raised plate, lifted under the pointer; the chosen row on the selection plate. */
	FTableRowStyle MakeDropdownRowStyle(const FTableRowStyle& Base, bool bHighContrast,
		FName RowFamily = FName(TEXT("drop_row")));

	/**
	 * A vital meter's colours (UAcUiVitalMeter): the vital's fill (meter.health, meter.stamina or
	 * meter.mana) on a dark track (control.trackFill), in a 1 px edge (control.fieldEdge) that shows
	 * the meter's extent against the panel even when it is empty.
	 */
	struct FVitalMeterPaint
	{
		FLinearColor Fill = FLinearColor::White;
		FLinearColor Track = FLinearColor::Black;
		FLinearColor Edge = FLinearColor::White;
	};

	FVitalMeterPaint ResolveVitalMeter(EAcUiVital Vital, bool bHighContrast);

	/** The meter's style: its track in the edge (the background) and its fill, the kit's meter height. */
	FProgressBarStyle MakeVitalMeterStyle(const FVitalMeterPaint& Paint);

	/** How far something is: the accent on a meter's track, with round ends. */
	FProgressBarStyle MakeProgressStyle(float Height, bool bHighContrast);

	/** What an item slot shows now (UAcUiItemSlot), which decides its paint. */
	struct FItemSlotState
	{
		bool bEmpty = false;
		bool bHovered = false;
		bool bSelected = false;
		bool bOpen = false;
		bool bPending = false;
		/** Set apart by its window's rule (not for the task at hand): its art faded; the pointer still reaches it. */
		bool bDimmed = false;
		bool bLocked = false;
		EAcUiItemSlotCheck Check = EAcUiItemSlotCheck::None;
		EAcUiItemSlotDrop Drop = EAcUiItemSlotDrop::None;
		/** The slot draws art for its Accept, Into or Reject verdict (the kit's wash, ring and arrow step aside). */
		bool bDropArt = false;
	};

	/**
	 * An item slot's paint, all inside its tile (a clear colour is not drawn). An empty slot is a well
	 * (color.panelInset) in a 1 px edge (slot.emptyEdge). Over the art: one wash (slot.rejectScrim for a
	 * refused drop, else slot.acceptWash for an accepted one, else slot.hoverWash under the pointer, never
	 * on an empty or pending slot), then one ring RingWidth inside the tile's edge with a 1 px keyline just
	 * inside it when RingKeyline shows: a refused drop's color.negative, an accepted drop's, a selected
	 * slot's or an open container's color.selectionEdge (the open ring alone), a legal place's (alone). A
	 * pending item's art is faded (ArtAlpha). An insertion bar (color.accent) marks the leading or trailing
	 * edge. The selection-mode mark: hollow (a slot.keyline square in a color.selectionEdge rim) or
	 * checked (color.selectionEdge with a slot.keyline tick and rim). Keyline outlines the count and fills
	 * the marks' discs; Count, Star and Padlock are the count's and the marks' colours. A locked place: empty,
	 * its well and edge dimmed (ItemSlotLockedAlpha) under a padlock in color.textMuted (LockGlyph); filled,
	 * a color.warning ring with its keyline where no drop verdict or selection shows. With verdict art
	 * (bDropArt) an Accept, Into or Reject verdict has no wash (not even the hover's) or arrow, and its ring only in High
	 * Contrast (under the art); otherwise the selected, locked or open ring shows as with no verdict.
	 */
	struct FItemSlotPaint
	{
		FLinearColor Well = FLinearColor::Transparent;
		FLinearColor WellEdge = FLinearColor::Transparent;
		FLinearColor Wash = FLinearColor::Transparent;
		FLinearColor Ring = FLinearColor::Transparent;
		float RingWidth = 0.0f;
		FLinearColor RingKeyline = FLinearColor::Transparent;
		float ArtAlpha = 1.0f;
		FLinearColor InsertBar = FLinearColor::Transparent;
		bool bInsertAfter = false;
		/** An arrow into the container (EAcUiItemSlotDrop::Into), in the ring's colour. */
		bool bIntoArrow = false;
		FLinearColor CheckFill = FLinearColor::Transparent;
		FLinearColor CheckRim = FLinearColor::Transparent;
		FLinearColor CheckTick = FLinearColor::Transparent;
		FLinearColor Keyline = FLinearColor::Black;
		FLinearColor Count = FLinearColor::White;
		FLinearColor Star = FLinearColor::White;
		FLinearColor Padlock = FLinearColor::White;
		/** A locked empty place's padlock, over its dimmed well (clear: none). */
		FLinearColor LockGlyph = FLinearColor::Transparent;
		/** The key label (color.accent, outlined in Keyline). */
		FLinearColor KeyLabel = FLinearColor::White;
		/** A cooldown's scrim (color.panelInset at ItemSlotCooldownScrimAlpha) and its seconds (color.text). */
		FLinearColor CooldownScrim = FLinearColor::Black;
		FLinearColor CooldownText = FLinearColor::White;
		/** The kit's staged mark (no sell-state art): a color.positive wedge edged in Keyline. */
		FLinearColor StagedMark = FLinearColor::White;
		/** The throbber over art still loading (FAcUiItemArt::bLoadingBase): its dots in color.text on Keyline discs. */
		FLinearColor Throbber = FLinearColor::White;
	};

	FItemSlotPaint ResolveItemSlotPaint(const FItemSlotState& State, bool bHighContrast);

	/**
	 * The shell focus edge (ADR 0046 section 6): a shell control that holds the keyboard draws its own
	 * plate's edge 2 px in body text (color.text), which stands 3:1 on every plate and apart from the
	 * gold selection edge (focus runs ahead of selection). Only shell surfaces draw it.
	 */
	FLinearColor ShellFocusEdge(bool bHighContrast);

	/**
	 * Replace Style's rest, hovered and pressed edges with the shell focus edge, keeping each plate's
	 * fill, rounding and the style's padding (a plate with nothing drawn gains a clear rounded one).
	 */
	void ApplyShellFocusEdge(FButtonStyle& Style, bool bHighContrast);

	/**
	 * The shell focus edge as an outline alone (a clear rounded box with a 2 px color.text edge), for a shell control
	 * with no plate of its own (a check box, a slider), drawn ShellFocusOutset outside its bounds.
	 */
	FSlateBrush MakeShellFocusOutline(bool bHighContrast);

	/**
	 * What lies under that outline where a whole row is lit for a gamepad (#10354): the selected row's plate without its
	 * edge.
	 */
	FSlateBrush MakeShellFocusPlate(bool bHighContrast);

	/** A chosen row while the pad is on another control (#10353): under half of the selected row's light. */
	FSlateBrush MakeQuietChoice(bool bHighContrast);
}
