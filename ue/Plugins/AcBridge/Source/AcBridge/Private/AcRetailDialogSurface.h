#pragma once

#include "Blueprint/UserWidget.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "AcRetailDialogSurface.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcRetailUiDomain;
class UCanvasPanel;
class UImage;
class USizeBox;

/**
 * One of the client's dialogs (re/wire/ui-dialogs.md) on Original View's retail UI host: the template's window drawn at
 * one texel per screen pixel, standing at the screen's centre over the other retail windows. Its buttons take the
 * pointer as retail's do; the one clicked goes to OnClicked. Only the dialog's box takes the pointer.
 */
UCLASS(NotBlueprintable)
class UAcRetailDialogSurface final : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Shows the template RootKey with Text on the host; false when the appearance cannot build it. */
	bool ShowDialog(UAcRetailUiDomain& Host, const IAcOriginalViewUiAppearance& Appearance, uint32 RootKey,
		const FString& Text);
	void HideDialog();
	/**
	 * Keeps the dialog as its owner has it: shown on Host with RootKey and Text while Host is given and bShow holds
	 * (shown again only when one of them changed), hidden otherwise.
	 */
	void Sync(UAcRetailUiDomain* Host, const IAcOriginalViewUiAppearance* Appearance, bool bShow, uint32 RootKey,
		const FString& Text);
	bool IsShowingDialog() const { return HostedOn != nullptr; }
	/** The button the player clicked (its element id): the template's Yes, No or OK. */
	TFunction<void(uint32)> OnClicked;

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	void NativeDestruct() override;
	FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry,
		const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseLeave(const FPointerEvent& InMouseEvent) override;
	void NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;

private:
	friend class FAcRetailUiCrawl;
	friend class FAcRetailUiCrawlCustomSurfacesTest;

	void Present();
	float GetHostedViewportScale() const;
	FIntPoint ToWindowPixel(const FVector2D& ScreenPosition) const;
	bool IsOverBox(const FIntPoint& Pixel) const;
	void CancelPointer();

	UPROPERTY(Transient)
	TObjectPtr<UCanvasPanel> Canvas = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UImage> WindowImage = nullptr;
	/** The dialog's box, a retail pointer blocker while it shows: a press there stays with the dialog. */
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> BoxBlocker = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailUiDomain> HostedOn = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	const IAcOriginalViewUiAppearance* ShownAppearance = nullptr;
	uint32 ShownRoot = 0;
	FString ShownText;
	bool bPressed = false;
};
