#pragma once

#include "CoreMinimal.h"
#include "AcTargetHud.h"
#include "AcEscapeDismissable.h"
#include "AcRadarSurface.h"
#include "Components/SlateWrapperTypes.h"
#include "Components/Widget.h"
#include "Types/SlateEnums.h"
#include "AcRadar.generated.h"

class IAcOriginalViewRetailWindow;
class UAcCompassArrow;
class UAcRadarDomain;
class UAcUiButton;
class UAcUiContextMenu;
class UAcUiTextField;
class UCanvasPanel;
class UOverlay;
class UHorizontalBox;
struct FAcUiPayload;
namespace AcCompassNavigation { struct FGuidance; }
namespace AcCompassView { struct FView; }
namespace AcCompassLand { struct FLandView; }
class IAcOriginalViewUiAppearance;
class UAcRadarRetailSurface;
class UAcRetailUiDomain;
class UBorder;
class USizeBox;
class USpacer;
class UTextBlock;
class UVerticalBoxSlot;
struct FSlateBrush;
class UWidget;

/**
 * Modern heading-up radar panel. A designer UMG subclass may provide a RadarSurface binding;
 * otherwise RebuildWidget creates the complete upper-right native fallback and layout chrome.
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcRadarWidget : public UAcHudPanel, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	UAcRadarWidget(const FObjectInitializer& ObjectInitializer);

	//~ IAcEscapeDismissable: Escape in the coordinates box closes it (the destination stays), before the System Menu.
	virtual bool DismissForEscape() override;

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

	/** #8743: the domain that owns the destination this panel shows and sets. */
	void SetRadarDomain(UAcRadarDomain* InDomain);
	/** The way to the destination as of this frame, or null without a radar domain. */
	const AcCompassNavigation::FGuidance* GetCompassGuidance() const;
	/** #8743: the disc's zoom and rotation as of this frame, or null without a radar domain. */
	const AcCompassView::FView* GetCompassView() const;
	/** #8743: the land map under an ACUI Compass this frame, or null without a radar domain. */
	const AcCompassLand::FLandView* GetCompassLand() const;
	/** The wheel over the map: Notches up zoom in (saved per character). */
	void StepCompassZoom(int32 Notches);
	/** #8743: the Compass ring's size across (layout units): the player's, else the theme's. */
	float GetRingDiameter() const;
	/** The ring's band may be dragged to size it: ACUI's Compass, with the HUD layout unlocked (Edit HUD). */
	bool CanResizeRing() const;
	/** Size the ring while its band is dragged; bSave on the drag's end keeps it per character. */
	void SetRingDiameter(float Diameter, bool bSave);
	/** A ring drag given up: back to the saved size. */
	void DiscardRingDiameter();
	/**
	 * How far the ring's middle moves (layout units) as it goes From one size To another: nowhere once the player has
	 * placed the radar (its centre anchor holds it), left and down from the zone's top-right corner at its zone.
	 */
	FVector2D GetRingCentreShift(float FromDiameter, float ToDiameter) const;
	/**
	 * #8743: the coordinates box (Enter Coordinates): open it with the keyboard in it, or close it. It opens holding the
	 * outdoor destination's coordinates, all selected so typing replaces them, else empty under an example placeholder.
	 */
	void OpenCoordinatesInput();
	void CloseCoordinatesInput();
	/** The pin's click: open the box, or close it. Closing never clears the destination. */
	void ToggleCoordinatesInput();
	bool IsCoordinatesInputOpen() const { return bCoordinatesInputOpen; }
	/**
	 * Set the destination from the box's text, or clear it when the text is empty; false (the box stays open) when the
	 * text is not one coordinate pair.
	 */
	bool SubmitCoordinatesInput(const FString& Text);
	/** The box's text as it reads now (tests). */
	FString GetCoordinatesInputTextForDiagnostics() const;
	/** The clear control beside the open box, shown only while a destination is set. */
	UAcUiButton* GetClearDestinationButtonForDiagnostics() const { return ClearDestinationButton; }
	/** The top plate's click: copy the coordinates as shown, with the notice "Coordinates copied."; false for none. */
	bool CopyShownCoordinates();

	//~ UAcHudPanel: #8743's Remote Arrow (`remote_arrow`: Hidden, the default, or Shown), saved per character.
	virtual void GetElementOptions(TArray<FAcHudElementOption>& OutOptions) const override;
	/** The Remote Arrow is on: the Compass draws no destination arrow and no distance of its own. */
	bool IsRemoteArrowShown() const;
	/**
	 * #8743: the Remote Arrow gem's click: the option flips, recorded per character (within Edit HUD's session while
	 * it runs; for this session only under a tooling op). False without a radar world.
	 */
	bool ToggleRemoteArrow();
	/**
	 * The Compass's right-click menu (every theme): Show or Hide Remote Arrow (ToggleRemoteArrow, the gem's path) and
	 * Clear destination (off, saying why, with none set). Opened by a right-click on the disc away from a contact (a
	 * contact's right-click selects it, as retail's) or on the coordinates plate; never while the HUD layout is
	 * unlocked (Edit HUD has its own element menu) or while retail's radar shows.
	 */
	void OpenCompassMenu(const FVector2D& ScreenPosition);
	UAcUiContextMenu* GetCompassMenuForDiagnostics() const { return CompassMenu; }
	/** ACUI's three ring gems (Remote Arrow, Lock Interface, Find Target), or null before the tree is built. */
	UAcUiButton* GetRingGemForDiagnostics(int32 Index) const;
	const UAcCompassArrow* GetDestinationArrowForDiagnostics() const { return DestinationArrow; }
	/** The distance line under the plates as last shown ("" for none). */
	const FString& GetDistanceTextForDiagnostics() const { return LastDistanceText; }

protected:
	virtual bool PaintsFromCache() const override { return true; }
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UAcRadarSurface> RadarSurface;
	/** The square frame hosting RadarSurface (280 in Mattekar/Classic; 273 in ACUI to keep 316 total height). */
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> RadarSurfaceFrame = nullptr;
	/** The panel's width: the zone's 280, or a wider ACUI ring's (#8743). */
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> RadarPanelFrame = nullptr;
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> CoordinatesText;
	/** The coordinates' plate (#7636 Classic art; #8689 ACUI client-drawn plate; nothing in Mattekar). */
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> CoordinatesPlateFrame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> CoordinatesPlateOuter = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> CoordinatesPlate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UVerticalBoxSlot> CoordinatesSlot = nullptr;
	/** The plate's brush as last applied, so NativeTick sets it again only when the theme's art changes. */
	const FSlateBrush* LastCoordinatesPlate = nullptr;
	bool bLastCoordinatesAcui = false;
	/** The ring size the surface frame was last given. */
	float LastRingDiameter = 0.0f;
	void RefreshCoordinatesChrome();

	// #8743: destination tracking -- the Enter Coordinates control, the lower plate or the coordinates box in its
	// place, the destination arrow beside the plates and the distance under them.
	TWeakObjectPtr<UAcRadarDomain> RadarDomain;
	UPROPERTY(Transient)
	TObjectPtr<UHorizontalBox> NavigationRow = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> EnterCoordinatesFrame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> EnterCoordinatesButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> DestinationPlateFrame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> DestinationPlateOuter = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> DestinationPlate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> DestinationText = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> CoordinatesInputFrame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiTextField> CoordinatesInput = nullptr;
	/** Beside the open box while a destination is set: clears it ("Clear destination"). */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> ClearDestinationButton = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> ClearDestinationFrame = nullptr;
	/** Holds the plates' column at the box's width, so opening the box never widens it (and moves the pin). */
	UPROPERTY(Transient)
	TObjectPtr<USpacer> PlatesWidthSpacer = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> DestinationArrowFrame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcCompassArrow> DestinationArrow = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> DistanceText = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UVerticalBoxSlot> DistanceSlot = nullptr;
	bool bCoordinatesInputOpen = false;
	/** The box was refused: give it the keyboard back next tick (its commit took it away). */
	bool bRefocusCoordinatesInput = false;
	/** When the box last closed because the keyboard left it (a press on the gem closes it before its click). */
	double CoordinatesInputClosedAt = -1.0;
	/** Last-pushed navigation readouts, so NativeTick dirties Slate only on a change. */
	FString LastDestinationText;
	/** The destination as the box opens holding it, when the box was last fitted to it. */
	FString LastSizedEntryText;
	FString LastDistanceText;
	bool bLastArrived = false;
	bool bLastNavigationAcui = false;
	double LastRadarExtentBelow = -1.0;
	double LastRadarExtentLeft = -1.0;
	void BuildNavigation(class UVerticalBox& Stack, class UVerticalBox& Plates);

	// #8743 (AcRadarRingGems.cpp): ACUI's gems on the ring's band (compass.md "Gems on the ring"); they never turn.
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> RingGemsFrame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UCanvasPanel> RingGems = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> RemoteArrowGem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> LockInterfaceGem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> FindTargetGem = nullptr;
	bool bLastFindTargetEnabled = true;
	void BuildRingGems(UOverlay& SurfaceStack);
	/** Show the gems under a vector Compass at a ring Diameter across, else hide them. */
	void PlaceRingGems(float Diameter, bool bAcui);
	/** Each gem lit while its state is on; Find Target's off while the feature is. */
	void TickRingGems();
	void HandleRingGemClicked(UAcUiButton& Button, const FAcUiPayload& Payload);

	// The Compass's right-click menu (AcRadarCompassMenu.cpp).
	UPROPERTY(Transient)
	TObjectPtr<UAcUiContextMenu> CompassMenu = nullptr;
	void BuildCompassMenu(UCanvasPanel& Canvas);
	void HandleCompassMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	void CloseCompassMenuOffCompass();

	void RefreshNavigationChrome(bool bAcui);
	void TickNavigation(bool bAcui, const FString& ShownCoordinates);
	/**
	 * Tell the HUD zones how far the radar draws past its reserved zone (a destination's rows below it, a ring sized
	 * past the theme's below and left), so the Target follows; bWithdraw pushes none.
	 */
	void SyncRadarExtentBelow(bool bWithdraw = false);
	void HandleEnterCoordinatesClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleClearDestinationClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	/** The box's and the clear control's size and gap for this theme, fitted to what the box can show. */
	void SizeCoordinatesInput();
	/** The destination as the box opens holding it ("42.1N, 33.6E"); empty with none, or a dungeon's. */
	FString DestinationEntryText() const;
	UFUNCTION()
	void HandleCoordinatesCommitted(const FText& Text, ETextCommit::Type CommitType);
	UFUNCTION()
	void HandleCoordinatesTextChanged(const FText& Text);
	UFUNCTION()
	FEventReply HandleCoordinatesPlatePressed(FGeometry MyGeometry, const FPointerEvent& MouseEvent);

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
