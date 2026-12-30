#pragma once

#include "AcEscapeDismissable.h"
#include "AcGamepadWindow.h"
#include "AcTargetHud.h"
#include "Templates/Function.h"
#include "Types/SlateEnums.h"

#include "AcMapWindow.generated.h"

class UAcDungeonMapSurface;
struct FAcDungeonMapContext;
struct FMattekarMapPoiFeature;
class UAcMapModel;
class UAcMapSurface;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiConfirmation;
class UAcUiContextMenu;
class UAcUiDropdown;
class UAcUiLevelColumn;
class UAcUiStateBlock;
class UAcUiTextField;
class UAcUiWindowFrame;
class UBorder;
class UMattekarMapSubsystem;
class USizeBox;
class UHorizontalBox;
class UTextBlock;
struct FAcUiPayload;

/** What the Map's marker dialog is doing. */
enum class EAcMapMarkerDialog : uint8
{
	Closed,
	Add,
	Edit,
	Remove
};

/** What a right click on either tab was on: what its context menu offers, and where a new marker goes. */
struct FAcMapMenuContext
{
	/** On the dungeon tab (its floors and markers), else Dereth's map. */
	bool bDungeon = false;
	/** A spot a marker can go on: Dereth's at EastWest / NorthSouth; a dungeon floor's at Cell and Position. */
	bool bHasSpot = false;
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	uint32 Landblock = 0;
	uint16 Cell = 0;
	FVector Position{FVector::ZeroVector};
	/** The player's marker under the pointer, or empty. */
	FString MarkerId;
	/** The name of the location or marker under it, or empty. */
	FString Name;
	/** Where that location or marker is (Dereth: what "Copy coordinates" copies), else the spot's. */
	bool bHasPlace = false;
	double PlaceEastWest = 0.0;
	double PlaceNorthSouth = 0.0;
};

/**
 * The ADR 0026 world map window on the ADR 0046 kit: the kit's window frame ("Map"), zoom, follow and
 * settings controls in its title row (the settings menu holds "Zoom in when I click a location"), location
 * search and filters, and the map surface. A right click on the map opens its context menu (#4956): copy a place's
 * name or coordinates, add a marker there or where the player stands, and on one of the player's markers edit or
 * remove it. Add and Edit open a dialog over the map (name, note, icon, color; Save and Cancel), and Remove asks
 * there first. Escape cancels the dialog before the Map closes. Native C++ owns the tree: a configured
 * UMattekarMapSubsystem::MapWindowClass may subclass it, but one that authors its own tree is refused
 * (HasRequiredMapBindings) and the native window opens instead.
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcMapWindow : public UAcHudPanel, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	UAcMapWindow(const FObjectInitializer& ObjectInitializer);
	void InitializeMap(UMattekarMapSubsystem* InOwner);
	/** The native tree is built (a skin with its own tree is not). */
	bool HasRequiredMapBindings() const;
	/** Change presentation and update the preprocessor hit region synchronously. */
	void SetMapPresentationVisible(bool bVisible);
	bool IsMapPointerBlockingRegistered() const;
#if WITH_EDITOR
	/** Run the real Slate surface handlers against this constructed window. */
	bool RunPointerAcceptanceProbe(FString& OutResult);
	/** Verify the controls' accessible text, keyboard policy and follow states. */
	bool RunAccessibilityAcceptanceProbe(FString& OutResult);
#endif
	/** Follows the player's area for the dungeon tab. */
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual bool NativeSettleMeasure() override;
	/** Escape cancels the marker dialog (a pending Remove question is answered no before this). */
	bool DismissForEscape() override;
	/** The marker dialog is open (Add, Edit or Remove). */
	bool IsMarkerDialogOpen() const;
	virtual void DescribeForGamepad(FAcGamepadWindow& Out) override;
#if !UE_BUILD_SHIPPING
	/**
	 * Tooling (ac.Map.MarkerMenu, the UI gallery): open the right-click menu at the map's middle as a right click there
	 * does, for the player's marker MarkerId (empty: the spot EastWest, NorthSouth on Dereth's map). False, saying why,
	 * when the Map is not showing Dereth or the marker is unknown.
	 */
	bool OpenMarkerMenuForTooling(const FString& MarkerId, double EastWest, double NorthSouth, FString& OutResult);
#endif

	/** Tests: the menu's copies go here instead of the player's clipboard. */
	void SetClipboardForTesting(TFunction<void(const FString&)> InClipboard) { ClipboardForTesting = MoveTemp(InClipboard); }

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	/** Each open sizes the map from the viewport; a layout reset moves it but keeps its size. */
	virtual bool RestoresResizableSizeOnLayoutReset() const override { return false; }
	virtual void OnHudLayoutPointerCaptureChanged(bool bActive) override;

private:
	friend struct FAcUiModelTestAccess;

	/**
	 * The size a first open seeds, in layout units: 85% of the viewport's layout units (its pixels over
	 * ViewportScale, the DPI scale with UI Scale), at least the resize minimum but never past the viewport.
	 */
	static FVector2D ComputeFirstOpenSize(const FVector2D& ViewportPixels, float ViewportScale);
	UWidget* BuildHeaderActions();
	/** The settings menu's options: "Zoom in when I click a location". */
	UWidget* BuildSettingsMenuItems();
	/** Dereth's date beside the position (#10340), as much of it as the line has room for: the position goes first. */
	bool SyncDerethTime();
	/** Follow's accessible label (its tooltip too): what a press does now, or why it can't. */
	FText FollowLabel() const;

	UFUNCTION()
	void Refresh();
	UFUNCTION()
	void HandlePoiSearchCommitted(const FText& Text, ETextCommit::Type CommitMethod);
	void HandleButtonClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleFilterChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	/** The settings button: open its menu under it with the options as they are, or close it. */
	void ToggleSettingsMenu();
	/** The Recall button (#10120): open the list of recalls under it, or close it. A choice there asks for the recall. */
	void ToggleRecallMenu();
	void HandleRecallChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	void HandleClickZoomChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	void HandleRevealAllChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);

	// #4956, the marker context menu and dialog (AcMapWindowMarkers.cpp).
	/** The dialog over the map: a scrim holding a card with the form (in a confirmation, which asks Remove there). */
	UWidget* BuildMarkerDialog();
	/** A right click on Dereth's map: its menu for the spot and what is under it. */
	void HandleContextMenuRequested(double EastWest, double NorthSouth, const FMattekarMapPoiFeature& Under,
		const FVector2D& ScreenPosition);
	/** A right click on the dungeon page: its menu for the marker or floor under it. */
	void HandleDungeonContextMenu(const FAcDungeonMapContext& Context);
	/** Open the menu for MenuContext at ScreenPosition (absolute). */
	void OpenMarkerMenu(const FVector2D& ScreenPosition);
	void HandleMarkerMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	/** Where the player stands, as a place for a new marker (false when the position is unknown or off a floor). */
	bool FindPlayerSpot(FAcMapMenuContext& OutSpot) const;
	/** Open the dialog to add a marker at Target, or to edit MarkerId; Remove asks to remove MarkerId. */
	void OpenAddMarkerDialog(const FAcMapMenuContext& Target);
	void OpenEditMarkerDialog(const FString& MarkerId);
	void AskRemoveMarker(const FString& MarkerId);
	/** Close the dialog with nothing more stored (Cancel, Escape, the Map hiding, the marker going). */
	void CloseMarkerDialog();
	/** Save: add or update the marker from the form (a blank name is "Marker"), then close. */
	void SaveMarkerDialog();
	void HandleMarkerDialogButton(UAcUiButton& Button, const FAcUiPayload& Payload);
	/** Enter in the name or note saves. */
	UFUNCTION()
	void HandleMarkerFieldCommitted(const FText& Text, ETextCommit::Type CommitMethod);
	void HandleMarkerPromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void HandleMarkerPromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	/** Put Text on the clipboard (or the test's, SetClipboardForTesting) and say so on the status line ("Copied 12.3N, 45.6E."). */
	void CopyToClipboard(const FString& Text);

	// ADR 0058 section 6, the dungeon view (AcMapWindowDungeon.cpp): a "Dereth" / dungeon tab strip while the
	// player is in an enclosed area, the dungeon surface with its level column and personal markers (no locations).
	UWidget* BuildDungeonView();
	void BindDungeonView();
	void UnbindDungeonView();
	/** Each tick: the dungeon tab comes and goes with the player's area; the Map opens on it. */
	void SyncDungeonView();
	void ShowDungeonView(bool bShow);
	/** After Refresh: the title row, the coordinates line and the level column for the dungeon view. */
	void RefreshDungeonView();
	/** Zoom (+1 in, -1 out) or Follow (0) on the dungeon view. */
	void HandleDungeonControl(int32 ZoomSteps);
	FText DungeonFollowLabel() const;
	FText DungeonTitle() const;
	UFUNCTION()
	void HandleMapTabSelected(int32 TabIndex);
	/** The dungeon's map, else Dereth's. */
	void ShowMapTab(bool bDungeon);
	void DescribeDungeonView(FAcGamepadWindow::FView& Out);
	/** A gamepad's way back to the player, on whichever map shows the player now. */
	void GoToPlayer();
	void HandleLevelChosen(int32 Level);
	/** The dungeon page's marker requests: select (empty: let go), move. */
	void HandleDungeonMarkerSelected(const FString& Id);
	void HandleDungeonMarkerMoved(const FString& Id, uint16 Cell, const FVector& Position);

	UPROPERTY(Transient)
	TObjectPtr<UMattekarMapSubsystem> Owner = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcMapModel> BoundModel = nullptr;
	/** The authored size box the window manager places and resizes. */
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> MapFrame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiWindowFrame> WindowChrome = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcMapSurface> MapSurface = nullptr;
	/** Stands over the surface while the map is not ready (loading, not installed, broken). */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiStateBlock> MapState = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> MapCoordinates = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> MapDate = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UHorizontalBox> MapLineRow = nullptr;
	/** How wide the line under the map was when it was last laid out; 0 before that. */
	float MapLineWidth = 0.0f;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiTextField> MapPoiSearch = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> MapPoiReload = nullptr;
	/** The location filters, each carrying what it shows in its payload's Key. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiCheckBox>> PoiFilters;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> MapPoiDetails = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UBorder> MapPoiDetailsOverlay = nullptr;
	/** The right click's menu (MapMarkerMenu/Item0, ...). */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiContextMenu> MapMarkerMenu = nullptr;
	/** The dialog: its scrim over the map, its title, and the form in its confirmation. */
	UPROPERTY(Transient)
	TObjectPtr<UBorder> MapMarkerDialog = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> MapMarkerDialogTitle = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiConfirmation> MapMarkerPrompt = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiTextField> MapMarkerName = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiTextField> MapMarkerNote = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiDropdown> MapMarkerIcon = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiDropdown> MapMarkerColor = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> MapMarkerSave = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> MapMarkerCancel = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> MapZoomOut = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> MapZoomIn = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> MapFollow = nullptr;
	/** The title row's Recall button and the list of recalls under it. */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> MapRecall = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiContextMenu> MapRecallMenu = nullptr;
	/** The title row's settings button and the Map's options menu under it. */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> MapSettings = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiContextMenu> MapSettingsMenu = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiCheckBox> MapClickZoom = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiCheckBox> MapRevealAll = nullptr;
	/** The rows the dungeon tab hides: location search and filters. */
	UPROPERTY(Transient)
	TObjectPtr<UWidget> MapPoiSearchRow = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UWidget> MapPoiFilterRow = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UWidget> MapDungeonView = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcDungeonMapSurface> DungeonSurface = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiLevelColumn> DungeonLevels = nullptr;
	/** The player is in an enclosed area with a built map, and the dungeon tab exists. */
	bool bDungeonAvailable = false;
	bool bShowingDungeon = false;
	/** Shown since a gamepad last started on it. */
	bool bGamepadStarts = false;
	FText DungeonTabTitle;
	/** What the open (or last) menu was opened on. */
	FAcMapMenuContext MenuContext;
	/** Tests: SetClipboardForTesting. */
	TFunction<void(const FString&)> ClipboardForTesting;
	/** The dialog: adding at MarkerTarget, editing or removing MarkerDialogId, or closed. */
	EAcMapMarkerDialog MarkerDialog = EAcMapMarkerDialog::Closed;
	FAcMapMenuContext MarkerTarget;
	FString MarkerDialogId;
	/** The style a new marker starts in: the last one added, a gold pin at first (kept for this window). */
	FName DraftIconKey = NAME_None;
	FName DraftColorKey = NAME_None;
};
