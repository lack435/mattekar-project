#pragma once

#include "AcRetailTooltipDisplay.h"
#include "Blueprint/UserWidget.h"
#include "Math/IntRect.h"
#include "Styling/SlateBrush.h"
#include "Templates/SharedPointer.h"
#include "AcInventoryRetailSurface.generated.h"

class IAcOriginalViewRetailWindow;
class UAcInventoryWidget;
class UBorder;
class UCanvasPanel;
class UImage;
class UAcPaperDollPortraitDomain;
class UTextureRenderTarget2D;

/** What a retail Inventory slot holds, as the surface's input needs it. */
struct FAcInventoryRetailSlotTarget
{
	enum class EKind : uint8
	{
		None,
		Grid,
		MainPack,
		SidePack,
		Doll,
		DollFigure,
	};
	EKind Kind = EKind::None;
	/** The slot's list and its place in it. */
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	/** The item in the slot; 0 for an empty slot. */
	int64 Iid = 0;
	/** The doll place (AcInventoryHelpers::DollSlots order) of a doll slot. */
	int32 DollIndex = INDEX_NONE;
	/** The click-map region under the figure button, zero over blank space. */
	uint32 DollRegion = 0;
};

/**
 * Original View's retail Inventory (layout 0x21000023) at one texel per screen pixel, with the native
 * window's input. The pointer drives retail's own model in the core (hover and press states, the
 * scrollbars, the wheel; re/wire/ui-input.md); a press on a slot acts as retail's does (an item is
 * selected, a pack opens) through the UAcInventoryWidget action its native tile takes, and a drag shows
 * retail's marks on the source and on the slot under the pointer. The title bar is the window's drag handle. A slot
 * the pointer rests on shows retail's tooltip (its item's name, or "N <plural>" for a stack; re/wire/ui-tooltips.md).
 */
UCLASS(NotBlueprintable)
class UAcInventoryRetailSurface final : public UUserWidget
{
	GENERATED_BODY()

public:
	void Bind(UAcInventoryWidget& InOwner, TSharedPtr<IAcOriginalViewRetailWindow> InWindow);
	/** The items an item list's slots hold, in slot order (0 for an empty slot). */
	void SetSlotItems(uint32 ListId, const TArray<int64>& Iids) { SlotItems.Add(ListId, Iids); }
	/** Shows the window's current drawing at one texel per pixel and places the title handle. */
	void Present();
	/** The window's size in Slate units as last presented. */
	FVector2D GetPresentedSize() const { return PresentedSize; }
	UWidget* GetTitleHandle() const;
	/** The slot under a screen point, for input and tests. */
	FAcInventoryRetailSlotTarget FindTargetAt(const FVector2D& ScreenPosition) const;
	/** The paper doll's figure, drawn 1:1 over Viewport (window pixels); null: none. */
	void SetDollFigure(UTextureRenderTarget2D* Figure, const FIntRect& Viewport, UAcPaperDollPortraitDomain* Source);
#if WITH_DEV_AUTOMATION_TESTS
	const UTextureRenderTarget2D* GetDollFigureForAudit() const { return DollFigure.Get(); }
#endif

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	void NativeConstruct() override;
	void NativeDestruct() override;
	int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;
	FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseLeave(const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	void NativeOnDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent,
		UDragDropOperation*& OutOperation) override;
	bool NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;
	void NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation) override;
	bool NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
		UDragDropOperation* InOperation) override;

private:
	friend struct FAcInventoryRetailSurfaceTestAccess;
	friend class FAcRetailUiCrawl;

	/** The window pixel at a screen point, inside the window or not. */
	FIntPoint ToWindowPixel(const FVector2D& ScreenPosition) const;
	bool IsInWindow(const FIntPoint& Pixel) const;
	/** A pack that holds items; a focus holds none and is neither opened nor filled. */
	bool IsStoragePack(int64 PackIid) const;
	void NoteHovered(int64 Iid);
	/** Whether retail's tooltips draw here (the window's art has the standard template). */
	bool HasRetailTooltips();
	/** Ends a press in progress without a click (the pointer left without a capture, or lost it). */
	void CancelPointer();
	/** Retail's drag-over mark for a drag over a slot (ItemList_DragOver, gmPaperDollUI's for the doll). */
	uint32 DragStateFor(const FAcInventoryRetailSlotTarget& Target, const UDragDropOperation& Operation) const;
	/** Moves the drag-over mark to the slot (none: clears it). */
	void MarkDragTarget(const FAcInventoryRetailSlotTarget& Target, const UDragDropOperation* Operation);
	void SetDollDragMark(uint32 State);
	/**
	 * The surface holds the world's hover and press while it has a window (UAcHudPanel's retail blockers), as every hosted
	 * retail window does: a point on the Inventory is the Inventory's, never the world behind it (#7098).
	 */
	void SyncBlocking();
	UFUNCTION()
	void HandleDragEnded(UDragDropOperation* Operation);

	UPROPERTY(Transient)
	TObjectPtr<UAcInventoryWidget> Owner = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UCanvasPanel> Canvas = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UImage> WindowImage = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> TitleHandle = nullptr;
	/** The paper doll's figure: display values drawn as they are, over the window's art. */
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> DollFigure = nullptr;
	FSlateBrush DollBrush;
	FIntRect DollViewport;
	TWeakObjectPtr<UAcPaperDollPortraitDomain> DollSource;
	TSharedPtr<IAcOriginalViewRetailWindow> DollDragOverlay;
	FIntRect DollDragMarkRect{0, 0, 0, 0};
	bool bDollDragMarkVisible = false;
	bool bBlocking = false;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	TMap<uint32, TArray<int64>> SlotItems;
	FVector2D PresentedSize = FVector2D::ZeroVector;
	FAcInventoryRetailSlotTarget Pressed;
	/** The slot showing the drag-over mark, and the slot a drag left (ghosted). */
	FAcInventoryRetailSlotTarget Marked;
	FAcInventoryRetailSlotTarget Ghosted;
	int64 HoveredIid = 0;
	FAcRetailTooltipDisplay Tooltip;
};
