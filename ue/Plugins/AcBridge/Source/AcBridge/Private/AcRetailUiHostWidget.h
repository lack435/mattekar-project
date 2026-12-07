#pragma once

#include "Blueprint/UserWidget.h"
#include "Misc/Optional.h"
#include "Styling/SlateBrush.h"
#include "AcRetailUiHostWidget.generated.h"

class UCanvasPanel;
class UImage;
class UTexture2D;

/**
 * #5387: the viewport canvas Original View's retail UI draws on in place of Mattekar's HUD. Each retail window's
 * surface sits at its retail box (screen pixels), one texel per pixel, inside a frame of its own that carries the
 * window's saved visibility, so the surface's own visibility stays its owner's. The frame can also hold the window's
 * own controls over it, which stand and stack with the window. Over every window it draws the one tooltip shown
 * (re/wire/ui-tooltips.md).
 */
UCLASS(NotBlueprintable)
class UAcRetailUiHostWidget final : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Suppress the viewport layer while keeping its windows, dialogs, and layout. */
	void SetCleanFeed(bool bEnabled);
	/** Puts Window on the canvas (taking it from wherever it was) with its top-left corner at Pixel, shown or hidden, a
	 * higher ZOrder over a lower. */
	void Place(UWidget& Window, const FIntPoint& Pixel, bool bShown, int32 ZOrder = 0);
	/** Lays Controls over the placed Window, in its frame; false when Window is not placed. */
	bool SetControls(UWidget& Window, UWidget& Controls);
	/**
	 * Lays Shell under the placed Window, in its frame, and stands Window at Offset (screen pixels) in it: the frame of a
	 * window whose surface is only its page. False when Window is not placed.
	 */
	bool SetShell(UWidget& Window, UWidget& Shell, const FIntPoint& Offset);
	/** Takes Window off the canvas, with any controls over it. */
	void Remove(UWidget& Window);
	/**
	 * A press the placed widget From let go, as retail's hit test goes on to the window beneath when none of a window's
	 * elements takes the point (re/wire/ui-input.md, The entered element): the widgets under From at the pointer are
	 * offered it, top first, until one takes it. Unhandled when none does, or From is not placed here.
	 */
	FReply PassPointerDown(const UWidget& From, const FPointerEvent& Event);
	bool Holds(const UWidget& Window) const;
	/** Whether Widget stands on the canvas, in a window placed there or as one. */
	bool Contains(const UWidget& Widget) const;
	void SetScreenNotices(const FSlateBrush* Brush);
	void SetDragIcon(UTexture2D* Icon, const FVector2D& PointerScreen);
	/**
	 * The tooltip over every window: Brush (one texel per screen pixel) placed for the pointer at PointerScreen
	 * (FAcRetailTooltipDisplay::Place); null takes it away.
	 */
	void SetTooltip(const FSlateBrush* Brush, const FVector2D& PointerScreen);
	bool IsTooltipShown() const { return TooltipPointer.IsSet(); }
#if WITH_DEV_AUTOMATION_TESTS
	void AppendUnexpectedPaint(TArray<FString>& OutSources) const;
#endif

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;

private:
	UPROPERTY(Transient)
	TObjectPtr<UCanvasPanel> Canvas = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UImage> ScreenNotices = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> DragIcon = nullptr;
	FSlateBrush DragBrush;
	FVector2D DragPointer = FVector2D::ZeroVector;
	FSlateBrush TooltipBrush;
	TOptional<FVector2D> TooltipPointer;
};
