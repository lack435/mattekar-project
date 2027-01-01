#pragma once

#include "CoreMinimal.h"
#include "AcInputActionCatalog.h"
#include "AcLayoutProfileStore.h"
#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "AcLinkStatusHoverButton.h"
#include "AcSettingsBindingButton.h"
#include "Types/SlateEnums.h"
#include "AcSettingsWidget.generated.h"

struct FMattekarLocalSettingsValues;
struct FMattekarEngineSettingsValues;
struct FAcPlayerOptionDefinition;

class UBorder;
class UButton;
class UCanvasPanel;
class UContentWidget;
class UHorizontalBox;
class UScrollBox;
class USizeBox;
class USafeZone;
class UScaleBox;
class UTextBlock;
class UVerticalBox;
class UWidget;
class UAcLinkStatusModel;
class UAcBrightnessCalibrationLayer;
class UAcUiThemePickerLayer;
class UOverlay;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiSlider;
class UAcUiStepper;
class UAcUiTabStrip;
class UAcUiTextField;
class UAcUiStateBlock;
class UAcSettingsPageBox;
class UAcUiConfirmation;
class UAcUiDropdown;
class UAcUiWindowManager;
struct FAcUiPayload;
enum class EAcLayoutProfileAction : uint8;
enum class EAcUiGround : uint8;
class UAcSettingsModel;
class UMattekarSettingsSubsystem;
class UAcSettingsWidget;

/** Committed UMG/native-fallback presentation over UAcSettingsModel. */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcSettingsWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void SetSettingsSubsystem(UMattekarSettingsSubsystem* InSubsystem);
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	UMattekarSettingsSubsystem* GetSettingsSubsystem() const { return SettingsSubsystem; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	UAcSettingsModel* GetSettingsModel() const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void ShowSystemRoot();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void ShowSettings(bool bDirectEntry, FName CategoryId = TEXT("Interface"));
	/** Search the open Settings as if Typed were typed; empty clears the search. */
	void SearchFor(const FString& Typed);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	bool HandleShellEscape(bool bByPad = false);
	/** The Credits page (#1809): Mattekar, the software it is built with, and the notices
	 * their licences ask for. Escape and Back return to the system menu. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void ShowCredits();
	bool IsShowingCredits() const { return Shell.bShowingCredits; }
	void FocusInitialControl();
	bool IsShowingSettings() const { return Shell.bShowingSettings; }
	FName GetActiveCategory() const { return Shell.ActiveCategory; }
	void HandleChoiceAdjustment(FName SettingId, int32 Delta);
	void BeginBindingCapture(FName ActionId, EAcInputBindingDevice Device,
		EAcInputBindingSlot BindingSlotValue);
	bool IsCapturingBinding() const { return BindingCapture.bActive; }
	bool HasCertificationLayout() const;
	bool IsCertificationLayoutContainedInSafeZone() const;
	bool AreCertificationActionsVisible() const;
	FVector2D GetCertificationLocalSize() const;
	int32 GetCertificationFocusableControlCount() const;
	int32 GetCertificationAccessibleControlCount() const;
	FString GetCertificationFocusedControl() const;
	/**
	 * ADR 0046 P5-4: a control tooling presses only when asked to (ac_ui allow_destructive): Quit Desktop, Exit
	 * Anyway, Return to Character Select, Apply (it writes the player's settings) and each layout action's Confirm
	 * (it writes the player's layout).
	 */
	bool IsDestructiveControl(const UWidget& Widget) const;
	uint32 GetAccessibilityAnnouncementSerial() const
	{
		return Presentation.AccessibilityAnnouncementSerial;
	}
	FText GetLastAccessibilityAnnouncement() const
	{
		return Presentation.LastAccessibilityAnnouncement;
	}

protected:
	virtual void NativeOnInitialized() override;
	/** The menu counts as HUD under the pointer while it shows (the world takes no hover there). */
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply NativeOnPreviewKeyDown(
		const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply NativeOnKeyUp(
		const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply NativeOnPreviewMouseButtonDown(
		const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnAnalogValueChanged(
		const FGeometry& InGeometry, const FAnalogInputEvent& InAnalogEvent) override;
	/** Authored subclasses receive model changes without the native fallback replacing their tree. */
	UFUNCTION(BlueprintImplementableEvent, Category = "Mattekar|Settings")
	void RefreshAuthoredPresentation();
	UFUNCTION(BlueprintImplementableEvent, Category = "Mattekar|Settings")
	void FocusAuthoredPresentation();
	/** Full authored trees opt in only after wiring the exposed model/controller API. */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Mattekar|Settings")
	bool SupportsAuthoredPresentation() const;
	virtual bool SupportsAuthoredPresentation_Implementation() const;

private:
	friend class FAcSettingsPadShell;
	friend class FAcSettingsPadPane;
	/** Gamepad play (#9506): the pad's layer asks this shell through PadShell, and its keys come here before the keyboard's. */
	void StartPad();
	void StopPad();
	void TickPad();
	/** The pad moves between the categories, the page and the buttons round them: no question or picker lies over them. */
	bool IsPadOnPages() const;
	bool HandlePadKey(const FKeyEvent& KeyEvent);
	bool HandlePadKeyOnPages(const FKeyEvent& KeyEvent);
	bool HandlePadKeyInPane(const FKeyEvent& KeyEvent);
	bool HandlePadKeyElsewhere(const FIntPoint& Way);
	/** B and Start leave Settings, so with changes waiting they ask first; the mouse and Escape do not. */
	void BuildLeaveQuestion(UVerticalBox& Panel);
	bool AskBeforeLeaving();
	void ShowLeaveQuestion(bool bShow);
	UFUNCTION() void HandleLeaveApply();
	UFUNCTION() void HandleLeaveDiscard();
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> LeaveQuestion = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> LeaveApplyButton = nullptr;
	bool bAsksBeforeLeaving = false;
	/** The page's category is marked while the pad leads: the focus outline may be anywhere else. */
	bool bMarksCategory = false;
	TSharedPtr<class IAcGamepadShell> PadShell;
	TSharedPtr<class FAcSettingsPadPane> PadPane;
	/** The -/+ buttons beside the sliders. */
	TArray<TWeakObjectPtr<UWidget>> StepButtons;

	/** Builds the native layout in a test world, which has no player to run initialization. */
	friend struct FAcSettingsWidgetTestAccess;

	/** Navigation and authored/native presentation mode for the settings shell. */
	struct FAcSettingsShellBehavior
	{
		FName ActiveCategory = TEXT("Interface");
		bool bShowingSettings = false;
		bool bShowingCredits = false;
		bool bDirectSettingsEntry = false;
		bool bRefreshing = false;
		bool bUsesNativeLayout = false;
		/** #2509: a page switch refreshes the page it shows once, so the deep link it sets does not refresh first. */
		bool bSwitchingPage = false;
	};

	/** Stateful key-capture transaction, including deferred conflict resolution. */
	struct FAcSettingsBindingCaptureBehavior
	{
		bool bActive = false;
		FName ActionId;
		EAcInputBindingDevice Device = EAcInputBindingDevice::KeyboardMouse;
		EAcInputBindingSlot Slot = EAcInputBindingSlot::Primary;
		FKey PendingModifierKey;
		bool bBareModifierEligible = false;
		bool bMultipleModifiers = false;
		FAcInputChord PendingConflictChord;
	};

	/**
	 * ADR 0046 P5-4: the Interface page's layout profile rows (AcSettingsWidgetLayoutProfile.cpp), refreshed
	 * when what they show may have changed: the world, the profile, the account default's version.
	 */
	struct FAcSettingsLayoutProfileBehavior
	{
		bool bRefreshed = false;
		bool bInWorld = false;
		uint32 Gid = 0u;
		int32 Generation = INDEX_NONE;
		bool bOwnProfile = false;
		bool bAccountDefaultReadOnly = false;
		/** #2590: the character's spell bar mode as last shown. */
		EAcSpellBarMode SpellBarMode = EAcSpellBarMode::Single;
		/**
		 * The other characters with a saved layout, as Copy Layout From offers them: this account's, then (#8052) this
		 * machine's other accounts' (AccountToken set).
		 */
		TArray<FAcLayoutCharacterProfile> Characters;
		/** #8052: a layout for new accounts is set on this machine. */
		bool bHasNewAccountDefault = false;
		/** What the last action said (also the footer status, which fades). */
		FText LastResult;
	};

	/** Transient visual and accessibility announcement state. */
	struct FAcSettingsPresentationBehavior
	{
		/**
		 * Re-lay-out when the applied text scale moves. Watched rather than pushed:
		 * preview, Apply, Cancel, and Defaults reach the player settings differently.
		 */
		float LastLaidOutTextScale = 1.0f;
		float StatusDismissSeconds = 0.0f;
		int32 LastStatusSerial = 0;
		int32 LastAnnouncedDisplayConfirmationSeconds = INDEX_NONE;
		uint32 AccessibilityAnnouncementSerial = 0u;
		FText LastAccessibilityAnnouncement;
		FString LastAnnouncedStatus;
		bool bChangedMarkersSuppressed = false;
		/** The bindings Controls' rows last showed, so another setting's change does not walk them. */
		TWeakObjectPtr<const UAcSettingsModel> RefreshedBindingsModel;
		uint64 RefreshedBindingsRevision = 0;
		/** The room the frame was last sized against (the scale box's layout size); zero before the first paint. */
		FVector2D FrameRoom{FVector2D::ZeroVector};
	};

	void BuildLayout(UContentWidget* AuthoredHost = nullptr);
	/**
	 * #9542: search every page's options (AcSettingsWidgetSearch.cpp). While the field over the rail has words, every
	 * page shows at once and lays out only the rows that match (UAcSettingsPageBox), under its category's name: the
	 * real rows, so a change made there is the page's own.
	 */
	/** The page title, centered, and the search field at the end of its line. */
	void BuildTitleLine();
	bool IsSearching() const;
	UFUNCTION() void HandleSearchTextChanged(const FText& Text);
	/** Search for the field's words from the pages' rows as they are now. */
	void RunSearch();
	/** Read what every page offers to be found, building the pages not built yet. */
	void ReadSearchPages();
	/** Lay out what was found, as far as it is offered now (a value may show or hide a row), its place kept. */
	void LayOutSearchResults();
	void MarkSearchResults();
	/** No search: the field empty and no page laid out, for the caller to show one. False when there was none. */
	bool StopSearch();
	/** Drop the pages, as RebuildSettingsRows, and search the new ones, the player's page keeping its place. */
	void RebuildSearchedRows();
	/** A binding changed: its page's rows again, or while searching only their values (the results stay put). */
	void ShowBindingChange();
	/** Defaults resets every page, so a search, which shows a few rows of some, has it off. */
	void RefreshDefaultsButton(bool bReady);
	/** The keyboard to the search field, where it can be used now. */
	bool FocusSearchField();
	bool IsSearchFieldFocused() const;
	bool FocusFirstSearchResult();
	/** The search's keys: Ctrl+F, and Enter or Down from the field to the first result. */
	bool HandleSearchKey(const FKeyEvent& KeyEvent);
	/** Other words players use for the option last added to SettingsRows. */
	void AddSearchWords(const FText& Words);
	/** SettingsRows' children from FirstRow on are one option, found and shown together. */
	void JoinSearchRows(int32 FirstRow, const FText& Name, const FText& Words = FText::GetEmpty());
	/** Row, a line of SettingsRows, says something of its whole section and shows with any of its options. */
	void AddSearchSectionNote(UWidget& Row);
	/**
	 * A line only a search shows, for an option that can't be changed now: its name, what it does and why it is off.
	 * StandsFor is the option's own row, which shows instead while it is offered; null when the page has none.
	 */
	void AddUnavailableRow(FName Name, const FText& Label, const FText& Description, const FText& Reason,
		const UWidget* StandsFor = nullptr);
	/** #8714: apply the skin's standard scroll bar to SettingsScroll and CreditsScroll (or restore defaults on leave). */
	bool ApplyScrollBarTheme();
	/** The Credits page's panel inside the frame (AcSettingsWidgetCredits.cpp). */
	void BuildCreditsPage(UVerticalBox* Main);
	/** Fill the Credits page from the staged manifest, once, when it is first shown. */
	void PopulateCredits();
	/**
	 * #2475 S3: the Credits rows wrap in their column of known width (the card's, less its padding and the list's kept
	 * scroll-bar room) from their first paint.
	 */
	void ApplyCreditsWrapWidth();
	/**
	 * Drops every built page and builds the active category's again (a text scale change, a binding change, Gameplay's
	 * options coming or going), while Settings shows.
	 */
	void RebuildSettingsRows();
	/**
	 * #2509: show the active category's page. A page's rows are built the first time it shows and kept, collapsed,
	 * while another page shows; showing it again refreshes its values from the model and its wrap widths, and builds
	 * no widget (a page kept over a close builds only its Slate).
	 */
	void ShowSettingsPage();
	/**
	 * #2591: while Settings shows a kept page, keep the shared scroll box's offset (held to the page's scrollable
	 * range) as that page's, for the next time it shows. Called as the page goes: a switch, the root, a close.
	 */
	void RememberPageScroll();
	/** #2591: the shared scroll box to the shown page's kept offset (the top for a page not shown before), unpainted. */
	void RestorePageScroll();
	/** Keyboard focus to the rail button of the active category. */
	void FocusActiveCategoryButton();
	/** The rail button of the active category (Interface's for an unknown one); null before the layout is built. */
	UAcUiButton* GetActiveCategoryButton() const;
	/**
	 * #8689: under a skin with window art (ACUI) the active category's rail button shows red and held down, so the open page
	 * reads as selected (gvbz standards/05_controls.md "Tabs"). Mattekar and Classic keep every rail button at rest.
	 */
	void ApplyCategorySelection();
	/**
	 * Build Category's page's widgets into a new rows box, out of the tree and collapsed, and keep it (ShowSettingsPage
	 * puts it in the tree). The shown page's rows pointer, focus lists and title are left as they were.
	 */
	void BuildPageWidgets(FName Category);
	/**
	 * #2511: build a little of the pages not built yet while the menu shows (AcSettingsWidgetPrebuild.cpp): one page's
	 * widgets a frame at most, Controls' binding rows a few at a time, then each page's Slate a row at a time, then the
	 * page into the tree (collapsed), all inside a small time budget.
	 */
	void TickPagePrebuild();
	/** The menu shows again: build pages ahead from a frame or two later. */
	void ResetPagePrebuild();
	/** Finish what building Category ahead left (its binding rows), before it shows. */
	void FinishPageBuiltAhead(FName Category);
	/** Category's next binding rows (at most MaxRows) into its kept page; true when every row is built. */
	bool AddBindingRowsAhead(FName Category, int32 MaxRows);
	/** Gameplay's page is built and no longer matches whether its options are available (they come with the world). */
	bool IsGameplayPageStale() const;
	/**
	 * #2509: the menu leaves the viewport: its pages leave the tree (their Slate goes with the shell's) but are kept,
	 * so the next open builds no page's Slate until that page shows, and no page's widgets at all.
	 */
	void DetachSettingsPages();
	/** Drops every built page's rows and every pointer into them (RebuildSettingsRows' first step). */
	void ClearSettingsRows();
	/** The shell's own keyboard-reachable controls, before any page's rows add theirs. */
	void ResetFocusLists();
	/** Per-category row builders dispatched from RebuildSettingsRows (one Shell.ActiveCategory each). */
	void RebuildPresentationRows();
	void RebuildGraphicsRows();
	void RebuildControlsRows();
	/** Category's binding rows not built yet (at most MaxRows) into SettingsRows; true when all are. */
	bool AddBindingRows(FName Category, int32 MaxRows);
	/** Whether Category has binding rows still to build. */
	bool HasBindingRowsLeft(FName Category) const { return Prebuild.BindingRows.Contains(Category); }
	/** #3698: a binding category's heading (and its line, for the mode-bound ones) into SettingsRows. */
	void AddBindingCategoryHeading(EAcInputCategory Category, bool bGamepadPage);
	/** #3698: a binding row's line naming the mode-specific actions that win its keys, and where; collapsed when none. */
	void RefreshBindingLayerNote(FName ActionId, UTextBlock& Note, const UAcSettingsModel& Model) const;
	void RebuildInterfaceRows();
	void RebuildAccessibilityRows();
	void RebuildAudioRows();
	/** ADR 0046 P5-4: Edit HUD and the layout profile actions, each asking first (AcSettingsWidgetLayoutProfile.cpp). */
	void AddLayoutProfileRows();
	/** #2340: the nameplate rows in Interface, their reset and their refresh (AcSettingsWidgetNameplates.cpp). */
	void AddNameplateRows();
	void ClearNameplateRowWidgets();
	void RefreshNameplateRows(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/**
	 * ADR 0062 section 11 (AcSettingsWidgetSeason.cpp): Presentation's Season rows -- the mode (Automatic, Choose or Off,
	 * a segmented strip), under it Automatic's pace or Choose's season, and a status line describing the draft -- each
	 * collapsed while ac.Seasons.Available is off.
	 */
	void AddSeasonRows();
	/** A Season row whose control is Strip, a segmented strip, filling the choice rows' control column. */
	UHorizontalBox* MakeSeasonStripRow(FName Name, const FText& Label, const FText& Description, UAcUiTabStrip& Strip,
		float ColumnWidthUnits = SettingsChoiceColumnWidth);
	void ClearSeasonRowWidgets();
	void RefreshSeasonRows(const FMattekarLocalSettingsValues& Draft, const FMattekarLocalSettingsValues& Committed);
	/** A mode segment: only the mode changes, except that Choose starts on the season the world wears now. */
	UFUNCTION() void HandleSeasonModeSelected(int32 TabIndex);
	/** A season segment of Choose's row. */
	UFUNCTION() void HandleSeasonChosenSelected(int32 TabIndex);
	/**
	 * #2345: Interface's last section, EXPERIMENTAL, its Estimated Effects on Nameplates row and (#7818) the icons' size
	 * slider (AcSettingsWidgetNameplates.cpp).
	 */
	void AddExperimentalRows();
	void RefreshExperimentalRows(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/** #2409: the floating combat text's filters for numbers on you, in Interface (AcSettingsWidgetCombatText.cpp). */
	void AddFloatingCombatTextFilterRows();
	void ClearFloatingCombatTextFilterRowWidgets();
	void RefreshFloatingCombatTextFilterRows(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/** #4679: Graphics' video memory meter (AcSettingsWidgetVideoMemory.cpp): refreshed with the page, and once a
	 *  second while it shows, as the world's use moves. */
	void AddVideoMemoryRow();
	void RefreshVideoMemoryRow(const UAcSettingsModel& Model);
	void TickVideoMemoryRow();
	/** #2400: the low-health warning rows in Interface (AcSettingsWidgetLowHealth.cpp). */
	/** #9967: the terrain highlights' colours and opacity, under their own rows (AcSettingsWidgetTerrainHighlights.cpp). */
	void AddTerrainHighlightLookRows();
	void ClearTerrainHighlightLookRowWidgets();
	void RefreshTerrainHighlightLookRows(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	void AddLowHealthWarningRows();
	void ClearLowHealthWarningRowWidgets();
	void RefreshLowHealthWarningRows(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/** #8415: Controls' default camera distance rows (AcSettingsWidgetCameraDistance.cpp). */
	/** AcSettingsWidgetGamepad.cpp (#9506). */
	void RebuildGamepadRows();
	/** The Gamepad page is there while ac.Gamepad is on: its rail button, and the pad's rows on it instead of Controls. */
	void FollowGamepadSwitch();
	bool IsGamepadCapture() const;
	/** What a pad binding just made leaves behind: the default action whose button it took, or its own default back. */
	FText DescribeGamepadChange(FName ActionId, const FAcInputChord& Chord) const;
	void ClearGamepadRowWidgets();
	void RefreshGamepadRows(const FMattekarLocalSettingsValues& Draft, const FMattekarLocalSettingsValues& Committed);
	void EditGamepadDraft(TFunctionRef<void(struct FAcGamepadSettings&)> Edit);
	void AddDefaultCameraDistanceRows();
	void ClearDefaultCameraDistanceRowWidgets();
	void RefreshDefaultCameraDistanceRows(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/** #7636: Interface's theme rows, the current theme and Choose Theme (AcSettingsWidgetThemePicker.cpp). */
	void AddThemeRows();
	/** #8689: the theme row's value and the ACUI Background Color row (shown only while ACUI is the draft's theme). */
	void RefreshThemeRows(const FMattekarLocalSettingsValues& Draft, const FMattekarLocalSettingsValues& Committed);
	static FText AcuiGroundText(EAcUiGround Ground);
	/**
	 * #8689: whether the ACUI-only rows show (Background Color, the Compass's terrain layers): ACUI is the draft's theme,
	 * so a theme picked in this session counts before Apply. A hidden row keeps its saved value.
	 */
	static bool IsAcuiDraftTheme(const FMattekarLocalSettingsValues& Draft);
	/** The item tooltip's comparison row in Interface (AcSettingsWidgetItemTooltip.cpp). */
	void AddItemTooltipComparisonRow();
	/** #8701: Interface's Examine Preview row (AcSettingsWidgetItemTooltip.cpp). */
	void AddExaminePreviewRow();
	void RefreshExaminePreviewRow(const FMattekarLocalSettingsValues& Draft, const FMattekarLocalSettingsValues& Committed);
	void ClearItemTooltipComparisonRowWidgets();
	void RefreshItemTooltipComparisonRow(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/** #8221: Experimental's Color Items by Cantrip row (AcSettingsWidgetItemTooltip.cpp); cleared with the comparison row. */
	void AddColorItemsByCantripRow();
	void RefreshColorItemsByCantripRow(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/** #8553: Experimental's Show Recklessness on Missile row (AcSettingsWidgetItemTooltip.cpp); cleared with the comparison row. */
	void AddRecklessnessOnMissileRow();
	void RefreshRecklessnessOnMissileRow(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/** #7751: the Examine spell descriptions choice row in Interface (AcSettingsWidgetItemTooltip.cpp). */
	void AddExamineSpellDescriptionsRow();
	/** ADR 0058: the dungeon map reveal row in Interface (AcSettingsWidgetDungeonMap.cpp). */
	void AddDungeonMapRevealAllRow();
	/** Graphics' Let the Screen Turn Off row (AcSettingsWidgetScreenSleep.cpp, #9170). */
	void AddLetScreenTurnOffRow();
	void RefreshLetScreenTurnOffRow(const FMattekarLocalSettingsValues& Draft, const FMattekarLocalSettingsValues& Committed);
	/** Interface's Window Docking row (AcSettingsWidgetWindowDocking.cpp). */
	void AddWindowDockingRow();
	void ClearWindowDockingRowWidgets();
	void RefreshWindowDockingRow(const FMattekarLocalSettingsValues& Draft, const FMattekarLocalSettingsValues& Committed);
	/** Interface's Open Inventory When Looting row (AcSettingsWidgetWindowDocking.cpp, #8672). */
	void AddOpenInventoryWhenLootingRow();
	void ClearOpenInventoryWhenLootingRowWidgets();
	void RefreshOpenInventoryWhenLootingRow(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/** Interface's Allow Mods to Act on Protected Items row (AcSettingsWidgetWindowDocking.cpp, #10610). */
	void AddAllowModsProtectedItemsRow();
	void ClearAllowModsProtectedItemsRowWidgets();
	void RefreshAllowModsProtectedItemsRow(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	void ClearDungeonMapRevealAllRowWidgets();
	void RefreshDungeonMapRevealAllRow(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/** #8743: the Compass rotation row in Interface (AcSettingsWidgetDungeonMap.cpp). */
	void AddRotateCompassRow();
	void AddEnableFindTargetRow();
	/** #8743: Compass Impassable Terrain and Compass Contour Lines, under Rotate Compass with Character. */
	void AddCompassTerrainRows();
	/** ADR 0060: Gameplay's Modern Behaviour group (AcSettingsWidgetModernBehaviours.cpp). */
	void AddModernBehaviourRows();
	void ClearModernBehaviourRowWidgets();
	void RefreshModernBehaviourRows(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/** One action's row: its description and its button, in a kit confirmation that asks in its place. */
	UAcUiConfirmation* AddLayoutProfileActionRow(FName Name, const FText& Label, const FText& Description,
		bool bDestructive, TObjectPtr<UAcUiButton>& OutButton, UWidget* Leading = nullptr);
	/** Enable each row from the profile's state, and offer the account's other characters. */
	void RefreshLayoutProfileRows(bool bForce);
	/** #2440: the brightness calibration as a layer over the frame (AcSettingsWidgetCalibration.cpp). */
	void BuildBrightnessCalibration(UOverlay& Root);
	bool IsBrightnessCalibrationOpen() const;
	/** #7636: the theme picker as a layer over the frame (AcSettingsWidgetThemePicker.cpp). */
	void BuildThemePicker(UOverlay& Root);
	bool IsThemePickerOpen() const;
	/** Close the picker as Cancel would; true when it was open. */
	bool CancelThemePicker();
	/** The window manager whose profile the rows act on (the world's; a test's override). */
	UAcUiWindowManager* FindLayoutWindowManager() const;
	/** Why Action's control is off now (out of world, nothing to revert, a newer default, no one to copy); empty: on. */
	FText FindLayoutActionBlock(EAcLayoutProfileAction Action) const;
	/**
	 * Ask Action's question in its row (SourceGid: Copy's character, SourceAccount its account, empty for this one);
	 * an action that is off says why instead.
	 */
	void AskLayoutProfileAction(EAcLayoutProfileAction Action, uint32 SourceGid = 0u,
		const FString& SourceAccount = FString());
	/** Run Action through the window manager and say how it went; false when refused. */
	bool RunLayoutProfileAction(EAcLayoutProfileAction Action, uint32 SourceGid,
		const FString& SourceAccount = FString());
	/** #8052: the characters Copy Layout From offers (LayoutProfile.Characters) for the window manager's profile. */
	TArray<FAcLayoutCharacterProfile> ListLayoutCopySources(const FAcLayoutProfileStore& Store) const;
	void HandleLayoutPromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void HandleLayoutPromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	/** Answer every pending layout question no; true when one was pending (Escape answers it first). */
	bool DismissLayoutPrompts();
	/**
	 * #2590 (AcSettingsWidgetSpellBarMode.cpp): the HUD Layout section's Spell Bar Mode choice row, per character and
	 * applied at once like the layout actions beside it. Single -> Split asks first under the row; Split -> Single asks
	 * nothing (the split arrangement is kept, unused).
	 */
	void AddSpellBarModeRow();
	/** The row's value from the profile (or the question's draft while it asks), off out of the world. */
	void RefreshSpellBarModeRow();
	/** An arrow of the row: either one moves to the other mode. */
	void HandleSpellBarModeStep();
	void HandleSpellBarModePromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void HandleSpellBarModePromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void RebuildGameplayRows();
	/** One gameplay option's toggle row and its value line (#2534: under its section's heading). */
	void AddGameplayOptionRow(const FAcPlayerOptionDefinition& Definition);
	/** Graphics rows split out of RebuildSettingsRows (ADR 0042 upscaler + latency rows). */
	void AddUpscalerRows();
	void AddEnvironmentQualityRows();
	void RefreshFromModel();
	/** #2509: every built row's value from the model (RefreshFromModel's part for a shown page). */
	void RefreshPageRows(const UAcSettingsModel& Model);
	/** Refresh the page's rows when ac.Seasons.Available changed since the Season rows last showed it (NativeTick). */
	void FollowSeasonAvailability();
	/** #10611: Rynth Window Size under UI Scale, shown only while Rynth plugins are enabled or connected. */
	void AddRynthWindowSizeRow();
	void ClearRynthWindowSizeRowWidgets();
	void RefreshRynthWindowSizeRow(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	bool AreRynthPluginsInUse() const;
	void FollowRynthAvailability();
	/** Choice/quality rows split out of RefreshFromModel (AcSettingsWidgetPresentationRows.cpp). */
	void RefreshChoiceRows();
	/** Accessible (spoken) text for every control, split out of RefreshFromModel. */
	void RefreshAccessibleText();
	/** Value text + spoken state for one choice row; shared by RefreshFromModel and helpers. */
	void SetChoiceRow(FName Id, const FText& Label, const FText& Value,
		const FText& DefaultValue, const FText& Description, bool bChanged);
	void RefreshEnvironmentAndUpscalerChoices(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed);
	/**
	 * Frame Generation, Low Latency and VSync together (ADR 0042 stage 3): the frame
	 * generator follows the resolved upscaler and forces the other two, so their rows are
	 * refreshed from one resolution of the draft.
	 */
	void RefreshFrameGenerationRows(const FMattekarLocalSettingsValues& Draft,
		const FMattekarLocalSettingsValues& Committed,
		const FMattekarEngineSettingsValues& DraftEngine,
		const FMattekarEngineSettingsValues& CommittedEngine);
	/** #9822: in Borderless the desktop's size, which nothing here changes; else the size drafted for the mode. */
	void RefreshResolutionRow(const FMattekarEngineSettingsValues& DraftEngine,
		const FMattekarEngineSettingsValues& CommittedEngine);
	/**
	 * A choice row the machine cannot act on: its stepper's arrows go off (SetStepsAvailable) and the
	 * name between them carries the reason in muted text instead of a value.
	 */
	void SetChoiceRowEnabled(FName Id, bool bEnabled);
	/** A choice row's arrow (#2397: a kit stepper in Choice mode, its payload's Key the setting id). */
	void HandleChoiceStepRequested(UAcUiStepper& Stepper, int32 Direction);
	bool FocusDeepLinkedSetting(FName SettingId);
	/**
	 * #2397: a kit word button for the shell (ADR 0046 section 6): shell-focusable at the Settings surface's
	 * density, then its role and label, before anything builds it. Its label is what a screen reader says, never
	 * its tooltip (#2317); a row that has more to say sets the accessible label or tooltip itself.
	 */
	UAcUiButton* MakeActionButton(FName Name, const FText& Label, bool bPrimary = false,
		bool bDestructive = false);
	/** A slider row's - or + (#2397): a Compact kit glyph button, built as MakeActionButton's. */
	UAcUiButton* MakeStepButton(FName Name, const FText& Glyph, const FText& AccessibleLabel);
	/**
	 * Width of every row's label/description column, and of the bindings name column.
	 * Sized so the longest English row label ("Horizontal Look Sensitivity") sits on one
	 * line at Text Scale 1.0; MakeRowLabel still wraps as a safety net for a longer
	 * localisation or a larger Text Scale.
	 */
	static constexpr float SettingsCopyColumnWidth = 340.0f;
	/** Gap between the copy column and the first control, so long labels never touch it. */
	static constexpr float SettingsCopyColumnGutter = 12.0f;
	/** Fixed column for a slider's readout: the longest is "Unlimited", plus a marker. */
	static constexpr float SettingsValueColumnWidth = 86.0f;
	/** The Frame Rate Limit's readout (#9358): "Match display (144)" and its marker. Its slider gives up the room. */
	static constexpr float SettingsFrameRateValueColumnWidth = 160.0f;
	/** The Frame Rate Limit slider's last position, Unlimited. */
	static constexpr float FrameRateSliderUnlimited = 250.0f;
	static float FrameRateLimitToSlider(float Limit);
	static float SliderToFrameRateLimit(float Position);
	FText GetDraftFrameRateLimitText() const;
	void StepFrameRateLimit(float Delta);
	/**
	 * A choice row's stepper, and a toggle row's check box column (#2468): its arrows and a value as long as "Not
	 * available in the editor" between them; a longer value is cut short with an ellipsis.
	 */
	static constexpr float SettingsChoiceColumnWidth = 300.0f;
	/** The Season Wear row's control column: four segments need more than a stepper's column. */
	static constexpr float SettingsSeasonWearColumnWidth = 440.0f;
	/** Width of one binding button cell, shared by the buttons and their column headers. */
	static constexpr float BindingCellWidth = 104.0f;
	/**
	 * Category rail column at Text Scale 1.0, and the gap to the content beside it. The
	 * rail holds the longest label ("Accessibility"), so it has to grow with the text it
	 * carries -- a fixed column let that label spill over its button at 150%. Applied at
	 * refresh rather than at build so a live scale change lands without a rebuild.
	 */
	static constexpr float CategoryRailWidth = 170.0f;
	static constexpr float CategoryRailGutter = 18.0f;
	/** The search field on the title line; a short question fits. */
	static constexpr float SearchFieldWidth = 340.0f;
	void ApplyCategoryRailWidth();
	void ApplyFooterSpacing();
	/** #8689: the header rule shows only on a card without skin window art (ACUI's title bar stands in for it). */
	void ApplyHeaderRuleTheme();
	/** Name of the focused settings control, so a rebuild can hand focus back. */
	FName FocusedControlName() const;
	void RestoreFocusByName(FName ControlName);
	UPROPERTY(Transient) TArray<TObjectPtr<USizeBox>> CategoryWidthBoxes;
	/**
	 * The size the settings page asks for at Text Scale 1.0 (#2397, the user's "make the settings UI quite a bit
	 * larger": it was 1080 x 560), so its rows and copy column breathe and its scroll area has room to fill. Each
	 * side is held to the room the viewport leaves (ApplyFrameSizeForMode), never under its minimum: the width the
	 * widest rows need (the category rail, the copy column and four binding cells) and a height that still shows a
	 * few rows. Under the minimum the shell's scale box shrinks the card to fit, as it always did.
	 */
	static constexpr float SettingsFrameWidth = 1440.0f;
	static constexpr float SettingsFrameHeight = 820.0f;
	static constexpr float SettingsFrameMinWidth = 1040.0f;
	static constexpr float SettingsFrameMinHeight = 480.0f;
	/** Size the frame for the page from the room it has (the scale box's), when that room changed; see NativeTick. */
	void UpdateFrameRoom();
	/** The system-menu root is a title and its buttons; it needs none of that width. */
	static constexpr float SystemMenuFrameWidth = 400.0f;
	/** The Credits page is prose: a reading measure, at the settings page's height. */
	static constexpr float CreditsFrameWidth = 720.0f;
	/**
	 * A layout constant in scaled units. Every fixed column on this surface holds text,
	 * so each one has to grow with Text Scale or the text simply draws outside it.
	 */
	static float ScaledUnits(float BaseUnits);
	/**
	 * bFillRow chooses which side of the row absorbs the slack, and exactly one side
	 * must. A slider needs the remainder for its track, so its copy takes a fixed
	 * column. A checkbox is a fixed dot: giving the copy the fixed column there left
	 * the description wrapped narrow with the rest of the row empty beside it, so the
	 * copy fills and the control settles on the right edge -- where a slider row's "+"
	 * already sits, so the two line up rather than diverging.
	 */
	void AddCopyColumn(UHorizontalBox* Row, UVerticalBox* Copy, FName Name,
		bool bFillRow = false);
	/**
	 * A toggle or choice row's control column (#2468): fixed at SettingsChoiceColumnWidth, Control at its right edge,
	 * so a check box ends where a stepper's arrows do and the copy beside it has a width known before any paint.
	 */
	void AddControlColumn(UHorizontalBox* Row, UWidget* Control, FName Name, float VerticalPadding,
		float WidthUnits = SettingsChoiceColumnWidth);
	/** The control column's padding either side: the copy's reserve and the shared right edge both use it. */
	static constexpr float SettingsControlColumnPadding = 5.0f;
	/** #2468: a row's copy column and the width it gets, a fixed one or the row's less Reserve. */
	struct FCopyColumn
	{
		TWeakObjectPtr<UVerticalBox> Copy;
		float FixedWidth = 0.0f;
		float Reserve = 0.0f;
	};
	/** The page's rows with a copy column, by row; reset with the rows. */
	TMap<TWeakObjectPtr<UWidget>, FCopyColumn> CopyColumns;
	/**
	 * #2468: every wrapping text block on the page gets its column's width before its first paint (the engine's
	 * automatic wrap takes its last paint's, so a new page's text wrapped a frame late and its rows jumped), and the
	 * scroll bar keeps its room, so the rows' width never depends on whether the page scrolls. Run after the rows
	 * are built and whenever the frame's width changes.
	 */
	void ApplyRowWrapWidths();
	/** The rows' width in layout units for the frame's applied width: the frame less its padding, the rail and the bar's room. */
	float SettingsRowsWidth(float ScrollBarRoom) const;
	/** #2468: before the first paint, the room from the viewport's size, so the card is sized once (UpdateFrameRoom corrects it). */
	void SeedFrameRoom();
	/**
	 * A slider row (#2397): its copy, a Compact "-", the kit slider, its fixed text readout and a Compact "+", each
	 * control shell-focusable. Names: <Name>Down, <Name>Slider, <Name>Value, <Name>Up.
	 */
	UHorizontalBox* MakeSliderRow(FName Name, const FText& Label,
		const FText& Description, TObjectPtr<UAcUiSlider>& OutSlider,
		TObjectPtr<UTextBlock>& OutValue,
		float MinValue, float MaxValue, float Step, float ValueColumnWidth = SettingsValueColumnWidth);
	/**
	 * A toggle row (#2397): its label and description in the copy column, a shell-focusable kit check box <Name>Check,
	 * and just left of the box its unapplied-change marker <Name>Changed (SetToggleChanged). No On/Off line: the box
	 * says it.
	 */
	UHorizontalBox* MakeToggleRow(FName Name, const FText& Label,
		const FText& Description, TObjectPtr<UAcUiCheckBox>& OutCheckBox);
	/**
	 * A choice row (#2397): its copy, then a shell-focusable kit stepper in Choice mode, <Name>Choice, whose arrows ask
	 * HandleChoiceAdjustment to move SettingId's draft (tooling: <Name>Choice/Decrease, /Value, /Increase).
	 * A non-empty Tooltip is the whole row's tooltip ("Label. Tooltip"): the explanation past the caption.
	 */
	UHorizontalBox* MakeChoiceRow(FName Name, FName SettingId,
		const FText& Label, const FText& Description, const FText& Tooltip = FText::GetEmpty());
	UHorizontalBox* MakeBindingRow(const FAcInputActionDefinition& Definition, bool bGamepadPage);
	/** Column headers sized to match MakeBindingRow's cells exactly. */
	UHorizontalBox* MakeBindingHeader(bool bGamepadPage);
	bool HandleCapturedChord(const FAcInputChord& Chord);
	/** A binding button's label and accessible label from the model's draft, each set only when its words change. */
	void RefreshBindingButton(UAcSettingsBindingButton& Button, const UAcSettingsModel& Model);
	bool FocusBindingButton(FName ActionId, EAcInputBindingDevice Device,
		EAcInputBindingSlot BindingSlotValue);
	void CancelBindingCapture(const FText& Status = FText::GetEmpty());
	/**
	 * #2637: outside a capture, clear the binding of the binding button that holds the keyboard (Delete or
	 * Backspace on it); false when none does, or a capture or conflict question is open.
	 */
	bool ClearFocusedBinding();
	/** #9506: the pad binding button that holds the keyboard; null for a key's or none. */
	const UAcSettingsBindingButton* FindFocusedGamepadBinding() const;
	/**
	 * #2637: the binding capture's prompt (its line; Clear and Cancel while a capture waits, Replace and Cancel on a
	 * conflict), built once into Panel, the Settings page's footer over the status line, so it shows wherever the
	 * page is scrolled.
	 */
	void BuildBindingCapturePrompt(UVerticalBox& Panel);
	/** #2637: a capture prompt's own button (Clear, Cancel) is under ScreenPosition, so a press there is not a binding. */
	bool IsCapturePromptButtonAt(const FVector2D& ScreenPosition) const;
	void SetCategory(FName CategoryId);
	void AnnounceAccessibility(const FText& Announcement);
	/** Text, marker colour and spoken phrasing for one row's current value. */
	void SetRowValue(UTextBlock* Label, const FText& Value, bool bChanged);
	/** A toggle row's unapplied-change marker beside its check box: the accent " *" while changed, collapsed otherwise. */
	void SetToggleChanged(UAcUiCheckBox* CheckBox, bool bChanged);
	/** A held-off toggle's reason line (VSync under Frame Generation, Headphones under Faithful): muted, shown only then. */
	void SetToggleDisabledReason(UTextBlock* Reason, bool bDisabled, const FText& Text);
	/** Size the frame for the settings page; let the system-menu root take a narrow card. */
	void ApplyFrameSizeForMode();
	/** Drives the transient-status hold and fade; see NativeTick. */
	void TickStatusDismissal(float DeltaSeconds);
	/** Drop an in-flight fade when the surface is shown, so it cannot come back faded. */
	void ResetStatusPresentation();
	/** Bind the quiet ADR 0039 System-menu line to the current domain model. */
	void EnsureLinkStatusBinding();
	/** Refresh the quiet latency line and its shared Mattekar tooltip detail. */
	void RefreshLinkStatus();
	/**
	 * #2259: the scrim takes no press; the pointer blocker under it does, everywhere but over the HUD menu
	 * bar's System Menu button while the shell shows its root (FindPointerPassThrough), so that button, in
	 * the HUD band below, takes the press and closes the shell as Escape does there.
	 */
	void UpdatePointerPassThrough();
	/** The button the blocker leaves open now, or null: on a page, during a binding capture, or with no bar shown. */
	const UWidget* FindPointerPassThrough() const;
	/**
	 * Size's rect less Hole, as up to four rects (above, below, left, right; empty ones left out). False, and
	 * all of it, when Hole misses the rect.
	 */
	static bool SplitAroundHole(const FVector2D& Size, const FBox2D& Hole, TArray<FBox2D>& OutPieces);
	/** Seconds a transient status stays fully opaque before it starts fading. */
	static constexpr float StatusHoldSeconds = 2.0f;
	/** Seconds the fade itself takes once the hold expires. */
	static constexpr float StatusFadeSeconds = 0.5f;
	UFUNCTION() void HandleResume();
	UFUNCTION() void HandleLinkStatusChanged();
	UFUNCTION() void HandleOpenSettings();
	UFUNCTION() void HandleEditHud();
	UFUNCTION() void HandleOpenCredits();
	/** #7423: close the menu and open the feedback window. */
	UFUNCTION() void HandleOpenFeedback();
	UFUNCTION() void HandleReturnToCharacterSelect();
	UFUNCTION() void HandleQuitDesktop();
	UFUNCTION() void HandleRetryQuitDesktop();
	UFUNCTION() void HandleResumeAfterQuitFailure();
	UFUNCTION() void HandleExitAnyway();
	UFUNCTION() void HandleCategoryPresentation();
	UFUNCTION() void HandleCategoryInterface();
	UFUNCTION() void HandleCategoryGraphics();
	UFUNCTION() void HandleCategoryControls();
	UFUNCTION() void HandleCategoryGamepad();
	UFUNCTION() void HandleCategoryAccessibility();
	UFUNCTION() void HandleCategoryAudio();
	UFUNCTION() void HandleCategoryGameplay();
	UFUNCTION() void HandleApply();
	UFUNCTION() void HandleCancel();
	/** Escape's and Cancel's next step back; from a search, back to its page first when bFromSearch. */
	bool StepBack(bool bFromSearch, bool bByPad = false);
	/** Drops the draft and goes back to the menu, or closes it. */
	void LeaveSettings();
	UFUNCTION() void HandleDefaults();
	UFUNCTION() void HandleResetHudLayout();
	UFUNCTION() void HandleRevertLayout();
	UFUNCTION() void HandleSaveDefaultLayout();
	UFUNCTION() void HandleCopyLayout();
	UFUNCTION() void HandleSaveNewAccountLayout();
	UFUNCTION() void HandleClearNewAccountLayout();
	UFUNCTION() void HandleDetectRecommendedGraphics();
	/** #3699: Controls' Reset to Modern / Reset to Classic, into the draft. */
	UFUNCTION() void HandleResetBindingsModern();
	UFUNCTION() void HandleResetBindingsClassic();
	UFUNCTION() void HandleSaveBindingProfileAs();
	UFUNCTION() void HandleSaveBindingProfileName();
	UFUNCTION() void HandleBindingProfileNameCommitted(const FText& Text, ETextCommit::Type Commit);
	void HandleBindingProfileStep(UAcUiStepper& Stepper, int32 Direction);
	void AddBindingProfileRows();
	bool DismissBindingProfileName();
	/** #3700: import the chosen retail keymap into the draft. */
	UFUNCTION() void HandleImportKeymap();
	void HandleKeymapStepRequested(UAcUiStepper& Stepper, int32 Direction);
	/** #3699 / #3700: Controls' reset and import rows, above the binding rows (AcSettingsWidgetKeymapImport.cpp). */
	void AddBindingPresetRows();
	void ClearBindingPresetControls();
	void RefreshKeymapChoice();
	void RefreshBindingPresetControls(bool bCanChangeDraft);
	UFUNCTION() void HandleCalibrateBrightness();
	UFUNCTION() void HandleChooseTheme();
	/** Hold the live preview for the duration of a reflowing slider drag. */
	UFUNCTION() void HandleScaleDragBegin();
	UFUNCTION() void HandleScaleDragEnd();
	UFUNCTION() void HandleUiScaleChanged(float Value);
	UFUNCTION() void HandleRynthWindowSizeChanged(float Value);
	UFUNCTION() void HandleTextScaleChanged(float Value);
	UFUNCTION() void HandleEffectsVolumeChanged(float Value);
	UFUNCTION() void HandleWorldVolumeChanged(float Value);
	UFUNCTION() void HandleAmbienceVolumeChanged(float Value);
	UFUNCTION() void HandleWeatherVolumeChanged(float Value);
	UFUNCTION() void HandleInterfaceVolumeChanged(float Value);
	UFUNCTION() void HandleMusicVolumeChanged(float Value);
	UFUNCTION() void HandleReduceFlashesChanged(bool bChecked);
	UFUNCTION() void HandleFloatingCombatTextMissesChanged(bool bChecked);
	UFUNCTION() void HandleFloatingCombatTextHideSelfEvadesChanged(bool bChecked);
	UFUNCTION() void HandleFloatingCombatTextHideNoDamageTakenChanged(bool bChecked);
	UFUNCTION() void HandleFloatingCombatTextHideSelfResistsChanged(bool bChecked);
	UFUNCTION() void HandleFloatingCombatTextHideTargetEvadesChanged(bool bChecked);
	UFUNCTION() void HandleFloatingCombatTextHideNoDamageDealtChanged(bool bChecked);
	UFUNCTION() void HandleFloatingCombatTextHideTargetResistsChanged(bool bChecked);
	UFUNCTION() void HandleNameplateHostilesChanged(bool bChecked);
	UFUNCTION() void HandleNameplatePlayersChanged(bool bChecked);
	UFUNCTION() void HandleNameplateNpcsChanged(bool bChecked);
	UFUNCTION() void HandleNameplateDistanceChanged(float Value);
	UFUNCTION() void HandleNameplateDistanceDown();
	UFUNCTION() void HandleNameplateDistanceUp();
	UFUNCTION() void HandleNameplateEffectIconSizeChanged(float Value);
	UFUNCTION() void HandleNameplateEffectIconSizeDown();
	UFUNCTION() void HandleNameplateEffectIconSizeUp();
	UFUNCTION() void HandleLowHealthWarningChanged(bool bChecked);
	UFUNCTION() void HandleItemTooltipComparisonChanged(bool bChecked);
	UFUNCTION() void HandleExaminePreviewChanged(bool bChecked);
	UFUNCTION() void HandleColorItemsByCantripChanged(bool bChecked);
	UFUNCTION() void HandleRecklessnessOnMissileChanged(bool bChecked);
	void HandleModernBehaviourChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	UFUNCTION() void HandleDungeonMapRevealAllChanged(bool bChecked);
	UFUNCTION() void HandleRotateCompassChanged(bool bChecked);
	UFUNCTION() void HandleEnableFindTargetChanged(bool bChecked);
	UFUNCTION() void HandleCompassImpassableChanged(bool bChecked);
	UFUNCTION() void HandleCompassContourChanged(bool bChecked);
	UFUNCTION() void HandleLetScreenTurnOffChanged(bool bChecked);
	UFUNCTION() void HandleWindowDockingChanged(bool bChecked);
	UFUNCTION() void HandleOpenInventoryWhenLootingChanged(bool bChecked);
	UFUNCTION() void HandleAllowModsProtectedItemsChanged(bool bChecked);
	UFUNCTION() void HandleLowHealthWarningThresholdChanged(float Value);
	UFUNCTION() void HandleLowHealthWarningThresholdDown();
	UFUNCTION() void HandleLowHealthWarningThresholdUp();
	UFUNCTION() void HandleGamepadLookChanged(float Value);
	UFUNCTION() void HandleGamepadLookDown();
	UFUNCTION() void HandleGamepadLookUp();
	UFUNCTION() void HandleGamepadInvertVerticalChanged(bool bChecked);
	UFUNCTION() void HandleGamepadDeadZoneChanged(float Value);
	UFUNCTION() void HandleGamepadDeadZoneDown();
	UFUNCTION() void HandleGamepadDeadZoneUp();
	UFUNCTION() void HandleGamepadVibrationChanged(float Value);
	UFUNCTION() void HandleGamepadVibrationDown();
	UFUNCTION() void HandleGamepadVibrationUp();
	UFUNCTION() void HandleGamepadLockOnChanged(bool bChecked);
	UFUNCTION() void HandleGamepadLightPushWalksChanged(bool bChecked);
	UFUNCTION() void HandleGamepadShowUseChanged(bool bChecked);
	UFUNCTION() void HandleResetGamepad();
	UFUNCTION() void HandleShowGamepadControls();
	UFUNCTION() void HandleDefaultCameraDistanceChanged(float Value);
	UFUNCTION() void HandleDefaultCameraDistanceDown();
	UFUNCTION() void HandleDefaultCameraDistanceUp();
	UFUNCTION() void HandleUseCurrentCameraDistance();
	UFUNCTION() void HandleReduceEnvironmentalMotionChanged(bool bChecked);
	UFUNCTION() void HandleHighContrastChanged(bool bChecked);
	UFUNCTION() void HandleHeadphones3DChanged(bool bChecked);
	UFUNCTION() void HandleNormalizeEffectsChanged(bool bChecked);
	UFUNCTION() void HandleMonoDownmixChanged(bool bChecked);
	UFUNCTION() void HandleReducedDynamicsChanged(bool bChecked);
	UFUNCTION() void HandleHighlightSlopesChanged(bool bChecked);
	UFUNCTION() void HandleHighlightWaterChanged(bool bChecked);
	UFUNCTION() void HandleTerrainHighlightDistanceChanged(float Value);
	UFUNCTION() void HandleTerrainHighlightDistanceDown();
	UFUNCTION() void HandleTerrainHighlightDistanceUp();
	UFUNCTION() void HandleTerrainHighlightOpacityChanged(float Value);
	UFUNCTION() void HandleTerrainHighlightOpacityDown();
	UFUNCTION() void HandleTerrainHighlightOpacityUp();
	UFUNCTION() void HandleVSyncChanged(bool bChecked);
	UFUNCTION() void HandleSurfaceDetailChanged(bool bChecked);
	UFUNCTION() void HandleAutoExposureChanged(bool bChecked);
	UFUNCTION() void HandleDepthOfFieldChanged(bool bChecked);
	UFUNCTION() void HandleFrameRateChanged(float Value);
	UFUNCTION() void HandleFrameRateMouseCaptureBegin();
	UFUNCTION() void HandleFrameRateMouseCaptureEnd();
	UFUNCTION() void HandleBackgroundFrameRateChanged(float Value);
	UFUNCTION() void HandleResolutionScaleChanged(float Value);
	UFUNCTION() void HandleBrightnessChanged(float Value);
	UFUNCTION() void HandleLookHorizontalChanged(float Value);
	UFUNCTION() void HandleLookVerticalChanged(float Value);
	UFUNCTION() void HandleInvertVerticalChanged(bool bChecked);
	UFUNCTION() void HandleGameplayOptionChanged(bool bChecked);
	UFUNCTION() void HandleReplaceBinding();
	UFUNCTION() void HandleCancelBindingConflict();
	/** #2637: the capture prompt's Clear: the binding being captured becomes None (a draft, until Apply). */
	UFUNCTION() void HandleClearBinding();
	UFUNCTION() void HandleKeepDisplayChanges();
	UFUNCTION() void HandleRevertDisplayChanges();
	UFUNCTION() void HandleUiScaleDown();
	UFUNCTION() void HandleUiScaleUp();
	UFUNCTION() void HandleRynthWindowSizeDown();
	UFUNCTION() void HandleRynthWindowSizeUp();
	UFUNCTION() void HandleTextScaleDown();
	UFUNCTION() void HandleTextScaleUp();
	UFUNCTION() void HandleEffectsVolumeDown();
	UFUNCTION() void HandleEffectsVolumeUp();
	UFUNCTION() void HandleWorldVolumeDown();
	UFUNCTION() void HandleWorldVolumeUp();
	UFUNCTION() void HandleAmbienceVolumeDown();
	UFUNCTION() void HandleAmbienceVolumeUp();
	UFUNCTION() void HandleWeatherVolumeDown();
	UFUNCTION() void HandleWeatherVolumeUp();
	UFUNCTION() void HandleInterfaceVolumeDown();
	UFUNCTION() void HandleInterfaceVolumeUp();
	UFUNCTION() void HandleMusicVolumeDown();
	UFUNCTION() void HandleMusicVolumeUp();
	UFUNCTION() void HandleFrameRateDown();
	UFUNCTION() void HandleFrameRateUp();
	UFUNCTION() void HandleBackgroundFrameRateDown();
	UFUNCTION() void HandleBackgroundFrameRateUp();
	UFUNCTION() void HandleResolutionScaleDown();
	UFUNCTION() void HandleResolutionScaleUp();
	UFUNCTION() void HandleBrightnessDown();
	UFUNCTION() void HandleBrightnessUp();
	UFUNCTION() void HandleLookHorizontalDown();
	UFUNCTION() void HandleLookHorizontalUp();
	UFUNCTION() void HandleLookVerticalDown();
	UFUNCTION() void HandleLookVerticalUp();
	UFUNCTION() void HandleModelChanged();

	UPROPERTY(Transient) TObjectPtr<UMattekarSettingsSubsystem> SettingsSubsystem;
	UPROPERTY(Transient) TObjectPtr<UBorder> Backdrop;
	/** #2259: the pieces that take the presses the scrim does not (UpdatePointerPassThrough). */
	UPROPERTY(Transient) TArray<TObjectPtr<UBorder>> PointerBlockerPieces;
	UPROPERTY(Transient) TObjectPtr<UCanvasPanel> PointerBlocker = nullptr;
	/** The hole last applied, in the blocker's space (zero: none). */
	FBox2D AppliedPassThrough{ForceInit};
	/** Tests name the pass-through button instead of the bridge's menu bar. */
	TWeakObjectPtr<const UWidget> PointerPassThroughOverride;
	UPROPERTY(Transient) TObjectPtr<USizeBox> FrameSize;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> OriginalViewCapabilityValue;
	UPROPERTY(Transient) TObjectPtr<UBorder> FramePanel;
	UPROPERTY(Transient) TObjectPtr<UWidget> HeaderRule = nullptr;
	UPROPERTY(Transient) TObjectPtr<USafeZone> SafeZonePanel;
	UPROPERTY(Transient) TObjectPtr<UScaleBox> SettingsScaleBox;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> RootPanel;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> SettingsPanel;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> SettingsScroll;
	/** #2509: the scroll box's content: the rows box of each page shown since the menu opened (only the shown one visible). */
	UPROPERTY(Transient) TObjectPtr<UAcSettingsPageBox> SettingsPages = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> SearchField = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> SearchWidth = nullptr;
	/** "No settings match", with the way back; in SettingsPages only during a search, as the category names are. */
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> SearchState = nullptr;
	UPROPERTY(Transient) TMap<FName, TObjectPtr<UWidget>> SearchCategoryHeadings;
	/** What the pages offer to be found, and what was. */
	TSharedPtr<class FAcSettingsSearchIndex> SearchIndex;
	/** The shown page's rows (one of SettingsPages' children); null before a page is built. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> SettingsRows;
	/**
	 * #2509: each built page's rows box, by category, kept while another page shows (collapsed) and while the menu is
	 * closed (detached, so a reopen builds no Slate for it); reset with the rows.
	 */
	UPROPERTY(Transient) TMap<FName, TObjectPtr<UVerticalBox>> SettingsPageRows;
	/** What showing a kept page again restores: its title and the keyboard-reachable controls its rows hold. */
	struct FSettingsPage
	{
		FText Title;
		TArray<TWeakObjectPtr<UButton>> FocusButtons;
		TArray<TWeakObjectPtr<UWidget>> FocusControls;
		/** #2511: the rows whose Slate is built ahead, while the page is out of the tree. */
		int32 WarmedRows = 0;
		/**
		 * #2591: the scroll offset the page had when it last went (a switch, the root, a close); 0 until then. Kept with
		 * the page, so a rebuild (text scale, a binding change, Gameplay's options) or a new world drops it: a page not
		 * shown then starts at the top next time, while the page shown keeps its live place in the scroll box.
		 */
		float ScrollOffset = 0.0f;
	};
	TMap<FName, FSettingsPage> SettingsPageCache;
	/** #2511: building pages ahead of their first show (TickPagePrebuild). */
	struct FAcSettingsPrebuildBehavior
	{
		/** Ticks still to wait after the menu shows. */
		int32 TicksToWait = 0;
		/** A page was shown this frame: the next tick builds nothing ahead. */
		bool bPageShownThisFrame = false;
		/** Inside a build ahead: a page leaves its binding rows for AddBindingRowsAhead. */
		bool bBuildingAhead = false;
		struct FBindingRows
		{
			/** The next row to build, in the page's own order. */
			int32 Next = 0;
			/** #3698: the category of the last row built, whose heading is above it; INDEX_NONE before the first. */
			int32 LastCategory = INDEX_NONE;
		};
		/** The pages with binding rows still to build (Controls, and Gamepad while it is there). */
		TMap<FName, FBindingRows> BindingRows;
	};
	FAcSettingsPrebuildBehavior Prebuild;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> SettingsBody;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> SettingsActions;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> DisplayConfirmationPanel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> DisplayConfirmationText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SettingsTitle;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CreditsTitle = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StatusText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SystemStatusText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SystemLatencyText;
	UPROPERTY(Transient) TObjectPtr<UButton> SystemLatencyHitArea;
	UPROPERTY(Transient) TObjectPtr<UAcLinkStatusModel> BoundLinkStatusModel;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> QuitRecoveryPanel;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ResumeButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SettingsButton;
	/** ADR 0046 P5-1: enters Edit HUD mode (closing the menu first); in world only. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> EditHudButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CreditsButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> FeedbackButton;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> CreditsPanel;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> CreditsScroll;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> CreditsRows;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CreditsBackButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ReturnButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> QuitButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> RetryQuitButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ResumeAfterQuitButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ExitAnywayButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PresentationButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> InterfaceButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> GraphicsButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ControlsButton;
	/** #9506: collapsed, with no page behind it, while ac.Gamepad is off. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> GamepadButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ResetGamepadButton = nullptr;
	/** The controls picture (AcGamepadControls), from the Gamepad page and from the System Menu's root. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ShowGamepadControlsButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SystemGamepadButton = nullptr;
	/** The switch the pages were built for (FollowGamepadSwitch). */
	bool bHasGamepadPage = false;
	/** Whether the rows were built with ac.UiMods on, which lists the mods' hotkeys. */
	bool bListsModKeys = true;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> AccessibilityButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> AudioButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> GameplayButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ApplyButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CancelButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> DefaultsButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ResetHudButton;
	/** ADR 0046 P5-4: the Interface page's Edit HUD and layout profile rows. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> EditHudRowButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> RevertLayoutButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SaveDefaultLayoutButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CopyLayoutButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> CopyLayoutSource = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> ResetHudPrompt = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> RevertLayoutPrompt = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> SaveDefaultLayoutPrompt = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> CopyLayoutPrompt = nullptr;
	/** #8052: the machine's layout for new accounts: set it from this character, or clear it. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> NewAccountLayoutButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> NewAccountLayoutPrompt = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ClearNewAccountLayoutButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> ClearNewAccountLayoutPrompt = nullptr;
	/** #2590: the question Spell Bar Mode asks under its row before Split. */
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> SpellBarModePrompt = nullptr;
	/** Why the rows are off: out of world, or a row's own reason. */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LayoutProfileNote = nullptr;
	/** Tests act on their own window manager (the preview world has no bridge). */
	TWeakObjectPtr<UAcUiWindowManager> LayoutWindowManagerOverride;
	/** #8052: tests name the accounts themselves (the player's names come from the lobby's saved accounts). */
	TOptional<TMap<FString, FString>> LayoutAccountNamesOverride;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> DetectGraphicsButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ResetBindingsModernButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ResetBindingsClassicButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiStepper> BindingProfileStepper = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SaveBindingProfileAsButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> BindingProfileNameRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> BindingProfileName = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SaveBindingProfileNameButton = nullptr;
	/** Whether the account's bindings can be saved: the reset buttons are off otherwise. */
	bool bAccountBindingsWritable = false;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ImportKeymapButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiStepper> KeymapStepper;
	/** #3700: a retail keymap the import row offers, the one the client uses first. */
	struct FKeymapChoice
	{
		FString Path;
		FText Label;
	};
	TArray<FKeymapChoice> KeymapFiles;
	int32 KeymapFileIndex = 0;
	/** #2440: Graphics' Calibrate Brightness, which opens the calibration over the frame. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CalibrateBrightnessButton = nullptr;
	/** The calibration, built once with the layout; Continue sets the Brightness row's draft. */
	UPROPERTY(Transient) TObjectPtr<UAcBrightnessCalibrationLayer> BrightnessCalibration = nullptr;
	/** #7636: Interface's Choose Theme, which opens the theme picker over the frame, and the row saying the theme. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ChooseThemeButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ThemeValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> AcuiGroundRow = nullptr;
	/** The theme picker, built once with the layout; a card previews through the draft, Cancel puts it back. */
	UPROPERTY(Transient) TObjectPtr<UAcUiThemePickerLayer> ThemePicker = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> KeepDisplayButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> RevertDisplayButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> ReduceFlashesCheckBox;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> FloatingCombatTextMissesCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> ReduceEnvironmentalMotionCheckBox;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> HighContrastCheckBox;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> Headphones3DCheckBox;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> NormalizeEffectsCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> MonoDownmixCheckBox;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> ReducedDynamicsCheckBox;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> HighlightSlopesCheckBox;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> HighlightWaterCheckBox;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> VSyncCheckBox;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> SurfaceDetailCheckBox;
	/**
	 * ADR 0062 section 11: the Season rows (AddSeasonRows), collapsed while ac.Seasons.Available is off: the mode row
	 * (Season) and its strip, Automatic's pace row (its stepper is ChoiceSteppers' SeasonPace), Choose's season row and
	 * strip, and the status line.
	 */
	UPROPERTY(Transient) TObjectPtr<UWidget> SeasonRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTabStrip> SeasonModeStrip = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> SeasonPaceRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> SeasonChosenRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTabStrip> SeasonChosenStrip = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SeasonStatus = nullptr;
	/** ac.Seasons.Available as the Season rows last showed it, so the open page follows a change (NativeTick). */
	bool bSeasonRowsAvailable = false;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> AutoExposureCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> DepthOfFieldCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> InvertVerticalCheckBox;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> UiScaleSlider;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> RynthWindowSizeRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> RynthWindowSizeSlider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> RynthWindowSizeValue = nullptr;
	/** Whether Rynth plugins were in use when the row last refreshed, so the open page follows a change. */
	bool bRynthWindowSizeAvailable = false;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> TextScaleSlider;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> EffectsVolumeSlider;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> WorldVolumeSlider;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> AmbienceVolumeSlider;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> WeatherVolumeSlider;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> InterfaceVolumeSlider;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> MusicVolumeSlider;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> FrameRateSlider;
	bool bFrameRateMouseCaptured = false;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> BackgroundFrameRateSlider;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> ResolutionScaleSlider;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> BrightnessSlider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> LookHorizontalSlider;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> LookVerticalSlider;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> UiScaleValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TextScaleValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> EffectsVolumeValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> WorldVolumeValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> AmbienceVolumeValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> WeatherVolumeValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> InterfaceVolumeValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> MusicVolumeValue;
	/** Why the Headphones box is held off (Faithful audio); collapsed while it is not. */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Headphones3DValue;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> TerrainHighlightDistanceSlider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TerrainHighlightDistanceValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> TerrainHighlightOpacitySlider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TerrainHighlightOpacityValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> FloatingCombatTextHideSelfEvadesCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> FloatingCombatTextHideNoDamageTakenCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> FloatingCombatTextHideSelfResistsCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> FloatingCombatTextHideTargetEvadesCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> FloatingCombatTextHideNoDamageDealtCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> FloatingCombatTextHideTargetResistsCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> NameplateHostilesCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> NameplatePlayersCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> NameplateNpcsCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> NameplateDistanceSlider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> NameplateDistanceValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> NameplateEffectIconSizeSlider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> NameplateEffectIconSizeValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> LowHealthWarningCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> ItemTooltipComparisonCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> ExaminePreviewCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> ColorItemsByCantripCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> RecklessnessOnMissileCheckBox = nullptr;
	/** ADR 0060: each Modern Behaviour row's box, by behaviour id. */
	UPROPERTY(Transient) TMap<FName, TObjectPtr<UAcUiCheckBox>> ModernBehaviourCheckBoxes;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> DungeonMapRevealAllCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> RotateCompassCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> EnableFindTargetCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> CompassImpassableCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> CompassContourCheckBox = nullptr;
	/** Their rows, shown only while IsAcuiDraftTheme: only the ACUI Compass draws the land they layer. */
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> CompassImpassableRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> CompassContourRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> LetScreenTurnOffCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> WindowDockingCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> OpenInventoryWhenLootingCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> AllowModsProtectedItemsCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> LowHealthWarningThresholdSlider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LowHealthWarningThresholdValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> GamepadLookSlider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> GamepadLookValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> GamepadInvertVerticalCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> GamepadDeadZoneSlider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> GamepadDeadZoneValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> GamepadVibrationSlider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> GamepadVibrationValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> GamepadLockOnCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> GamepadLightPushWalksCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> GamepadShowUseCheckBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiSlider> DefaultCameraDistanceSlider = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> DefaultCameraDistanceValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> UseCurrentCameraDistanceButton = nullptr;
	/** Why VSync's box is held off (Frame Generation); collapsed while it is not. */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> VSyncValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> VideoMemoryValue;
	double VideoMemoryRefreshedSeconds = 0.0;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FrameRateValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BackgroundFrameRateValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ResolutionScaleValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BrightnessValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LookHorizontalValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LookVerticalValue;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> BindingConflictPanel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BindingConflictText;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ReplaceBindingButton;
	/** #2637: shown while a capture waits; it clears the binding being captured (every key binds, Delete too). */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ClearBindingButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CancelBindingConflictButton;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcSettingsBindingButton>> BindingButtons;
	/** #3698: each binding row's layering line (RefreshBindingLayerNote), by action. */
	UPROPERTY(Transient) TMap<FName, TObjectPtr<UTextBlock>> BindingLayerNotes;
	/** Each choice row's kit stepper, by setting id. */
	UPROPERTY(Transient) TMap<FName, TObjectPtr<UAcUiStepper>> ChoiceSteppers;
	UPROPERTY(Transient) TMap<FName, TObjectPtr<UAcUiCheckBox>> GameplayCheckBoxes;
	/** Each toggle row's unapplied-change marker beside its box (MakeToggleRow, SetToggleChanged), by box. */
	UPROPERTY(Transient) TMap<TObjectPtr<UAcUiCheckBox>, TObjectPtr<UTextBlock>> ToggleChangedMarks;
	UPROPERTY(Transient) TArray<TObjectPtr<UButton>> FocusButtons;
	/** The rows' shell-focusable kit check boxes and sliders, which draw their own focus edge. */
	UPROPERTY(Transient) TArray<TObjectPtr<UWidget>> FocusControls;

	FAcSettingsShellBehavior Shell;
	FAcSettingsBindingCaptureBehavior BindingCapture;
	FAcSettingsPresentationBehavior Presentation;
	FAcSettingsLayoutProfileBehavior LayoutProfile;
	FDelegateHandle PresentationRefreshHandle;
	bool bSettingsScrollSkinned = false;
	bool bCreditsScrollSkinned = false;
};
