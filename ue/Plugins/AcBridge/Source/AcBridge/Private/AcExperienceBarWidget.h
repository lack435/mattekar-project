#pragma once

#include "AcExperienceProgress.h"
#include "AcHudPanel.h"
#include "AcUiHudZones.h"
#include "AcExperienceBarWidget.generated.h"

class UAcCharacterDomain;
class UAcCharacterModel;
class UAcUiContextMenu;
class UAcUiSkinBorder;
class UAcUiSkinMeter;
class UBorder;
class USizeBox;
class UVerticalBox;
struct FAcUiPayload;

/**
 * #2624: the HUD's experience bar (panel Experience, "Experience"; its own Edit HUD element). A thin kit meter
 * centred at the very bottom of the screen, two thirds of its width (AcUiHudZones), under the combat cluster,
 * the chat and the menu bar. It fills with the character's progress through its level, in the horn accent on
 * the kit's meter track and edge; at the highest level it is full in the positive tone. A change of XP eases
 * the fill to its new share (a level gained or lost, or a first paint, shows at once: never a sweep back). Its
 * tooltip is the kit's rich tooltip (AcExperienceProgress::BuildBarTooltip).
 *
 * #8324: once the character can earn luminance it splits into two stacked bars, the luminance bank (in the info
 * tone; the warning tone when full, as what it earns then is lost) over XP, and at the session's highest level (its
 * own DATs' level table) the XP bar goes and luminance alone remains (AcExperienceProgress::ResolveShape). Its Edit HUD
 * option Mode (Auto, XP, Luminance) forces one bar. The tooltip adds the bank and "This session" (the character
 * domain's FAcProgressRateTracker); a right-click opens its menu: Reset tracking, Report to fellowship or allegiance.
 *
 * Collapsed while the character model is not valid, except in Edit HUD, where its empty track stands in so the
 * player can place it. UAcCharacterDomain owns it in world.
 *
 * #2660 (review 31: "it needs a resize handle to adjust the width though, just scale makes it hard to control, keep
 * scale too though"): in Edit HUD a grip above its right end sets its width, in whole percents of the viewport's width
 * from 20% to the width less a margin at either end; both ends move, so the bar keeps its centre (its zone, or its
 * saved place), and its height stays. Size % applies beside it. The width is kept as that share of the viewport's
 * width (its profile `size` [share, height]; none: two thirds), so it keeps its proportion at every resolution.
 */
UCLASS()
class ACBRIDGE_API UAcExperienceBarWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcExperienceBarWidget(const FObjectInitializer& ObjectInitializer);

	/** Show InModel's progress and follow its changes (null detaches). */
	void SetCharacterModel(UAcCharacterModel* InModel);
	/** #8324: the session's rates and the menu's actions come from InDomain (null: no session block, no actions). */
	void SetCharacterDomain(UAcCharacterDomain* InDomain);

	/** The progress as last read from the model. */
	const FAcExperienceProgress& GetProgress() const { return Progress; }
	/** #8324: the luminance bank as last read from the model. */
	const FAcLuminanceProgress& GetLuminance() const { return Luminance; }
	/** #8324: the bars shown now (by the Mode option and the character). */
	const FAcExperienceBarShape& GetShape() const { return Shape; }
	/** The share the XP bar fills now (easing toward GetProgress().Fraction). */
	float GetShownFraction() const { return ShownFraction; }
	/** #8324: the share the luminance bar fills now (easing toward GetLuminance().Fraction). */
	float GetShownLuminanceFraction() const { return ShownLuminanceFraction; }
	/** What its tooltip shows now. */
	FAcUiRichTooltipContent GetTooltipContent() const;
	/** The fill's colour now (horn, or positive at the highest level, in the current contrast). */
	FLinearColor GetFillColorForDiagnostics() const;
	/** #8324: the luminance fill's colour now (info, or warning while the bank is full). */
	FLinearColor GetLuminanceFillColorForDiagnostics() const;
	/** #2660: the share of the viewport's width the bar takes (as kept; the zone clamps it to what fits). */
	double GetWidthShare() const { return WidthShare; }
	/** #8324: open the bar's menu at ScreenPosition as a right-click does (false in Edit HUD or with no character). */
	bool OpenBarMenu(const FVector2D& ScreenPosition);

	void GetElementOptions(TArray<FAcHudElementOption>& OutOptions) const override;

protected:
	virtual bool PaintsFromCache() const override { return true; }
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeConstruct() override;
	void NativeDestruct() override;
	void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void OnElementOptionsChanged() override;
	/** Its frame is its share of each viewport's width (SyncWidth), so the layout check models it per viewport. */
	bool TakesZoneWidth() const override { return true; }
	/** #2660: whole percents of the viewport's width within the share's bounds; the height stays. */
	FVector2D SnapResizeSize(const FVector2D& Desired, const FVector2D& Maximum) const override;
	/** #2660: the grip sits above the bar's right end, in the name bar's row (it is too thin to hold one). */
	EAcHudResizeCorner GetResizeCorner() const override { return EAcHudResizeCorner::TopRight; }
	bool KeepsScaleWithResize() const override { return true; }
	bool ResizesAboutCentre() const override { return true; }
	/** #2660: [share of Canvas's width, height]; zero (no `size`) while the bar is at its default share. */
	FVector2D ToProfileResizableSize(const FVector2D& Size, const FVector2D& Canvas) const override;
	/** #2660: the share from Saved's width (none, or one over 1: the default), applied now. */
	bool TakeProfileResizableSize(const FVector2D& Saved) override;
	void OnHudLayoutPointerCaptureChanged(bool bActive) override;

private:
	UFUNCTION()
	void HandleCharacterChanged();
	/** Read the model, show or hide the bar, and set the fills' targets (at once when the level changed). */
	void Refresh();
	/** #8324: show the bars Shape names, the frame at their height, and the zone options to match. */
	void ApplyShape();
	/** The meters' paint for the state and contrast. */
	void ApplyTheme();
	/** #8324: the Mode option's choice. */
	EAcExperienceBarMode GetMode() const;
	void HandleMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	/**
	 * The frame as wide as the zone gives it on CanvasSize (its share of it). Not while a press on its grip or name bar
	 * holds the pointer (the resize sets the frame); after one, the width it left is the share (a release) or the one
	 * it started at (given up).
	 */
	void SyncWidth(const FVector2D& CanvasSize);
	/** The share into the HUD's zone options (so its zone, home and the layout check follow it) and the frame's width. */
	void ApplyWidthShare(const FVector2D& Canvas);
	/** The frame's height for the shape shown: one bar, or two stacked. */
	double GetFrameHeight() const;

	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterModel> Model = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterDomain> Domain = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> Frame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiSkinBorder> Plate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> Bars = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> SplitDividerBox = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> SplitDivider = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiSkinMeter> Bar = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiSkinMeter> LuminanceBar = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiContextMenu> Menu = nullptr;

	FAcExperienceProgress Progress;
	FAcLuminanceProgress Luminance;
	FAcExperienceBarShape Shape;
	float ShownFraction = 0.0f;
	float ShownLuminanceFraction = 0.0f;
	/** The bar has shown a valid character's progress (a first one shows at once). */
	bool bHasShown = false;
	/** #2660: the share of the viewport's width it takes (AcUiHudZones clamps it to what fits). */
	double WidthShare = AcUiHudZones::GExperienceDefaultWidthShare;
	/** #2660: the canvas it last laid out on, in layout units (the reference viewport before its first paint). */
	FVector2D LastCanvas{AcUiHudZones::GReferenceViewport};
	/** #2660: a press on its grip or name bar holds the pointer; one has just let it go (SyncWidth reads the width). */
	bool bLayoutCaptured = false;
	bool bLayoutCaptureEnded = false;
	FDelegateHandle PresentationRefreshHandle;
	FDelegateHandle EditHudChangedHandle;
};
