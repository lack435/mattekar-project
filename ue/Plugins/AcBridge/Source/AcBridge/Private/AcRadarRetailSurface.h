#pragma once

#include "AcRetailTooltipDisplay.h"
#include "Blueprint/UserWidget.h"
#include "Templates/SharedPointer.h"
#include "AcRadarRetailSurface.generated.h"

class IAcOriginalViewRetailWindow;
struct FAcUiRadarState;
class UAcRadarWidget;
class UBorder;
class UCanvasPanel;
class UImage;

/**
 * Original View's retail radar (layout 0x21000074) at one texel per screen pixel. A click on a blip selects its object
 * (gmRadarUI's hover within six pixels). Off the retail UI host the move handle drags the panel while the HUD is
 * unlocked, as retail's drag bar does while its UI lock is off; on the host the window's own controls drag it, and its
 * lock button turns retail's UI lock.
 */
UCLASS(NotBlueprintable)
class UAcRadarRetailSurface final : public UUserWidget
{
	GENERATED_BODY()

public:
	void Bind(UAcRadarWidget& InOwner, TSharedPtr<IAcOriginalViewRetailWindow> InWindow,
		TSharedPtr<IAcOriginalViewRetailWindow> InTooltip = nullptr);
	/** Shows the window's current drawing at one texel per pixel and places the move handle and the lock button's. */
	void Present(const FAcUiRadarState& Radar);
	void ClearContactHover();
	FVector2D GetPresentedSize() const { return PresentedSize; }
	UWidget* GetMoveHandle() const;
	/** The lock button takes the world's press while it shows on the retail UI host (#5387). */
	void SyncHostedLockButton(bool bShown);

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;
	void NativeOnMouseEnter(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseLeave(const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	void NativeDestruct() override;

private:
	friend class FAcRetailUiCrawl;
	friend class FAcRetailUiCrawlCustomSurfacesTest;
	friend class FAcRadarRetailRepeatPressTest;

	FIntPoint ToWindowPixel(const FVector2D& ScreenPosition) const;
	void TrackContactPointer(const FVector2D& ScreenPosition);
	void UpdateContactHover(const FAcUiRadarState& Radar);
	static void PlaceHandle(UBorder& Handle, const FIntRect* Rect, float Units);

	UPROPERTY(Transient)
	TObjectPtr<UAcRadarWidget> Owner = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UCanvasPanel> Canvas = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UImage> WindowImage = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> MoveHandle = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> LockHandle = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	TSharedPtr<IAcOriginalViewRetailWindow> TooltipWindow;
	/** The blip names' tooltip (retail's tooltip manager), drawn in TooltipWindow. */
	FAcRetailTooltipDisplay Tooltip;
	TOptional<FVector2D> PointerPosition;
	FVector2D PresentedSize = FVector2D::ZeroVector;
	/** A press on the hosted lock button, clicked when it is released over the button. */
	bool bLockPressed = false;
	bool bLockBlocking = false;
};
