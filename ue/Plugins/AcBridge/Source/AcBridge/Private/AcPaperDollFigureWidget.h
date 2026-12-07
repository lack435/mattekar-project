#pragma once

#include "Blueprint/UserWidget.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiRichTooltip.h"

#include "AcPaperDollFigureWidget.generated.h"

class UAcInventoryWidget;
class UAcPaperDollPortraitDomain;
class UImage;
class UMaterialInterface;
class UTexture2D;

/**
 * #2914: the Inventory paper doll's figure, standing between the doll's places where retail's does (its viewport
 * and drag mask, layout 0x21000024), the doll's own surface as retail's is (gmPaperDollUI):
 * - the pointer over a body region lights it and shows the worn item there (its tooltip); nothing worn there,
 *   retail's words for the figure;
 * - a click selects that item (the player where nothing is worn); a double-click examines it too;
 * - a drag lifts that item off (an owned item's drag, as from its place);
 * - a drop of armour or clothing wears it (the Inventory's drop, which also shows its verdict here);
 * - in target mode a click targets the player (the targeted use domain picks it on the release).
 * The figure itself is UAcPaperDollPortraitDomain's (a character preview stage's), which also answers which worn
 * item is under the pointer. It never turns: retail's figure faces one way.
 */
UCLASS()
class UAcPaperDollFigureWidget final : public UUserWidget
{
	GENERATED_BODY()

public:
	void SetOwner(UAcInventoryWidget& InOwner) { Owner = &InOwner; }
	/** Shows Figure (the stage's figure material) answered by Source; null takes it off the page. */
	void SetFigure(UMaterialInterface* Figure, UAcPaperDollPortraitDomain* Source);
	/** A figure is on the page now. */
	bool HasFigure() const;
	/** A drag's verdict centred on the figure, Art its mark (None hides it). */
	void ShowVerdict(EAcUiItemSlotDrop Verdict, UTexture2D* Art);
	/** The drag's verdict shown on the figure now (tooling reads it). */
	EAcUiItemSlotDrop GetShownVerdict() const { return ShownVerdict; }
	/** The worn item under the pointer now (0: none, or nothing worn where it is). */
	int64 GetHoveredIid() const { return HoveredIid; }
	/** The figure's size on screen in pixels: the stage's target follows it. */
	FVector2D GetPresentedSize() const;
	/**
	 * Tooling: the pointer rests on the figure at Uv (0..1 across and down), as a hover there does (the region lit,
	 * the item's tooltip): the worn item there (0: nothing worn), its region in OutRegion (0: no part). Unset Uv:
	 * the pointer leaves. False while no figure shows.
	 */
	bool HoverForTooling(const TOptional<FVector2D>& Uv, int64& OutIid, uint32& OutRegion);

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseLeave(const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent,
		UDragDropOperation*& OutOperation) override;
	void NativeOnDragCancelled(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;

private:
	/** The worn item on the region under ScreenPosition (0: nothing worn there), the region in OutRegion (0: no part). */
	int64 PickAt(const FVector2D& ScreenPosition, uint32& OutRegion) const;
	/** The pointer is over Region, where Iid is worn: light it, and let the tooltip and the appraisal queue know. */
	void SetHovered(int64 Iid, uint32 Region);
	FAcUiRichTooltipContent BuildTooltip() const;
	/** Target mode is waiting for a target: the figure's click is the player, picked on its release. */
	bool IsTargetModeArmed() const;

	UPROPERTY(Transient) TObjectPtr<UAcInventoryWidget> Owner = nullptr;
	UPROPERTY(Transient) TObjectPtr<UImage> FigureImage = nullptr;
	UPROPERTY(Transient) TObjectPtr<UImage> VerdictImage = nullptr;
	TWeakObjectPtr<UAcPaperDollPortraitDomain> Source;
	int64 HoveredIid = 0;
	uint32 HoveredRegion = 0;
	/** The worn item the last left press was on: what a drag from it lifts. */
	int64 PressedIid = 0;
	EAcUiItemSlotDrop ShownVerdict = EAcUiItemSlotDrop::None;
	TWeakObjectPtr<UTexture2D> ShownArt;
};
