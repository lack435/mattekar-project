#pragma once

#include "CoreMinimal.h"

/**
 * The kit's sizes, in layout units (ADR 0046 P3). Metric theme tokens are P6; until then the
 * kit reads its radii, paddings and edge widths from here, so they are changed in one place.
 */
namespace AcUiKitMetrics
{
	/** A button plate's corner radius (the frame's close plate too). */
	inline constexpr float ButtonRadius = 3.0f;
	/** A button plate's outline. */
	inline constexpr float ButtonEdgeWidth = 1.0f;
	/** A text button's padding around its label. */
	inline constexpr float ButtonPaddingX = 12.0f;
	inline constexpr float ButtonPaddingY = 4.0f;
	/** An icon button's padding around its glyph (left and right, top, bottom). */
	inline constexpr float IconPaddingX = 7.0f;
	inline constexpr float IconPaddingTop = 0.0f;
	inline constexpr float IconPaddingBottom = 2.0f;
	/** An icon button's glyph size (the Body role on the HUD surface, before Text Scale); a Compact one's too. */
	inline constexpr int32 IconGlyphSize = 17;
	/** #7687 Classic: a window's title-bar control (close, header actions) is a square bar button this size. */
	inline constexpr float TitleBarControlSize = 24.0f;
	/** A Compact button's padding around its glyph (left and right, top, bottom). */
	inline constexpr float CompactPaddingX = 6.0f;
	inline constexpr float CompactPaddingTop = 0.0f;
	inline constexpr float CompactPaddingBottom = 1.0f;
	/** A Swatch button's ring around its colour (the plate shows only there). */
	inline constexpr float SwatchInset = 2.0f;

	/** A hovered plate's fill brightness and a pressed plate's, as a multiple of its fill. */
	inline constexpr float HoverFillScale = 1.45f;
	inline constexpr float PressedFillScale = 0.80f;
	/** A hovered or pressed outline's opacity, and a disabled one's, as a multiple of its edge. */
	inline constexpr float HoverEdgeScale = 1.6f;
	inline constexpr float DisabledEdgeScale = 0.35f;
	/** The raised plate under the pointer on a Ghost or Icon button, darkened while pressed. */
	inline constexpr float GhostPressedScale = 0.85f;

	/** A text field's edge at rest, and while it holds the keyboard (color.accent). */
	inline constexpr float FieldEdgeWidth = 1.0f;
	inline constexpr float FieldFocusEdgeWidth = 2.0f;
	/** How far a hovered field's edge moves from its rest colour toward the focused one (0 to 1). */
	inline constexpr float FieldHoverEdgeMix = 0.5f;
	/** A text field's padding around its text (and its placeholder). */
	inline constexpr float FieldPaddingX = 10.0f;
	inline constexpr float FieldPaddingY = 6.0f;
	/** The gap between a stepper's field and each of its buttons. */
	inline constexpr float StepperGap = 2.0f;
	/** The same gap when a skin draws the stepper: its arrows and field each carry a frame. */
	inline constexpr float StepperSkinGap = 4.0f;
	/**
	 * A field on a vellum page: how far its well moves from the page's ground toward its ink (a
	 * shade darker than the page), and how far the plate behind selected text moves toward the
	 * page's rule (0 to 1). Ink holds 4.5:1 on both (Mattekar.UI.Theme.Legibility).
	 */
	inline constexpr float VellumWellInkMix = 0.05f;
	inline constexpr float VellumSelectionRuleMix = 0.35f;

	/** A vellum page (UAcUiPage): its corner radius, its 1 px edge, and its padding around what it holds. */
	inline constexpr float PageRadius = 2.0f;
	inline constexpr float PageEdgeWidth = 1.0f;
	inline constexpr float PagePaddingX = 12.0f;
	inline constexpr float PagePaddingY = 10.0f;
	/** A rule across a page, between its parts. */
	inline constexpr float PageRuleHeight = 1.0f;
	/**
	 * Prose on a page (the Lore role, before Text Scale): the prose face sets smaller than the
	 * functional face at one size, so a page's prose is a step up to read beside its captions.
	 */
	inline constexpr int32 PageProseSize = 13;

	/**
	 * A page tab's padding around its label (left and right, top), and the gap after it. A strip
	 * short of room compresses both (TabCompactPaddingX, TabCompactSpacing), then wraps whole tabs
	 * onto more lines (Kit/SAcUiTabRow.h).
	 */
	inline constexpr float TabPaddingX = 10.0f;
	inline constexpr float TabCompactPaddingX = 4.0f;
	inline constexpr float TabPaddingTop = 4.0f;
	inline constexpr float TabSpacing = 4.0f;
	inline constexpr float TabCompactSpacing = 2.0f;
	/**
	 * #8689: Skinned page tabs try 16 per side, then TabPaddingX, then the minimum clear of the bevel.
	 * Symmetric vertical padding centres labels and keeps descenders clear of tab_line across text scales.
	 */
	inline constexpr float SkinTabPaddingX = 16.0f;
	inline constexpr float SkinTabCompactPaddingX = 5.0f;
	inline constexpr float SkinTabPaddingY = 7.0f;

	/** A selected plate's edge (color.selectionEdge), as on selected rows. */
	inline constexpr float SelectedEdgeWidth = 2.0f;
	/** A segment's padding around its label, and the track's around the segments. */
	inline constexpr float SegmentPaddingX = 12.0f;
	inline constexpr float SegmentPaddingY = 3.0f;
	inline constexpr float SegmentTrackPadding = 2.0f;

	/**
	 * A list row's plate: its corner radius, an idle
	 * row's 1 px hairline (a selected row's edge is SelectedEdgeWidth), and how far the plate
	 * brightens under the pointer and darkens while pressed (a multiple of its fill).
	 */
	inline constexpr float ListRowRadius = 2.0f;
	inline constexpr float ListRowEdgeWidth = 1.0f;
	inline constexpr float ListRowHoverScale = 1.15f;
	inline constexpr float ListRowPressedScale = 0.8f;
	/** An idle row's hairline, in muted text at this opacity: at rest, under the pointer, pressed. */
	inline constexpr float ListRowEdgeAlpha = 0.7f;
	inline constexpr float ListRowHoverEdgeAlpha = 0.85f;
	inline constexpr float ListRowPressedEdgeAlpha = 0.8f;
	/** A list row's padding around its cells, and the gap between two columns. */
	inline constexpr float ListRowPaddingX = 8.0f;
	inline constexpr float ListRowPaddingY = 3.0f;
	inline constexpr float ListColumnGap = 8.0f;
	/** A list row's button content padding (SButton's own default, set explicitly so a head rule can reach past it). */
	inline constexpr float ListRowButtonPaddingX = 4.0f;
	inline constexpr float ListRowButtonPaddingY = 2.0f;
	/** A list's scroll bar (and its gutter while the list scrolls). */
	inline constexpr float ListScrollBarThickness = 6.0f;
	/**
	 * #8689: how far a list framed in ACUI's list_box sets its rows, bar and head row in from the box's edge (2 u
	 * clears the frame's 1.25..1.875 u gold rim on all four sides).
	 */
	inline constexpr float ListBoxContentInset = 2.0f;
	/** An icon cell's icon (square), which Text Scale leaves alone. */
	inline constexpr float ListIconSize = 24.0f;
	/** An item cell's tile (square): retail's item art at its own size, which Text Scale leaves alone. */
	inline constexpr int32 ListItemTileSize = 32;
	/** A currency's icon after its amount (square; Text Scale leaves it alone), and the gap before it. */
	inline constexpr float CurrencyIconSize = 16.0f;
	inline constexpr float CurrencyIconGap = 3.0f;
	/** A level frame (UAcUiLevelFrame): its horn edge, its padding and narrowest width by size, so 1 and 275 frame alike. */
	inline constexpr float LevelFrameEdgeWidth = 1.0f;
	inline constexpr float LevelFramePaddingX = 6.0f;
	inline constexpr float LevelFramePaddingY = 2.0f;
	inline constexpr float LevelFrameMinWidth = 46.0f;
	inline constexpr float LevelFrameCompactPaddingX = 5.0f;
	inline constexpr float LevelFrameCompactPaddingY = 1.0f;
	inline constexpr float LevelFrameCompactMinWidth = 36.0f;
	inline constexpr float LevelFrameLargePaddingX = 10.0f;
	inline constexpr float LevelFrameLargePaddingY = 6.0f;
	inline constexpr float LevelFrameLargeMinWidth = 104.0f;
	/**
	 * A Large frame's number against the title face's size, by its digits: one or two fill the box, three are a little
	 * smaller, a grouped four or more smaller again. The box keeps the tallest's height, so a level-up never resizes it.
	 */
	inline constexpr float LevelFrameLargeNumberScaleShort = 2.2f;
	inline constexpr float LevelFrameLargeNumberScaleThree = 1.9f;
	inline constexpr float LevelFrameLargeNumberScaleLong = 1.5f;
	/** A column header's rule under its labels, in muted text at this opacity. */
	inline constexpr float ListHeaderRuleHeight = 1.0f;
	inline constexpr float ListHeaderRuleAlpha = 0.6f;
	inline constexpr float ListHeaderRuleGap = 3.0f;

	/** A check box's box (square), its corner radius and edges, and the gap before its label. */
	inline constexpr float CheckBoxSize = 16.0f;
	inline constexpr float CheckBoxRadius = 3.0f;
	inline constexpr float CheckBoxEdgeWidth = 1.0f;
	inline constexpr float CheckBoxHoverEdgeWidth = 2.0f;
	inline constexpr float CheckBoxLabelGap = 6.0f;
	/**
	 * A Large check box's box (EAcUiCheckBoxSize::Large, #2466): about a Settings stepper arrow's height. Its
	 * radius and edges scale with it (CheckBoxLargeSize / CheckBoxSize); the label gap stays.
	 */
	inline constexpr float CheckBoxLargeSize = 24.0f;
	/**
	 * #8689: a toggle's track is this many times as wide as the box is tall (ACUI's is 40 by 22), its knob a circle
	 * ToggleKnobInset inside the track; a radio's dot is RadioDotShare of the box.
	 */
	inline constexpr float ToggleWidthShare = 1.8f;
	inline constexpr float ToggleKnobInset = 3.0f;
	inline constexpr float RadioDotShare = 0.5f;
	/** A box's edge at rest: the horn at this opacity (at least 3:1 against the panel). */
	inline constexpr float CheckBoxEdgeAlpha = 0.7f;
	/** #7714 Classic: the ring round retail's dark check gem at rest, the horn at this opacity (its hover is full). */
	inline constexpr float ClassicCheckRingAlpha = 0.85f;
	/** #7714 Classic: how far outside the gem the ring sits, so the gem's art never covers it. */
	inline constexpr float ClassicCheckRingOutset = 1.5f;

	/**
	 * A slider (UAcUiSlider): its track's thickness and corner radius, its thumb at rest and under the pointer, and
	 * its edges' opacity of the horn (the track's at rest, under the pointer and off; at rest it stands 3:1 on the panel).
	 */
	inline constexpr float SliderTrackThickness = 6.0f;
	inline constexpr float SliderTrackRadius = 3.0f;
	inline constexpr float SliderTrackBrushSize = 8.0f;
	inline constexpr float SliderThumbWidth = 18.0f;
	inline constexpr float SliderThumbHeight = 24.0f;
	inline constexpr float SliderThumbHoverGrowth = 2.0f;
	inline constexpr float SliderThumbRadius = 4.0f;
	inline constexpr float SliderEdgeWidth = 1.0f;
	inline constexpr float SliderTrackEdgeAlpha = 0.55f;
	inline constexpr float SliderTrackHoverEdgeAlpha = 0.9f;
	inline constexpr float SliderTrackDisabledEdgeAlpha = 0.2f;
	/** A hovered track's fill and a hovered thumb's, as a multiple of their rest fills. */
	inline constexpr float SliderTrackHoverScale = 1.35f;
	inline constexpr float SliderThumbHoverScale = 1.15f;

	/** A list row's note (UAcUiListRow::SetNote): the gap before it, and its bar. */
	inline constexpr float ListNoteGap = 12.0f;
	inline constexpr float ListNoteBarWidth = 72.0f;
	inline constexpr float ListNoteBarHeight = 7.0f;

	/** A vital meter (UAcUiVitalMeter): its height, corner radius and 1 px edge; the fill sits inside the edge. */
	inline constexpr float VitalMeterHeight = 6.0f;
	inline constexpr float VitalMeterRadius = 1.0f;
	inline constexpr float VitalMeterEdgeWidth = 1.0f;

	/** A state block: its padding, the short rule over its title, and the gaps between its lines. */
	inline constexpr float StateBlockPaddingX = 16.0f;
	inline constexpr float StateBlockPaddingY = 28.0f;
	inline constexpr float StateBlockRuleWidth = 28.0f;
	inline constexpr float StateBlockRuleHeight = 2.0f;
	inline constexpr float StateBlockLineGap = 6.0f;
	inline constexpr float StateBlockActionGap = 12.0f;

	/** A confirmation's prompt: its padding, and the gaps before and between its buttons. */
	// Dropdown (UAcUiDropdown): the closed box's padding around its shown choice, and each row's.
	inline constexpr float DropdownPaddingX = 4.0f;
	inline constexpr float DropdownPaddingY = 0.0f;
	inline constexpr float DropdownRowPaddingX = 4.0f;
	inline constexpr float DropdownRowPaddingY = 2.0f;
	inline constexpr float DropdownMenuPadding = 2.0f;
	/** #8689: room kept clear for the arrow a skin draws into a dropdown's face, past the token arrow's own. */
	inline constexpr float DropdownSkinArrowRoom = 12.0f;

	// Rich tooltip (UAcUiRichTooltip): the title's size before Text Scale, the width bounds (they
	// grow with Text Scale, as the plain tooltip's do), the gaps, and the rule's strength.
	inline constexpr int32 RichTooltipTitleSize = 13;
	inline constexpr float RichTooltipMinWidth = 220.0f;
	inline constexpr float RichTooltipMaxWidth = 360.0f;
	inline constexpr float RichTooltipLineGap = 1.0f;
	inline constexpr float RichTooltipSectionGap = 6.0f;
	inline constexpr float RichTooltipColumnGap = 16.0f;
	inline constexpr float RichTooltipRuleAlpha = 0.35f;
	/** A row icon's side before Text Scale, and the gap after it. */
	inline constexpr float RichTooltipIconSize = 14.0f;
	inline constexpr float RichTooltipIconGap = 4.0f;
	/** A Badges line's glyph: the line says it in pictures alone, so larger than a row's icon (portal badges). */
	inline constexpr float RichTooltipBadgeSize = 20.0f;
	/** The space between a two-column tooltip's columns (after a column break). */
	inline constexpr float RichTooltipColumnSpacing = 20.0f;

	/**
	 * A collapsible section (UAcUiSection): its header's chevron (square, before Text Scale), the
	 * gaps after the chevron and before the count, the rule under the header (the gap above it, its
	 * thickness and its opacity: stronger than a list row's edge, button.edge, so it reads as a
	 * heading's rule, #2532), and the gap between the rule and the content.
	 */
	inline constexpr float SectionGlyphSize = 10.0f;
	inline constexpr float SectionGlyphGap = 6.0f;
	inline constexpr float SectionCountGap = 6.0f;
	inline constexpr float SectionRuleGap = 1.0f;
	inline constexpr float SectionRuleThickness = 1.0f;
	inline constexpr float SectionRuleAlpha = 0.9f;
	inline constexpr float SectionContentGap = 2.0f;

	inline constexpr float ConfirmationPaddingX = 10.0f;
	inline constexpr float ConfirmationPaddingY = 6.0f;
	inline constexpr float ConfirmationButtonGap = 8.0f;

	/**
	 * An item slot (UAcUiItemSlot), all inside its tile: a selected, open or dropped-on slot's ring is
	 * SelectedEdgeWidth, with a 1 px keyline just inside it; a legal place's ring is 2 px with no keyline
	 * (1 px was lost over an empty slot's own 1 px edge); an insertion bar is 2 px; an empty slot's edge
	 * 1 px. A pending item's art shows at this opacity. The count, the
	 * marks and the check mark sit this far in from the tile's edge (clear of the ring and its keyline).
	 */
	inline constexpr float ItemSlotKeylineWidth = 1.0f;
	inline constexpr float ItemSlotLegalRingWidth = 2.0f;
	inline constexpr float ItemSlotInsertBarWidth = 2.0f;
	inline constexpr float ItemSlotEmptyEdgeWidth = 1.0f;
	inline constexpr float ItemSlotPendingArtAlpha = 0.45f;
	/** A dimmed item's art (UAcUiItemSlot::SetDimmed): the pending fade. */
	inline constexpr float ItemSlotDimmedArtAlpha = ItemSlotPendingArtAlpha;
	/**
	 * A desaturated item's art (UAcUiItemSlot::SetDesaturated, #2408: an inactive effect pin), and a greyed
	 * cooldown's spent band (SetCooldownGreyed, #2486: a pin's drain), one look for both: mixed this far
	 * toward its own luminance (a trace of its hue stays), then its colour multiplied by the shade (a light
	 * darkening, far lighter than the cooldown scrim; it stays opaque, so the dark ground does not swallow it).
	 */
	inline constexpr float ItemSlotDesaturation = 0.9f;
	inline constexpr float ItemSlotDesaturatedShade = 0.8f;
	/** A locked empty place's well and edge show at this opacity, under its padlock (a share of the tile). */
	inline constexpr float ItemSlotLockedAlpha = 0.5f;
	inline constexpr float ItemSlotLockGlyphShare = 0.5f;
	inline constexpr float ItemSlotCornerInset = 3.0f;
	/** The kit's staged mark (no sell-state art): a corner wedge this share of the art's side. */
	inline constexpr float ItemSlotStagedWedgeShare = 0.34f;
	/**
	 * #8221: the cantrip marks. An unexamined item's dashed edge (its width, dash and gap), and a tier's glow: its reach
	 * up the art and its opacity at the art's foot, holding most of it through the lower half and gone at the top, so
	 * the tier's colour takes over the type backdrop (an armour's blue would otherwise read as Major).
	 */
	inline constexpr float ItemSlotLootEdgeWidth = 1.0f;
	inline constexpr float ItemSlotLootDash = 3.0f;
	inline constexpr float ItemSlotLootGap = 2.0f;
	inline constexpr float ItemSlotLootGlowReach = 1.0f;
	inline constexpr float ItemSlotLootGlowAlpha = 0.9f;
	/**
	 * The throbber over art still loading: ItemSlotThrobberDots dots on a ring this share of the art's side across,
	 * the lit one stepping on every ItemSlotThrobberStepSeconds with a fading tail behind it.
	 */
	inline constexpr int32 ItemSlotThrobberDots = 8;
	inline constexpr float ItemSlotThrobberRingShare = 0.44f;
	inline constexpr float ItemSlotThrobberDotShare = 0.1f;
	inline constexpr float ItemSlotThrobberStepSeconds = 0.1f;
	/** A hollow check mark's fill: the keyline at this opacity, so the art shows faintly through it. */
	inline constexpr float ItemSlotHollowCheckAlpha = 0.6f;
	/** The count's size (the Badge role on the HUD surface, before Text Scale). */
	inline constexpr int32 ItemSlotCountSize = 10;
	/** The key label's face (UAcUiItemSlot::SetKeyLabel), before it shrinks to fit the tile. */
	inline constexpr int32 ItemSlotKeyLabelSize = 10;
	/** A cooldown's seconds, and the scrim's opacity over the art (UAcUiItemSlot::SetCooldown). */
	inline constexpr int32 ItemSlotCooldownSize = 14;
	inline constexpr float ItemSlotCooldownScrimAlpha = 0.78f;
	/**
	 * The fullness meter (a pack's capacity, an item's units) where retail's item slot puts its
	 * CapacityBar and StructureBar (layout 0x21000037): 5 x 30 at (26, 1) on the 32 px art, so it scales
	 * with the art (a Large tile's is 10 x 60). The rectangle, keyline included, relative to the art's
	 * top-left; right to left it mirrors to (1, 1).
	 */
	struct FItemSlotFullnessRect
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Width = 0.0f;
		float Height = 0.0f;
	};
	inline constexpr float ItemSlotFullnessArt = 32.0f;
	inline constexpr float ItemSlotFullnessLeft = 26.0f;
	inline constexpr float ItemSlotFullnessTop = 1.0f;
	inline constexpr float ItemSlotFullnessWidth = 5.0f;
	inline constexpr float ItemSlotFullnessHeight = 30.0f;
	inline FItemSlotFullnessRect ItemSlotFullnessRect(float ArtSide, bool bRightToLeft)
	{
		const float Scale = ArtSide / ItemSlotFullnessArt;
		FItemSlotFullnessRect Rect;
		Rect.Width = ItemSlotFullnessWidth * Scale;
		Rect.Height = ItemSlotFullnessHeight * Scale;
		Rect.X = (bRightToLeft ? ItemSlotFullnessArt - ItemSlotFullnessLeft - ItemSlotFullnessWidth : ItemSlotFullnessLeft) * Scale;
		Rect.Y = ItemSlotFullnessTop * Scale;
		return Rect;
	}
	/** The gap between a row's tile and its label. */
	inline constexpr float ItemSlotLabelGap = 8.0f;
	/** The selection-mode mark's side, and the favourite and protected discs', by the tile's side. */
	inline constexpr float ItemSlotCheckSize(int32 Tile) { return Tile <= 36 ? 10.0f : Tile <= 48 ? 12.0f : 14.0f; }
	inline constexpr float ItemSlotMarkSize(int32 Tile) { return Tile <= 36 ? 9.0f : Tile <= 48 ? 10.0f : 12.0f; }
	/** A shell control's keyboard focus edge (UAcUiButton::SetShellFocusable): 2 px color.text. */
	inline constexpr float ShellFocusEdgeWidth = 2.0f;
	/**
	 * How far a shell-focusable check box's or slider's focus edge sits outside its own bounds (it has no plate of its
	 * own to edge), so the edge clears the box and the thumb.
	 */
	inline constexpr float ShellFocusOutset = 3.0f;
	inline constexpr float ShellFocusOutsetRadius = 4.0f;
	/** A shell-focusable glyph button's glyph (a choice stepper's arrows), at the shell's text size. */
	inline constexpr int32 ShellGlyphSize = 18;
	/** As ShellGlyphSize on the Settings surface (UAcUiButton::SetShellFocusable's density, #2397). */
	inline constexpr int32 SettingsGlyphSize = 15;
	/** A shell-focusable word button's padding around its label (the shell's larger plate). */
	inline constexpr float ShellButtonPaddingX = 14.0f;
	inline constexpr float ShellButtonPaddingY = 8.0f;
	/**
	 * A shell-focusable page tab's inset under its selected rule (UAcUiTabStrip::SetShellFocusable), so
	 * the focus edge, drawn inside the tab's plate, clears the rule.
	 */
	inline constexpr float ShellTabPaddingBottom = 4.0f;
}
