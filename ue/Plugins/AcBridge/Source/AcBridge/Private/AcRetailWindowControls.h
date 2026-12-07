#pragma once

#include "AcOriginalViewUiAppearance.h"
#include "Blueprint/UserWidget.h"
#include "AcRetailWindowControls.generated.h"

class UAcRetailUiDomain;
class UBorder;
class UCanvasPanel;

/**
 * The bar of Bars (window pixels) that shows and holds the window pixel, or INDEX_NONE. Each bar takes its own half-open
 * box, so where a drag bar ends and a corner's resize bar begins the pixel is the corner's (#7028).
 */
int32 AcFindRetailWindowBarAt(const TArray<FAcRetailWindowBar>& Bars, const FIntPoint& Pixel);

/**
 * #5387: a retail window's own drag and resize bars on Original View's retail UI host (re/wire/ui-layout-state.md,
 * "Window controls"). It lies over the window in the window's own frame, one handle on each bar the window shows. A drag
 * by a drag bar moves the window as UIElement::MouseMoveElement does, one by a resize bar moves the edges it names as
 * MouseResizeElement does, and the release stores the box as the window's ResizeTo and MoveTo do. The handles take the
 * world's press while they show.
 */
UCLASS(NotBlueprintable)
class UAcRetailWindowControls final : public UUserWidget
{
	GENERATED_BODY()

public:
	void Bind(UAcRetailUiDomain& InHost, uint32 InElementId);
	uint32 GetElementId() const { return ElementId; }
	/**
	 * Places a handle on each of Bars, shown while bShown (the window shows and the UI is unlocked); Limits bound a
	 * resize.
	 */
	void Sync(const TArray<FAcRetailWindowBar>& Bars, const FAcRetailWindowLimits& Limits, bool bShown);

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseLeave(const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	void NativeDestruct() override;

private:
	/** Where the drag puts the window's box now, in screen pixels. */
	FIntRect DraggedBox(const FPointerEvent& InMouseEvent) const;
	const FAcRetailWindowBar* FindBarAt(const FVector2D& ScreenPointer) const;
	void UpdateCursorRole(uint32 Role);
	void ShowHandle(UBorder& Handle, bool bShown);

	UPROPERTY(Transient)
	TObjectPtr<UAcRetailUiDomain> Host = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UCanvasPanel> Canvas = nullptr;
	/** One handle per bar, in the order Sync gave them (the bar each lies on alongside); the ones past the bars hide. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UBorder>> Handles;
	TArray<FAcRetailWindowBar> HandleBars;
	FAcRetailWindowLimits Limits;
	/** The handles that hold the world's press now. */
	TSet<TObjectKey<UBorder>> Blocking;
	uint32 ElementId = 0;
	FName CursorOwner;
	uint32 CursorRole = 0;
	/**
	 * A drag: the edges it moves (0 the whole window), where the pointer pressed (absolute), the window's box then, and
	 * the screen it stays inside.
	 */
	bool bDragging = false;
	uint32 DragEdge = 0;
	FVector2D DragStart = FVector2D::ZeroVector;
	FIntRect DragBox;
	FIntPoint DragScreen{0, 0};
};
