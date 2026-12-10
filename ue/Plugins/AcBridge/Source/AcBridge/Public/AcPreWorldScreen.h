#pragma once

#include "CoreMinimal.h"
#include "AcAppearanceEditor.h"
#include "AcEscapeDismissable.h"
#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "AcPreWorldRosterButton.h"
#include "AcPreWorldTownMarkerButton.h"
#include "AcPreWorldCreationField.h"
#include "Kit/AcUiDeferredRebuild.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiLayoutSettleSeed.h"
#include "Layout/Geometry.h"
#include "AcPreWorldScreen.generated.h"

class UAcAppearanceEditor;
class UAcPreWorldDomain;
class UAcPreWorldModel;
class UAcPreWorldArtSubsystem;
class FAcPreWorldArtAppearance;
class UAcBrightnessCalibrationLayer;
class UAcKeybindPresetLayer;
class UAcUiThemePickerLayer;
enum class EAcUiStyle : uint8;
namespace AcKeybindPresetPrompt
{
	enum class EAnswer : uint8;
}
class UAcPreWorldScreen;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiPage;
class UAcUiStepper;
class UAcUiListRow;
class UAcUiSection;
class UBorder;
class UCanvasPanel;
class UScaleBox;
class UScrollBox;
class UTextBlock;
class UVerticalBox;
class UHorizontalBox;
class UAcUiTabStrip;
class UEditableTextBox;
class UImage;
class USizeBox;
class UMaterialInterface;

/** Accessible P1 roster surface; all values and actions bind to UAcPreWorldModel. */
UCLASS()
class ACBRIDGE_API UAcPreWorldScreen : public UUserWidget, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	void SetPreWorldDomain(UAcPreWorldDomain* InDomain);
	void ActivateRosterIdentity(int64 Gid);
	/** Select a start town by its client-published start-area index. */
	void ActivateStartArea(int32 StartArea);
	/** Step a creation choice; an attribute steps by Direction's points (a click is one, Shift+click ten). */
	void AdjustCreationField(
		EAcPreWorldCreationField Field,
		int32 Index, int32 Direction);
	/** The points a Shift+click on an attribute arrow steps. */
	static constexpr int32 AttributeShiftStep = 10;
	void SetPreviewFigure(UMaterialInterface* Figure);
	uint64 GetResponsiveUpdateCount() const
	{
		return ResponsiveUpdateCount;
	}
	FVector2D GetResponsiveFrameSize() const
	{
		return LastResponsiveAppliedSize;
	}
	uint64 GetNarrationCount() const
	{
		return NarrationCount;
	}
	int32 GetCreationPage() const { return CreationPage; }
	FString GetFocusedControlName() const;
	void RestoreFocusAfterModal();
	virtual bool DismissForEscape() override;

	/**
	 * #1961 part 2: the first-run brightness calibration layer. Character select opens it by itself
	 * once (AcBrightnessCalibration::ShouldOffer); tooling and tests open and answer it here. Answer
	 * presses Continue (true) or Skip (false). Each returns false when there is nothing to act on.
	 */
	bool OpenBrightnessCalibration();
	bool SetBrightnessCalibrationValue(float BrightnessEV);
	bool AnswerBrightnessCalibration(bool bContinue);
	bool IsBrightnessCalibrationOpen() const;
	/** The calibration's state for tooling (UAcBrightnessCalibrationLayer::Describe). */
	FString DescribeBrightnessCalibration() const;
	/**
	 * #3699: the first-run keybind prompt layer. Character select opens it by itself once, after the brightness
	 * calibration (AcKeybindPresetPrompt::ShouldOffer); tooling and tests open and answer it here. Each returns
	 * false when there is nothing to act on (Keep, too, while it is not offered).
	 */
	bool OpenKeybindPreset();
	bool AnswerKeybindPreset(AcKeybindPresetPrompt::EAnswer Answer);
	bool IsKeybindPresetOpen() const;
	/** The prompt's state for tooling (UAcKeybindPresetLayer::Describe). */
	FString DescribeKeybindPreset() const;
	/**
	 * #7636: the first-run theme picker layer. Character select opens it by itself once, after the keybind prompt
	 * (AcUiThemePicker::ShouldOffer); tooling and tests open, pick and answer it here. Each returns false when there is
	 * nothing to act on.
	 */
	bool OpenThemePicker();
	bool SelectThemePickerStyle(EAcUiStyle Style);
	bool AnswerThemePicker(bool bContinue);
	bool IsThemePickerOpen() const;
	/** The picker's state for tooling (UAcUiThemePickerLayer::Describe). */
	FString DescribeThemePicker() const;
	/** Tooling: show a creation page, as its tab does. */
	void ShowCreationPage(int32 Page) { SetCreationPage(Page); }
	/**
	 * The preview's pointer gestures, for the pointer and tooling: a drag of LocalDelta (in the preview's
	 * own layout units) turns the figure, or pans the view with bPan; a wheel turn of Notches zooms
	 * (positive in). Each is false, and does nothing, while the preview takes no input.
	 */
	bool DragPreview(const FVector2D& LocalDelta, bool bPan);
	bool WheelPreview(float Notches);
	/**
	 * Tooling: click a creator control by the name tooling reaches it by (CreationSkill14Raise, CreationSkill14,
	 * CreationSectionTrained/Header), as the pointer does. False when it is not shown or is disabled.
	 */
	bool ClickCreationControl(const FString& WidgetName);
	/**
	 * #2295: whether a press on Widget deletes or creates a character or closes the client (Delete, its
	 * confirmation, Create, the unused-attributes Create, Quit), which ac_ui presses only when asked to.
	 */
	bool IsDestructiveControl(const UWidget& Widget) const;
	/** Tooling: the skills page as it reads now: the credits line, the selection, and each shown row. */
	FString DescribeCreationSkills() const;

protected:
	/**
	 * #2475 S3: the screen's content inside a settle box (AcUiTextWrap::MakeLayoutSettleBox), whose tick lays the
	 * screen out from the geometry its paint gives it, before that paint arranges it (TickLayoutSettle).
	 */
	TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(
		const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual FReply NativeOnPreviewKeyDown(
		const FGeometry& InGeometry,
		const FKeyEvent& InKeyEvent) override;
	virtual FReply NativeOnMouseButtonDown(
		const FGeometry& InGeometry,
		const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonUp(
		const FGeometry& InGeometry,
		const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseMove(
		const FGeometry& InGeometry,
		const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseWheel(
		const FGeometry& InGeometry,
		const FPointerEvent& InMouseEvent) override;
	virtual void NativeOnMouseCaptureLost(
		const FCaptureLostEvent& CaptureLostEvent) override;

private:
	/** Automation tests initialize the screen without a player (Private/AcPreWorldScreenTests.cpp). */
	friend struct FAcPreWorldScreenTestAccess;
	friend class FAcRetailCreationHostTest;
	UFUNCTION()
	void HandleModelChanged();
	UFUNCTION()
	void HandleEnter();
	UFUNCTION()
	void HandleQuit();
	/** ADR 0054 lobby mode: back to the server list (the host closes the client). */
	UFUNCTION()
	void HandleServerList();
	void HandleLoadDecalChanged(UAcUiCheckBox& CheckBox, bool bIsChecked, const FAcUiPayload& Payload);
	/** Show the Load Decal tick where it is offered, on the roster page, with the saved choice. */
	void RefreshLoadDecal(bool bRosterPage);
	UFUNCTION()
	void HandleSettings();
	UFUNCTION()
	void HandleCreate();
	UFUNCTION()
	void HandleDelete();
	UFUNCTION()
	void HandleRestore();
	UFUNCTION()
	void HandleConfirmDelete();
	UFUNCTION()
	void HandleCancelDelete();
	UFUNCTION()
	void HandleDeletionNameChanged(const FText& Text);
	UFUNCTION()
	void HandleRandomize();
	UFUNCTION()
	void HandleSubmitCreate();
	UFUNCTION()
	void HandleConfirmAttributes();
	UFUNCTION()
	void HandleCancelCreate();
	UFUNCTION()
	void HandlePreviewLeft();
	UFUNCTION()
	void HandlePreviewRight();
	UFUNCTION()
	void HandlePreviewZoomIn();
	UFUNCTION()
	void HandlePreviewZoomOut();
	UFUNCTION()
	void HandlePreviewReset();
	UFUNCTION()
	void HandleNameChanged(const FText& Text);
	/** A page tab was chosen (a click, or Enter or Space on a focused tab): show that page. */
	UFUNCTION()
	void HandleCreationTabSelected(int32 TabIndex);
	void BuildLayout();
	/** BuildLayout's parts, each built once and in this order: the order is the tree's paint and focus order. */
	UVerticalBox* BuildFrame();
	void BuildTitleBlock(UVerticalBox* Root);
	void BuildRosterBrand(UHorizontalBox* MainContent);
	/** The Codex block's emblem on its vellum plate (collapsed when the emblem file is missing). */
	void BuildBrandEmblem();
	void BuildCreationPreview();
	void BuildCreationContext();
	void BuildCreationHeader(UVerticalBox* ControlsColumn);
	/** The creator's page tabs: one row across the frame, over both columns. */
	void BuildCreationNav(UVerticalBox* Root);
	void BuildRosterPanel(UVerticalBox* ControlsColumn);
	void BuildRosterActions(UVerticalBox* ControlsColumn);
	void BuildDeleteConfirmation(UVerticalBox* ControlsColumn);
	/** Paint the delete prompt's plate for the current contrast and theme. */
	void PaintDeleteConfirmation();
	/** The creator's actions: one row across the frame, under both columns (#2078). */
	void BuildCreationActions(UVerticalBox* Root);
	/** Paint what follows the palette by hand: the backdrop art's tint and the lore page's scroll bar. */
	void PaintCodexSurfaces();
	void Refresh();
	/**
	 * True while the screen has nothing to act on: no model yet, the client lost or not yet complete,
	 * or the world being entered, or the roster unavailable (ADR 0046 P3-30).
	 */
	static bool IsWaitingState(const UAcPreWorldModel* Model);
	/**
	 * A waiting state shows the Codex block alone, the status on it; otherwise the title block and
	 * the controls come back. Focus inside the controls moves to the screen on the way in.
	 */
	void ApplyWaitingState(bool bWaiting);
	/** Refresh's roster half: the status line, then the rows and actions, then the delete confirmation. */
	void RefreshRosterStatus(UAcPreWorldModel* Model);
	void RefreshRoster(UAcPreWorldModel* Model);
	void RefreshDeleteConfirmation(UAcPreWorldModel* Model, bool bOperationPending);
	void RefreshCreation();
	void RefreshCreationContext();
	/** Mark the current page's tab selected on the page strip (without firing its selection). */
	void RefreshCreationTabs();
	/** The page tab holding the keyboard, or INDEX_NONE. */
	int32 FindFocusedCreationTab() const;
	/** The pooled roster row for RowSlot (built on first use). */
	UAcPreWorldRosterButton* FindOrAddRosterRow(int32 RowSlot);
	void RefreshRenditionArt();
	void RebuildCreationControls();
	/** The creation page's choice rows for the client's echo, in page order (their arrows left off). */
	TArray<FAcPreWorldCreationChoiceRow> GatherCreationChoiceRows() const;
	/**
	 * The appearance pickers (#2156, AcPreWorldScreenAppearance.cpp): a row of swatches under each colour row and
	 * a strip of shade stops under each shade row, painted from the art's appearance colours and mouse-only (the
	 * steppers stay the keyboard's way). A row whose colours do not match the client's catalog gets none.
	 */
	const FAcPreWorldArtAppearance* GetCreationAppearance() const;
	bool GatherAppearancePicker(EAcPreWorldCreationField Field, FAcPreWorldAppearancePicker& OutPicker) const;
	/** The appearance editor's choice rows asked for a step, a swatch's value or a stop's shade: the draft takes it. */
	void HandleAppearanceStep(EAcPreWorldCreationField Field, int32 Index, int32 Direction);
	void HandleAppearanceChoose(EAcPreWorldCreationField Field, int32 Value);
	void HandleAppearanceShade(EAcPreWorldCreationField Field, float Shade);
	/** The choice stepper whose arrow holds the keyboard, and which arrow (-1, +1). */
	UAcUiStepper* FindFocusedCreationStepper(int32& OutDirection) const;
	/**
	 * The Skills page (#2155, AcPreWorldScreenSkills.cpp): retail's four sections of skill rows, each with
	 * its score, its lower and raise buttons and their credits, over a detail box for the selected skill.
	 */
	void RebuildCreationSkills();
	/** Take the skills page's widgets out of the steps box (another page, or the creator closing). */
	void ClearCreationSkills();
	/** Put the header, sections and rows into the steps box in their current order (never while routing input). */
	void LayoutCreationSkills();
	void BuildCreationSkillDetail(UVerticalBox* ControlsColumn);
	void RefreshCreationSkillDetail();
	/** Show or hide the detail box (the Skills page shows it), in whichever place it sits. */
	void ShowCreationSkillDetail(bool bShow);
	/**
	 * #2192: the creator's frame is short (under CompactCreatorFrameLines lines of the shell's body text): the
	 * creator then lays itself out compactly (UpdateCreatorCompactLayout).
	 */
	bool IsCreatorCompact() const;
	/**
	 * On a short frame (#2192) the creator's title and rule leave, and its Skills page puts the detail box
	 * beside the list and leaves the name field out; otherwise everything is in its usual place. True when
	 * that changed.
	 */
	bool UpdateCreatorCompactLayout();
	UAcUiListRow* FindOrAddCreationSkillRow(int32 SkillId);
	UAcUiSection* FindOrAddCreationSkillSection(int32 Section);
	void HandleCreationSkillRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleCreationSkillButtonClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleCreationSkillSectionChanged(UAcUiSection& Section, bool bExpanded, const FAcUiPayload& Payload);
	/** Select a skill for the detail box (INDEX_NONE: none). */
	void SelectCreationSkill(int32 SkillId);
	/** The skill whose lower (-1) or raise (+1) button holds the keyboard, or INDEX_NONE. */
	int32 FindFocusedCreationSkill(int32& OutDirection) const;
	/** After a click moved its row to another section, scroll so the row stays under the pointer. */
	void ApplyCreationSkillAnchor();
	/** Give Widget the keyboard: the player's focus in play, Slate's directly with no player (tests). */
	void FocusControl(UWidget* Widget);
	/** Left/Right in the creator: an arrow's sibling, the next tab, or the next action. */
	bool MoveCreationSideFocus(int32 Direction);
	void RebuildTownMarkers();
	void SetCreationPage(int32 Page);
	/**
	 * #2475 S3: lay the screen out on the paint that shows a change. Every paint: last paint's wrap seeds go back, and
	 * the frame and the creator's pictures follow the screen (UpdateResponsiveLayout). On the first paint, a new
	 * viewport size, a new frame or after RequestLayoutSettle, it reads this paint's geometry rather than the last
	 * paint's, and each visible wrapping text block gets the width it is arranged at (AcUiTextWrap::SettleLayout).
	 */
	void TickLayoutSettle(SWidget& Content, const FGeometry& Geometry);
	/** Settle the layout again on the next paint: called after the screen changes what it shows. */
	void RequestLayoutSettle() { bLayoutSettlePending = true; }
	/**
	 * Where Widget is laid out: in this paint during a settle pass (after one prepass of the content, again after a
	 * change), else where it last painted. False when it is not laid out (collapsed, or no geometry yet).
	 */
	bool FindLaidOutGeometry(const UWidget& Widget, FGeometry& OutGeometry);
	/** A settle pass changed a size: the next FindLaidOutGeometry lays the content out again first. */
	void MarkLaidOutGeometryStale() { bLayoutSettlePrepassed = false; }
	/** The frame follows the screen, and the creator's compact layout the frame. True when either changed. */
	bool UpdateResponsiveFrame();
	/** The creator's preview, illustration and map fit the context column, and the lore page gets its budget. */
	void UpdateResponsiveLayout(bool bFrameChanged);
	/**
	 * #2495: inside a settle pass, the wordmark's scale from this paint's room (its column's width over its whole
	 * width, never above 1), so it fits on the paint that shows it. The engine's ScaleToFit takes its scale from its
	 * last paint, a frame late; with the pass off (ac.UiLayoutSettle 0) the wordmark goes back to it.
	 */
	void FitRosterBrand(SWidget& Content, const FGeometry& Geometry, bool bSettle);
	/**
	 * The height the lore page (and the gap above it) gets under the art, or -1 while it is hidden:
	 * what the reference passages (Aluvian and Sho, ReferenceLorePassages) need at the lore's current
	 * font and width, plus one line; the page's own need when there are none. A longer lore scrolls
	 * inside it, and the art above keeps the same height whatever the passage (review 15).
	 */
	float MeasureLoreBudget();
	/** The passages the lore budget is sized to: the heritage lore of the Aluvian and the Sho, when the art has them. */
	TArray<FString> ReferenceLorePassages() const;
	void UpdateFocusStyles();
	void BindInterfaceAudio();
	bool MoveRosterFocus(int32 Direction);
	bool MoveRosterActionFocus(int32 Direction);
	bool MoveCreationFocus(int32 Direction);
	void FocusCreationPage();
	/**
	 * True while one of the creator's controls holds the keyboard: a page tab, the name, a choice arrow,
	 * a preview control, a town marker or a creator action. They stay focused when their surfaces
	 * collapse, so leaving the creator has to take the keyboard from them (#2105).
	 */
	bool IsCreationFocused() const;
	void FocusAfterDeleteConfirmation();
	/** True when the client's current catalog offers this exact scoped option. */
	bool IsPublishedOption(
		uint32 Kind, int32 NativeIndex,
		uint32 HeritageKey, uint32 GenderKey) const;
	/** True when the client's current catalog offers this start area. */
	bool IsPublishedStartArea(int32 StartArea) const;
	/** Hand focus back to the remembered town marker once one is usable again. */
	void RestoreTownMarkerFocus();
	/** Open the calibration by itself when it is due (once per screen; NativeTick asks every frame). */
	void OfferBrightnessCalibrationIfDue();
	/** Open the keybind prompt by itself when it is due (once per screen, after the calibration). */
	void OfferKeybindPresetIfDue();
	/** Open the theme picker by itself when it is due (once per screen, after the keybind prompt). */
	void OfferThemePickerIfDue();
	void AnnounceStatusIfChanged(const FString& Status);
	void AnnounceContext(const FString& Context);
	bool IsPreviewInteractive() const;

	UPROPERTY(Transient) TObjectPtr<UAcPreWorldDomain> Domain;
	UPROPERTY(Transient) TObjectPtr<UAcPreWorldArtSubsystem> PreWorldArt;
	/** The first-run brightness calibration, a layer over the frame (#1961 part 2). */
	UPROPERTY(Transient) TObjectPtr<UAcBrightnessCalibrationLayer> BrightnessCalibration = nullptr;
	/** The first-run keybind prompt, a layer over the frame (#3699). */
	UPROPERTY(Transient) TObjectPtr<UAcKeybindPresetLayer> KeybindPreset = nullptr;
	/** The first-run theme picker, a layer over the frame (#7636). */
	UPROPERTY(Transient) TObjectPtr<UAcUiThemePickerLayer> ThemePicker = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TitleText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BuildStamp = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StatusText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CapacityText;
	UPROPERTY(Transient) TObjectPtr<UBorder> Backdrop;
	UPROPERTY(Transient) TObjectPtr<UImage> BackdropArt;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> RosterScroll;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> RosterBox;
	/** The creation page's choice rows (PreWorldCreationSteps), beside the roster in its scroll box. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> CreationStepsBox;
	/** The creation page's note (loading, the summary's review note). */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CreationNoteText;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> EnterButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CreateButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> DeleteButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> RestoreButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> QuitButton = nullptr;
	/** Shown only in lobby mode (UAcPreWorldDomain::IsServerListOffered). */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ServerListButton = nullptr;
	/** #5934: the saved Load Decal choice, on the roster page where it is offered (UAcPreWorldDomain::IsLoadDecalOffered). */
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> LoadDecalCheck = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SettingsButton = nullptr;
	/** The delete prompt: the kit confirmation's plate around its title, detail, name and buttons. */
	UPROPERTY(Transient) TObjectPtr<UBorder> DeleteConfirmationPanel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> DeleteTitleText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> DeleteWarningText;
	UPROPERTY(Transient) TObjectPtr<UEditableTextBox> DeleteNameBox;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ConfirmDeleteButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CancelDeleteButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> PreviewFrame;
	UPROPERTY(Transient) TObjectPtr<UImage> PreviewImage;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> CreationPreviewColumn;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> PreviewBlock;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> IllustrationBlock;
	UPROPERTY(Transient) TObjectPtr<UImage> IllustrationImage;
	UPROPERTY(Transient) TObjectPtr<USizeBox> IllustrationFrame;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> MapBlock;
	UPROPERTY(Transient) TObjectPtr<USizeBox> MapFrame;
	UPROPERTY(Transient) TObjectPtr<UCanvasPanel> MapCanvas;
	UPROPERTY(Transient) TObjectPtr<UImage> MapImage;
	UPROPERTY(Transient) TObjectPtr<UBorder> LorePanel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LoreTitleText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LoreText;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> LoreScroll;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PageTipText;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> RosterBrandColumn;
	/** PreWorldRosterBrandFit: the wordmark and its kicker at the scale FitRosterBrand gives them. */
	UPROPERTY(Transient) TObjectPtr<UScaleBox> RosterBrandFit = nullptr;
	/** PreWorldRosterBrandKicker: "PROJECT" over the wordmark, tracked wide (PaintCodexSurfaces). */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> RosterBrandKicker = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> RosterBrandSelectionText;
	/** PreWorldControlsColumn: the roster or the creator, collapsed while waiting. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> ControlsPanel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> TitleRule = nullptr;
	/** The Codex block: the emblem on its vellum plate, and the status line it carries while waiting. */
	UPROPERTY(Transient) TObjectPtr<UAcUiPage> BrandEmblemPlate = nullptr;
	UPROPERTY(Transient) TObjectPtr<UImage> BrandEmblem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BrandStatusText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CreationSummaryText;
	/** The creator's page tabs (PreWorldCreationNav/Tab<n>), shell-focusable. */
	UPROPERTY(Transient) TObjectPtr<UAcUiTabStrip> CreationNav = nullptr;
	UPROPERTY(Transient) TObjectPtr<UEditableTextBox> NameBox;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> CreationActions;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> RandomizeButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SubmitCreateButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ConfirmAttributesButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CancelCreateButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> PreviewFigure;
	/**
	 * The choice rows of every choice page in the steps box, pooled with their focus memory, and the Appearance
	 * page's swatches and stops (#2903: the appearance editor a barber reuses).
	 */
	UPROPERTY(Transient) TObjectPtr<UAcAppearanceEditor> AppearanceEditor = nullptr;
	/** Tests only (no art is installed there): the appearance colours to paint the pickers from. */
	TSharedPtr<const FAcPreWorldArtAppearance> AppearanceOverride;
	/** The Skills page: its column header, its four sections (by AcPreWorldCreationSkills::ESection) and its rows. */
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> CreationSkillHeader = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiSection>> CreationSkillSections;
	/** Pooled by skill id: the row (CreationSkill<id>), the overlay holding it and its buttons, and the buttons. */
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UAcUiListRow>> CreationSkillRows;
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UWidget>> CreationSkillRowBoxes;
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UHorizontalBox>> CreationSkillButtonRows;
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UAcUiButton>> CreationSkillLowerButtons;
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UAcUiButton>> CreationSkillRaiseButtons;
	/** The selected skill's detail box under the list (CreationSkillDetail). */
	UPROPERTY(Transient) TObjectPtr<UBorder> CreationSkillDetail = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CreationSkillDetailTitle = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CreationSkillDetailText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CreationSkillDetailReason = nullptr;
	/** Where the detail box sits: under the list in the controls column, or beside it in the context column (#2192). */
	UPROPERTY(Transient) TObjectPtr<USizeBox> CreationSkillDetailUnder = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> CreationSkillDetailBeside = nullptr;
	/** The shown skills in order, each with its section; and what the steps box was last laid out with. */
	TArray<TPair<int32, int32>> CreationSkillOrder;
	TArray<TPair<int32, int32>> CreationSkillLaidOut;
	/** Sections the player collapsed (not kept: the creator opens with every section expanded). */
	TSet<int32> CollapsedCreationSkillSections;
	int32 SelectedCreationSkill = INDEX_NONE;
	/** The Text Scale the rows' button columns were arranged at. */
	float CreationSkillTextScale = -1.0f;
	/** A click on a row's button that moves it waits until Slate lets the clicked tree go (#1928). */
	FAcUiDeferredRebuild CreationSkillLayoutRebuild;
	/** The clicked row to keep under the pointer, its absolute top before the move, and the frames left to wait. */
	int32 CreationSkillAnchor = INDEX_NONE;
	double CreationSkillAnchorTop = 0.0;
	int32 CreationSkillAnchorFrames = 0;
	/** The roster rows shown now, in order: the first entries of the slot pool below. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcPreWorldRosterButton>> RosterButtons;
	/** Roster rows pooled by slot (PreWorldRosterRow<n>), with each row's name and status lines. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcPreWorldRosterButton>> RosterRowPool;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> RosterRowNames;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> RosterRowStatuses;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcPreWorldTownMarkerButton>> TownMarkerButtons;
	/**
	 * The start area whose marker last held focus. Activating a marker makes the
	 * operation pending, which rebuilds the markers disabled, so the memory has to
	 * outlive that rebuild to survive until the markers are enabled again.
	 */
	int32 FocusedStartArea = INDEX_NONE;
	FVector2D LastMapPresentedSize = FVector2D::ZeroVector;
	/** The creator's pictures were asked to load for this visit to the creator (cleared on leaving it). */
	bool bCreatorArtPreloaded = false;
	/** The Skills page shows its detail box (ShowCreationSkillDetail). */
	bool bCreationSkillDetailShown = false;
	/** The creator is laid out for a short frame (#2192, UpdateCreatorCompactLayout), and its Skills page. */
	bool bCompactCreatorFrame = false;
	bool bCompactCreatorSkills = false;
	/** Below this many lines of the shell's body text the creator's frame is short (IsCreatorCompact). */
	static constexpr float CompactCreatorFrameLines = 18.0f;
	/** Each choice row's arrows as last computed with no identity edit pending: they hold while one is (review 16). */
	TMap<int32, TPair<bool, bool>> CreationSettledArrows;
	int32 CreationPage = 0;
	bool bWasCreating = false;
	int64 RosterFocusGid = 0;
	FString DraftName;
	bool bDeleteConfirmationOpen = false;
	/** This screen opened the calibration once already (by itself or for tooling); it never re-offers. */
	bool bBrightnessCalibrationOffered = false;
	/** This screen opened the keybind prompt once already; it never re-offers. */
	bool bKeybindPresetOffered = false;
	/** This screen opened the theme picker once already; it never re-offers. */
	bool bThemePickerOffered = false;
	/** #3700: the retail keymap the open prompt offers to import (the player's active one, if it parses). */
	FString KeybindImportPath;
	uint32 DeleteConfirmationBridgeEpoch = 0;
	int64 DeleteConfirmationGid = 0;
	int64 DeleteConfirmationGeneration = 0;
	FString DeleteConfirmationName;
	FString DeleteConfirmationDraft;
	FVector2D LastResponsiveAppliedSize = FVector2D::ZeroVector;
	/** The creator's context column height the preview, illustration and map were last fitted to (-1: unmeasured). */
	float LastCreationContextHeight = -1.0f;
	/** The lore budget (MeasureLoreBudget) the art was last split against (-1: hidden). */
	float LastCreationLoreNeed = -1.0f;
	/** MeasureLoreBudget's reference height and what it was measured for (wrap width, font, passages). */
	float CachedReferenceLoreHeight = -1.0f;
	FString CachedReferenceLoreKey;
	/** Tests only (no art is installed there): the reference passages to size the lore budget to. */
	TArray<FString> ReferenceLoreOverride;
	FVector2D LastPreviewPointerPosition = FVector2D::ZeroVector;
	FString LastNarratedStatus;
	bool bPreviewDragging = false;
	bool bPreviewPanning = false;
	uint64 ResponsiveUpdateCount = 0;
	uint64 NarrationCount = 0;
	/**
	 * #2475 S3's settle state: the blocks the last pass seeded, whether a pass is asked for, the canvas the last one
	 * saw, and (only while a pass runs) the content and geometry FindLaidOutGeometry lays out.
	 */
	TArray<FAcUiLayoutSettleSeed> LayoutSettleSeeds;
	bool bLayoutSettlePending = true;
	FVector2D LayoutSettleCanvas = FVector2D::ZeroVector;
	SWidget* LayoutSettleContent = nullptr;
	FGeometry LayoutSettleGeometry;
	bool bLayoutSettlePrepassed = false;
};
