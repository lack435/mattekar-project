#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Kit/AcUiKitStyle.h"
#include "Styling/SlateBrush.h"
#include "Widgets/Input/SButton.h"

/**
 * What an item slot's tile paints (UAcUiItemSlot resolves it from its state and the theme; the Slate
 * slot only draws it). The layer brushes point at textures the UObject slot keeps alive.
 */
struct FAcUiItemSlotSlatePaint
{
	float TileSize = 48.0f;
	float ArtInset = 0.0f;
	bool bEmpty = true;
	/** A list row: the tile at the row's leading end, the states over the whole row. */
	bool bRow = false;
	/** The art in retail's order: backdrop, effect, underlay, base, overlay (NoDrawType where missing). */
	FSlateBrush Layers[5];
	/** The effect layer's size as a multiple of the art's, centred on it (FAcUiItemArt::EffectScale). */
	float EffectScale = 1.0f;
	/** What an empty slot shows in its art's place (retail's slot-type underlay); NoDrawType: the well. */
	FSlateBrush EmptyArt;
	/** A drag verdict's art over the item's (retail's accept ring, drop-in arrow, reject slash); NoDrawType: none. */
	FSlateBrush DropArt;
	/** On a vendor's sell list (UAcUiItemSlot::SetStagedMark): its art over the item's (NoDrawType: the kit's wedge). */
	bool bStagedMark = false;
	FSlateBrush StagedMarkArt;
	bool bMissingBase = false;
	/** The base art is still loading: a turning throbber in its place (the slot repaints itself while it shows). */
	bool bLoadingBase = false;
	/** A flat fill under the art where it has no backdrop texture (clear: none). */
	FLinearColor BackdropColor = FLinearColor::Transparent;
	AcUiKitStyle::FItemSlotPaint Colors;
	/** The key that uses the slot, in its top-left corner (empty: none), filled or empty. */
	FText KeyLabel;
	FSlateFontInfo KeyLabelFont;
	/** A cooldown over the art: the scrim's share from the bottom, or the top (0: none), and its seconds (empty: none). */
	float CooldownRatio = 0.0f;
	bool bCooldownFromTop = false;
	/**
	 * The cooldown's share drawn from GreyLayers on GreyBackdropColor (the art in greys) in place of the scrim,
	 * the rest from Layers (UAcUiItemSlot::SetCooldownGreyed).
	 */
	bool bCooldownGreyed = false;
	FSlateBrush GreyLayers[5];
	FLinearColor GreyBackdropColor = FLinearColor::Transparent;
	FText CooldownText;
	FSlateFontInfo CooldownFont;
	/** The count as it shows (empty: none), in its outlined face. */
	FText CountText;
	/** Keep the value so a constrained tile can shorten it further at paint time. */
	int32 Count = -1;
	FSlateFontInfo CountFont;
	FSlateFontInfo MissingFont;
	bool bFavorite = false;
	bool bProtected = false;
	/** A container's fullness (0 to 1; below 0 none) and its fill. */
	float Fullness = -1.0f;
	FLinearColor FullnessFill = FLinearColor::White;
	FLinearColor FullnessTrack = FLinearColor::Black;
	float CheckSize = 12.0f;
	float MarkSize = 10.0f;
	/** The discs under the favourite and protected marks. */
	FSlateBrush MarkDisc;
};

/**
 * The Slate side of UAcUiItemSlot: a button that draws its tile (FAcUiItemSlotSlatePaint) and hands a
 * double-click and a right-button press to its UObject. An empty slot takes no press at all.
 */
class SAcUiItemSlot : public SButton
{
public:
	void Construct(const SButton::FArguments& InArgs, FPointerEventHandler InDoubleClicked,
		FPointerEventHandler InRightPressed);

	/**
	 * Paint this from now on (a repaint). With RepaintTarget, that ancestor repaints instead of this slot alone, so a
	 * slot its scroll box culls never repaints on its own from the clip it last painted with (UAcUiItemSlot::SetRepaintThrough).
	 */
	void SetPaint(const FAcUiItemSlotSlatePaint& InPaint, SWidget* RepaintTarget = nullptr);
	const FAcUiItemSlotSlatePaint& GetPaint() const { return Paint; }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:
	/** Repaint as SetPaint does: through the repaint target when there is one. */
	void InvalidateTile();
	/** The throbber's step: a repaint, until the art stops loading. */
	EActiveTimerReturnType StepThrobber(double CurrentTime, float DeltaTime);

	FAcUiItemSlotSlatePaint Paint;
	/** SetPaint's repaint target, if any. */
	TWeakPtr<SWidget> RepaintThrough;
	/** The throbber's repaint timer while it shows. */
	TWeakPtr<FActiveTimerHandle> ThrobberTimer;
	FPointerEventHandler DoubleClicked;
	FPointerEventHandler RightPressed;
};
