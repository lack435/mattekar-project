#pragma once

#include "CoreMinimal.h"
#include "AcTargetHud.h"
#include "AcRadarSurface.h"
#include "Components/Widget.h"
#include "AcRadar.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcRadarRetailSurface;
class UAcRetailUiDomain;
class UBorder;
class UTextBlock;
struct FSlateBrush;
class UWidget;

/**
 * Modern heading-up radar panel. A designer UMG subclass may provide a RadarSurface binding;
 * otherwise RebuildWidget creates the complete upper-right native fallback and layout chrome.
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcRadarWidget : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcRadarWidget(const FObjectInitializer& ObjectInitializer);

	//~ UUserWidget
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

	/** Domain-owned validity gate: INVALID semantic state presents nothing and takes no input. */
	void SetRadarVisible(bool bVisible);
	/**
	 * Original View's native UI preview (#5142): with an appearance that draws retail windows, the radar shows
	 * retail's own (AcRadarRetail.cpp) in place of its native tree; null returns the native radar.
	 */
	void SetOriginalViewAppearance(TSharedPtr<const IAcOriginalViewUiAppearance> Appearance);
	/** Whether retail's radar window shows in place of the native tree. */
	bool IsRetailWindowShown() const { return RetailWindow.IsValid(); }
	/** A click on retail's blip for a contact of the shown view: its object is selected. */
	void SelectRetailContact(int32 ContactIndex);
	/** The retail UI host the retail radar stands on in Original View (#5387), or null. */
	UAcRetailUiDomain* GetRetailHost() const { return RetailHostedOn; }
	/** #5387: while set, retail's radar stands on Original View's retail UI host instead of this panel. */
	void SetRetailUiHost(UAcRetailUiDomain* InHost) { RetailUiHost = InHost; }
	/** The domain's per-frame push into a hosted retail radar (this panel does not tick while Original View hides it). */
	void TickHostedRetailRadar(bool bValid);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UAcRadarSurface> RadarSurface;
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> CoordinatesText;
	/** The coordinates' plate (#7636): the Classic theme's art under them, nothing in any other theme. */
	UPROPERTY(Transient)
	TObjectPtr<UBorder> CoordinatesPlate = nullptr;
	/** The plate's brush as last applied, so NativeTick sets it again only when the theme's art changes. */
	const FSlateBrush* LastCoordinatesPlate = nullptr;

	/** Last-applied coordinate readout, so NativeTick re-pushes only on a real change. The radar
	 *  has no model change-delegate (its blip surface is legitimately volatile and repaints every
	 *  frame in OnPaint), but the coordinate text is static between player moves -- an unconditional
	 *  per-frame SetText/SetVisibility would needlessly dirty Slate. */
	TOptional<ESlateVisibility> LastCoordinatesVisibility;
	FString LastCoordinatesText;

	// Original View's retail radar (AcRadarRetail.cpp).
	void ShowRetailWindow();
	void HideRetailWindow();
	/** Pushes the model's radar, the HUD lock and the coordinates into retail's window. */
	void UpdateRetailRadar();
	TSharedPtr<const IAcOriginalViewUiAppearance> OriginalViewAppearance;
	TSharedPtr<IAcOriginalViewRetailWindow> RetailWindow;
	UPROPERTY(Transient)
	TObjectPtr<UAcRadarRetailSurface> RetailSurface = nullptr;
	/** The panel's own content and width before retail's window took it. */
	UPROPERTY(Transient)
	TObjectPtr<UWidget> NativePanelContent = nullptr;
	float NativePanelWidth = 0.0f;
	/** The panel's own drag handle (the Edit HUD name bar) before retail's move handle took its place. */
	UPROPERTY(Transient)
	TObjectPtr<UWidget> NativeDragHandle = nullptr;
	/** The objects of the shown view's contacts, in order (a blip click names one by index). */
	TArray<int64> RetailContactIids;
	/** The retail UI host to show on, and the one retail's radar stands on now (released when it hides). */
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailUiDomain> RetailUiHost = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailUiDomain> RetailHostedOn = nullptr;
};
