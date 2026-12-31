#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcTargetHud.h"
#include "AcVitalsDomain.h"
#include "Components/SlateWrapperTypes.h"
#include "Containers/StaticArray.h"
#include "Styling/SlateTypes.h"
#include "AcVitalsHud.generated.h"

class IAcOriginalViewUiAppearance;
class IAcOriginalViewRetailWindow;
class UImage;
class UAcRetailUiDomain;
class UAcBridgeSubsystem;
class UBorder;
class UGridPanel;
class UProgressBar;
class UScaleBox;
class USizeBox;
class UTextBlock;
namespace AcCore { struct FUiLayoutDat; }

/**
 * Moddable UMG presentation for the client-authored player vitals in UAcUiModel v11.
 * The native build is the default (ADR 0046 P4); a skin subclass set in the domain's class seam may
 * supply its own tree and bind the named parts. Invalid vitals collapse the panel instead of displaying zeroes.
 *
 * #2402: its Edit HUD option Layout (`options.layout` in the layout profile): Stacked (the default, each vital's
 * "Health  120 / 120" over its bar, 260 wide) or Horizontal (the three side by side in one row, each its name over
 * its numbers over its bar, as wide as its zone gives on the viewport: AcUiHudZones). A text too wide for its bar
 * shrinks to fit. The native build only: a skin's own tree keeps its look, and the zones keep the stacked column.
 *
 * #2454: its Edit HUD option Style (`options.style`): Standard (the default, the look above) or Compact (no name row;
 * "50/100" centred inside each bar, outlined so it reads over any fill, each bar as thin as its numbers at the Text
 * Scale, a numbers text too wide for its bar shrinking to fit; #2465: tight, the bars 2 units apart in a 2-unit rim).
 * It combines with Layout; the zones follow it.
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcVitalsWidget : public UAcHudPanel
{
	GENERATED_BODY()

public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcVitalsWidget(const FObjectInitializer& ObjectInitializer);
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	virtual void GetElementOptions(TArray<FAcHudElementOption>& OutOptions) const override;
	/** #2402: the Layout option shows Horizontal (the native build's row). */
	bool IsHorizontalLayout() const;
	/** #2454: the Style option shows Compact (the native build's in-bar numbers). */
	bool IsCompactStyle() const;

protected:
	virtual bool PaintsFromCache() const override { return true; }
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual void OnElementOptionsChanged() override;
	virtual bool TakesZoneWidth() const override;

private:
	friend class FAcHudPanelIdlePaintsFromCacheTest;
	friend class UAcVitalsDomain;
	friend class FAcRetailUiCrawl;
	friend class FAcRetailUiCrawlCustomSurfacesTest;
	friend class FAcOriginalViewVitalsLayoutTest;
	friend class FAcOriginalViewVitalsRetailTest;

	/**
	 * Layout resolves the native build's columns; Appearance, when set, draws retail's window: the side-by-side one when
	 * bSideBySide (player option 19), else the stacked one. A flip while it shows swaps the windows.
	 */
	void UpdateOriginalViewLayout(const AcCore::FUiLayoutDat* Layout,
		TSharedPtr<const IAcOriginalViewUiAppearance> Appearance, bool bSideBySide = false);
	/** Lay the native build's three vitals out for the Layout option, and tell the zones. */
	void ApplyLayout();
	/** The window manager's zone options follow the native layout (#2402); a skin's tree keeps the stacked column. */
	void SyncHudZoneOptions(bool bShown);
	/** Horizontal: the frame as wide as the vitals' zone on a canvas of CanvasSize. */
	void SyncRowWidth(const FVector2D& CanvasSize);

	UFUNCTION()
	void HandleVitalsChanged(const FAcUiVitals& InVitals);

	void ApplyVitals(const FAcUiVitals& InVitals);
	void ApplyOne(int32 Index, UProgressBar* Bar, UTextBlock* Text, const FText& Label, int32 Current,
		int32 Maximum) const;
	/** #5142: show the retail window in place of the native panel while the appearance draws one. */
	void ApplyRetailWindow();
	void ReleaseHostedRetailWindow();
	/** #5142: feed the retail window retail's meter fractions and "current/maximum" labels. */
	void ApplyRetailVitals(const FAcUiVitals& InVitals);
	UFUNCTION()
	FEventReply HandleRetailVitalsPress(FGeometry Geometry, const FPointerEvent& MouseEvent);
	/** #5403: the gameplay window the retail window held is hosted as, stacked or side-by-side. */
	uint32 GetRetailElementId() const;
	/** Reapply the appearance and the in-bar outline after text scale or contrast changes. */
	void RefreshFonts();
	/** Collapsed because the vitals went invalid after being shown (bHadValidVitals). */
	bool IsHiddenForInvalidVitals() const;

	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UProgressBar> HealthBar;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UProgressBar> StaminaBar;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UProgressBar> ManaBar;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> HealthText;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> StaminaText;
	UPROPERTY(meta = (BindWidgetOptional)) TObjectPtr<UTextBlock> ManaText;

	UPROPERTY(Transient)
	TObjectPtr<UAcUiModel> BoundModel;
	/** #2402: the native build's frame and the grid its three vitals sit in (null for a skin's own tree). */
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> VitalsFrame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UGridPanel> VitalsGrid = nullptr;
	/** #2454: the frame's plate, and per vital (Health, Stamina, Mana) its name row and its in-bar numbers. */
	UPROPERTY(Transient)
	TObjectPtr<UBorder> VitalsPanel = nullptr;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UScaleBox>> LabelFits;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UScaleBox>> ValueFits;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> ValueTexts;
	UPROPERTY(Transient)
	TArray<TObjectPtr<USizeBox>> MeterSizes;
	TOptional<TStaticArray<int32, 3>> OriginalViewColumns;
	/** #7636: each bar's own style while the Classic style's retail meter art replaces it. */
	TMap<UProgressBar*, FProgressBarStyle> StockMeterStyles;
	bool bOriginalViewLayoutResolved = false;
	TWeakPtr<const IAcOriginalViewUiAppearance> OriginalViewLayoutAppearance;
	TSharedPtr<const IAcOriginalViewUiAppearance> OriginalViewAppearance;
	/** #5142: the appearance's retail drawing of the Vitals window, when it draws one, and the image showing it. */
	TSharedPtr<IAcOriginalViewRetailWindow> RetailWindow;
	/** #5403: RetailWindow is the side-by-side window (player option 19), not the stacked one. */
	bool bRetailSideBySide = false;
	/** Each retail layout keeps its display choice until this session's widget is torn down. */
	uint32 StackedVitalsDisplayState = 0;
	uint32 SideVitalsDisplayState = 0;
	UPROPERTY(Transient)
	TObjectPtr<UImage> RetailImage = nullptr;
	/** #5387: the retail UI host to show on, and the one retail's window stands on now (released when it hides). */
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailUiDomain> RetailUiHost = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailUiDomain> RetailHostedOn = nullptr;
	FDelegateHandle PresentationRefreshHandle;
	/** The vitals last shown, so a layout change rewrites their text. */
	FAcUiVitals LastVitals;
	/**
	 * Valid vitals were shown once. After that an invalid snapshot collapses the panel and the zones follow the
	 * Standard stacked vitals until valid ones come back (before the first, the zones keep the options: no churn).
	 */
	bool bHadValidVitals = false;
};
