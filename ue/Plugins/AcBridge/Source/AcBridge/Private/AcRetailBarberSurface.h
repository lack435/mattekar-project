#pragma once

#include "AcPreWorldCreationField.h"
#include "Blueprint/UserWidget.h"
#include "Templates/SharedPointer.h"
#include "AcRetailBarberSurface.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBarberDomain;
class UAcRetailUiDomain;
class UCanvasPanel;
class UImage;
class USizeBox;

/** Barber controls from the installed DAT layout, using the same draft as the Remastered barber. */
UCLASS()
class UAcRetailBarberSurface final : public UUserWidget
{
	GENERATED_BODY()

public:
	void Sync(UAcBarberDomain& Domain, UAcRetailUiDomain& Host,
		const TSharedRef<const IAcOriginalViewUiAppearance>& Appearance);
	void Hide();
	uint32 GetEnvironmentSetup() const { return EnvironmentSetup; }

private:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeDestruct() override;
	void NativeTick(const FGeometry& Geometry, float DeltaSeconds) override;
	FReply NativeOnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	FReply NativeOnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
	FReply NativeOnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
	void NativeOnMouseLeave(const FPointerEvent& Event) override;
	void NativeOnMouseCaptureLost(const FCaptureLostEvent& Event) override;

	void Present();
	void RefreshControls(const IAcOriginalViewUiAppearance& Appearance);
	void RefreshColors(const IAcOriginalViewUiAppearance& Appearance);
	void Click(uint32 ElementId, const FIntPoint& Pixel);
	void ChangeShade(const FIntPoint& Pixel);
	void ClearPointer();
	FIntPoint WindowPixel(const FGeometry& Geometry, const FPointerEvent& Event) const;

	UPROPERTY(Transient) TObjectPtr<UCanvasPanel> Canvas = nullptr;
	UPROPERTY(Transient) TObjectPtr<UImage> Art = nullptr;
	UPROPERTY(Transient) TObjectPtr<UImage> Figure = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<USizeBox>> Blockers;
	TWeakObjectPtr<UAcBarberDomain> Barber;
	TWeakObjectPtr<UAcRetailUiDomain> HostedOn;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	EAcPreWorldCreationField Feature = EAcPreWorldCreationField::HairStyle;
	uint32 Rotating = 0;
	FIntPoint SwatchBody{0, 0};
	TArray<uint32> HairSwatches;
	TArray<uint32> EyeSwatches;
	TArray<uint32> SkinSwatch;
	uint32 EnvironmentSetup = 0;
	int32 ShadeGrabOffset = 0;
	bool bDraggingShade = false;
};
