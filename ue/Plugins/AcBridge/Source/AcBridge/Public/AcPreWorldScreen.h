#pragma once

#include "CoreMinimal.h"
#include "AcAppearanceEditor.h"
#include "AcCharacterFigureTurn.h"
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
class UAcPreWorldSnowfall;
class UAcPreWorldTownMap;
struct FAcCharacterLook;
struct FAcPreWorldIdentityValue;
class UAcCharacterSceneDomain;
class UAcCharacterCreateStage;
class UAcCharacterSelectStage;
struct FAcCharacterCreateFact;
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
class UOverlay;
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
	/** Step a creation choice; an attribute steps by Direction's points. */
	void AdjustCreationField(
		EAcPreWorldCreationField Field,
		int32 Index, int32 Direction);
	/** An attribute at creation is 10 to 100 (AcPreWorldCreationStep's clamp; the credits may hold it lower). */
	static constexpr int32 MinimumCreationAttribute = 10;
	static constexpr int32 MaximumCreationAttribute = 100;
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
	/** #9476: the player last used the pointer, not a key or the pad. */
	bool IsPointerLeading() const { return bPointerLeads; }
	/** The heritage or town whose row on the creator's stage the pointer is on, or the focus while keys or the pad lead;
	 *  INDEX_NONE for none. */
	int32 FindPointedChoice(EAcPreWorldCreationField Field) const;
	void RestoreFocusAfterModal();
	/** Clear remembered roster focus so the current model selection takes focus and scrolls into view (#9909). */
	void ResetRosterFocusToSelection();
	virtual bool DismissForEscape() override;
	virtual bool LeavesStartToSystemMenu() const override;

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
	/**
	 * #9476: this screen is laid out over the character's scene. Decided once, as it is built; the domain builds
	 * another screen when WantsSceneLayout changes its answer.
	 */
	bool UsesSceneLayout() const { return SelectStage != nullptr; }
	/** The scene is switched on, and World's backend has the look records it draws from (the native one). */
	static bool WantsSceneLayout(const UWorld* World);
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
	virtual FReply NativeOnPreviewMouseButtonDown(
		const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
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
	friend class FAcPreWorldPadShell;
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
	void HandleLoadRynthCoreChanged(UAcUiCheckBox& CheckBox, bool bIsChecked, const FAcUiPayload& Payload);
	/** Show the Load Decal and Load RynthCore ticks where they are offered, on the roster page, with the saved choices. */
	void RefreshPluginChoices(bool bRosterPage);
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
	/** The tip card under the Codex block (PreWorldTipCard): one tip, shown on the character list only. */
	void BuildTipCard(UVerticalBox& Column);
	/** Chooses the screen's tip once and rewords it when the player's bindings change (AcPreWorldTips). */
	void RefreshTip();
	void UpdateTipVisibility();
	/**
	 * #8196: the one-time "Seasons are here!" card over the roster's actions (PreWorldSeasonsNotice), with a
	 * button to Settings' Season control (PreWorldSeasonsNoticeOptions) and one to put it away
	 * (PreWorldSeasonsNoticeDismiss).
	 */
	void BuildSeasonsNotice(UVerticalBox* ControlsColumn);
	/** The emblem with its winter hat overlay (AcPreWorldSeasons::HatSocket). */
	UWidget* BuildEmblemWithHat(UImage& Emblem, float EmblemSize);
	/** Refresh the notice and holiday decorations each frame. */
	void RefreshSeasons();
	UFUNCTION()
	void HandleSeasonsNoticeOptions();
	UFUNCTION()
	void HandleSeasonsNoticeDismiss();
	void BuildCreationPreview();
	void BuildCreationContext();
	void BuildCreationHeader(UVerticalBox* ControlsColumn);
	/** The creator's page tabs: one row across the frame, over both columns. */
	void BuildCreationNav(UVerticalBox* Root);
	void BuildRosterPanel(UVerticalBox* ControlsColumn);
	void BuildRosterActions(UVerticalBox* ControlsColumn);
	/** Load Decal and Load RynthCore, in Column. */
	void BuildPluginChoices(UVerticalBox& Column);
	/** Enter World to Quit, bound to what they do and not yet placed. */
	void MakeRosterControls();
	void BuildDeleteConfirmation(UVerticalBox* ControlsColumn);
	/** Paint the delete prompt's plate for the current contrast and theme. */
	void PaintDeleteConfirmation();
	/** The creator's actions: one row across the frame, under both columns (#2078). */
	void BuildCreationActions(UVerticalBox* Root);
	/** Paint what follows the palette by hand: the backdrop art's tint and the scroll bars. */
	void PaintCodexSurfaces();
	/** Fit or restore RosterScroll and CreationSkillDetailScroll's skin painters (returns true when skinning changed). */
	bool ApplyScrollBarTheme();
	/** Apply theme-appropriate button gaps and bottom padding to shell action rows. */
	void ApplyActionSpacing();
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
	void ApplyCreateTooltip();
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
	/** Show the page's controls, laid out again. */
	void RebuildCreationControls();
	/** Bind the page's controls to the draft where they stand. */
	void ShowCreationControls();
	/** The credits left: the header's line, and which of Create and its confirmation is offered. */
	void RefreshCreationCredits();
	/** #8332: show the credits left on the Profession and Skills pages (CreationPointsRow), hide it elsewhere. */
	void RefreshCreationPoints();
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
	/**
	 * Whether a skill can step down and up now. While a heritage, gender or profession edit settles, they keep their last
	 * settled states (review 16).
	 */
	TPair<bool, bool> FindCreationSkillSteps(int32 SkillId);
	/**
	 * The same page over the scene (#9476, AcPreWorldScreenSkillsScene.cpp): the skills by what they are for, each in its
	 * place whatever its level.
	 */
	void RebuildCreateSkills();
	void RefreshCreateSkillWords();
	FString DescribeCreateSkills() const;
	UAcUiListRow* FindOrAddCreationSkillRow(int32 SkillId);
	UAcUiSection* FindOrAddCreationSkillSection(int32 Section);
	void HandleCreationSkillRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleCreationSkillButtonClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleCreationSkillSectionChanged(UAcUiSection& Section, bool bExpanded, const FAcUiPayload& Payload);
	/** Select a skill for the detail box (INDEX_NONE: none). */
	void SelectCreationSkill(int32 SkillId);
	/** The skill whose lower (-1) or raise (+1) button holds the keyboard, or INDEX_NONE. */
	int32 FindFocusedCreationSkill(int32& OutDirection) const;
	/** After a skill step re-sorted the list, keep its scroll offset where it was (#8355). */
	void HoldCreationSkillScroll();
	/** The player scrolled the list (wheel, bar): a skill step's scroll hold gives way to it. */
	UFUNCTION()
	void HandleRosterUserScrolled(float CurrentOffset);
	/** Give Widget the keyboard: the player's focus in play, Slate's directly with no player (tests). */
	void FocusControl(UWidget* Widget);
	/** Left/Right in the creator: an arrow's sibling, the next tab, or the next action. */
	bool MoveCreationSideFocus(int32 Direction);
	void RebuildTownMarkers();
	void SetCreationPage(int32 Page);
	/** The step a key press asks for, with the focus placed as the pad (bPad) or the keyboard has it. */
	void TurnCreationPage(int32 Page, bool bPad);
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
	/** The settle pass's part for the tip card: it collapses when the Codex block would not fit the screen's height. */
	void FitTipCard(SWidget& Content, const FGeometry& Geometry);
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

	/**
	 * Character select over the character's scene (#9476, AcPreWorldScreenScene.cpp). SelectStage lays it out; the
	 * controls, the rows and what they do are the ones above.
	 */
	void BuildSceneLayer(UOverlay& FrameStack);
	/** Puts the select controls in the stage, in place of the controls column. */
	void PlaceSceneControls();
	/** Which of the frame's layers shows for the state the screen is in: the stage, or Root (the creator, a wait). */
	void UpdateSceneLayer();
	/** The scene, or the ground it stands on, can be seen behind the interface. */
	bool IsSceneThrough() const;
	/** From select to the creator or back over the scene, the old interface is still leaving: nothing changes until it has. */
	bool IsChangingStage() const;
	/** That, or the new interface is not in sight yet: no key and no pad acts on either. */
	bool AreStagesUnready() const;
	/** A row's words, and the light it shows, from the character's record. */
	void PresentSceneRow(int32 RowSlot, const FAcPreWorldIdentityValue& Identity, bool bSelected);
	/** The selected character's name and what is known of them, and the view's other words. */
	void PresentSceneSelection();
	void TickScene(float DeltaSeconds);
	/** The scene's domain, while there is one. */
	UAcCharacterSceneDomain* FindScene() const;
	/** What an entry says once it has taken long; empty before. */
	FText FindLongEntryStatus() const;
	const FAcCharacterLook* FindLook(const FAcPreWorldIdentityValue& Identity, bool& bOutLoading) const;
	/** The roster's controls are out of sight (a wait), so none may hold the keyboard. */
	bool AreRosterControlsHidden() const;
	/** Select the next (1) or previous (-1) character that can be, round the end. False with no other. */
	bool StepSelection(int32 Direction, bool bFocusRow);
	/** The arrow keys over the scene, by where things are: Direction is (-1, 0) for Left, (0, 1) for Down. */
	bool MoveSceneFocus(const FIntPoint& Direction);
	bool FocusSelectedRow();
	/** A key at the list over the scene: the arrows, the shoulder buttons, and Enter on the selected row. */
	bool HandleSceneKey(const FKeyEvent& KeyEvent);
	/** The delete confirmation as a small dialog under the figure it is about. */
	void DressDeleteConfirmation();
	/** The tip as words on the scene, without its panel. */
	void UndressTipCard();
	/** What the tip says after its first line, on the character screens. */
	void PresentTipSteps(TConstArrayView<FText> Steps);
	/** The scene is open there, with no panel over it: a drag from it turns the figure. */
	bool MayTurnFigureFrom(const FVector2D& ScreenPosition) const;
	/**
	 * Character create over its scene (#9476, AcPreWorldScreenCreateScene.cpp). CreateStage lays it out; the controls it
	 * holds and what they do are the creator's own.
	 */
	void PlaceCreateControls();
	/** Fill the stage for the page and the presented draft. */
	void PresentCreateStage();
	/** Shows the starting gear's pictures as they load. */
	void TickCreateGear(float DeltaSeconds);
	/** A page's choices as a list: its options, in the catalog's order, by the art's names. */
	void PresentCreateChoices(EAcPreWorldCreationField Field);
	/** The summary's words under the name: who the character is and where they go, and the skills they are best at. */
	FText DescribeCreateCharacter() const;
	FText DescribeBestSkills() const;
	/** The summary's way back to what is not spent: the attribute points, or the skill credits. */
	void HandleCreateSpend(bool bPoints);
	/** The trained and specialized skills with their scores; those everybody has go to OutEverybodys when it is given. */
	void GatherCreateSkillFacts(TArray<FAcCharacterCreateFact>& OutFacts, FText* OutEverybodys = nullptr) const;
	/** The appearance choice just made: the camera comes in for the head and goes back out for the clothes. */
	void FrameCreationField(EAcPreWorldCreationField Field);
	/** The arrow keys over the scene, by where things are: Direction is (-1, 0) for Left, (0, 1) for Down. */
	bool MoveCreateFocus(const FIntPoint& Direction);
	/**
	 * What a step in Direction from a skill's button (Side) goes to in the list, among Controls: up and down the next skill's
	 * button on the same side, else what it has; across the skill's own other button. Null past the end. Up from no skill
	 * (INDEX_NONE) is the last one.
	 */
	UWidget* FindSkillBeside(const TArray<UWidget*>& Controls, int32 Skill, int32 Side, const FIntPoint& Direction) const;
	/** Tab and Shift+Tab over the scene: through the step's controls as they read, round from the last to the first. */
	bool CycleCreateFocus(int32 Direction);
	/** A key in the creator over its scene, before the creator's own keys. */
	bool HandleCreateSceneKey(const FKeyEvent& KeyEvent);
	/** Gamepad play (#9506): the pad's layer asks this shell through PadShell, and its keys come here before the keyboard's. */
	void StartPad();
	void StopPad();
	void TickPad(float DeltaSeconds);
	/** A step on what holds the keyboard: a choice's value, or a skill lowered or raised. */
	bool StepPadValue(int32 Direction, bool bRepeat);
	void FocusPadStep();
	/** Over to the left or the right panel, level with where the pad is. */
	void FocusPadPanel(bool bRight);
	/** A row of values is held whole by the pad, and by one of its controls for the keyboard: moves the focus from one to the other. */
	void SettlePadRow();
	/** The pad's focus is on a whole row (UAcPadRow). */
	bool IsPadRowHeld() const;
	/** Both of the step's panels have something to change, so the triggers lead from one to the other. */
	bool CanCrossPadPanels() const;
	void RememberPadPanel();
	bool HandlePadKey(const FKeyEvent& KeyEvent);
	TSharedPtr<class IAcGamepadShell> PadShell;

	/** The wheel over the open scene moves the camera nearer or back. */
	bool WheelFigure(const FPointerEvent& MouseEvent);
	/** Character select's camera nearer to the character chosen, or farther below 0; the next one is seen from as near. */
	void ZoomSelected(float Nearer);
	/** How near that camera stands (AcCharacterSceneFraming): the whole figure each time the list opens (#10495). */
	float SelectCloseness = 0.0f;
	/** The creator's controls that can hold the keyboard now, over the scene. */
	TArray<UWidget*> GatherCreateControls() const;
	/** Where the keyboard goes from the step line: the step's current choice, or its first control. */
	UWidget* FindCreateEntry() const;
	/** Where the last step starts: Create once the character is ready, or its name. */
	UWidget* FindSummaryStart() const;
	/** Give Widget the keyboard and bring it into its list's view; a skill's button selects its skill. */
	void FocusCreateControl(UWidget& Widget);
	void HandleCreateChoice(int32 Value, EAcPreWorldCreationField Field);
	void HandleCreateSkill(int32 SkillId, int32 Direction);
	/** Something worn (headgear too), whose rows go across the figure from the face's. */
	static bool IsWornField(EAcPreWorldCreationField Field);
	/** The appearance rows as the scene's narrow panels say them: each part's name once, then its color and shade. */
	static TArray<FAcPreWorldCreationChoiceRow> ShortenCreateRows(const TArray<FAcPreWorldCreationChoiceRow>& Rows,
		uint32 Heritage);
	void StepCreationPage(int32 Direction);
	UFUNCTION()
	void HandleCreationGender(int32 TabIndex);
	UFUNCTION()
	void HandleCreationBack();
	UFUNCTION()
	void HandleCreationNext();
	UFUNCTION()
	void HandlePreviousCharacter();
	UFUNCTION()
	void HandleNextCharacter();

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
	/** The scroll box the rows are in: RosterScroll, or the stage's own over the scene. */
	UPROPERTY(Transient) TObjectPtr<UScrollBox> RosterListScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> RosterBox;
	/** The creation page's choice rows (PreWorldCreationSteps), beside the roster in its scroll box. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> CreationStepsBox;
	/** The creation page's note (loading, the summary's review note). */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CreationNoteText;
	/**
	 * #8332: the credits left where they are spent, pinned over the list (it does not scroll away): attribute points
	 * on the Profession page, skill credits on the Skills page (retail's "Skill Credits" over its list).
	 */
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> CreationPointsRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CreationPointsLabel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CreationPointsValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> EnterButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CreateButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> RosterActions = nullptr;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> DeleteConfirmationActions = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> DeleteButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> RestoreButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> QuitButton = nullptr;
	/** Shown only in lobby mode (UAcPreWorldDomain::IsServerListOffered). */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ServerListButton = nullptr;
	/** #5934: the saved Load Decal choice, on the roster page where it is offered (UAcPreWorldDomain::IsLoadDecalOffered). */
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> LoadDecalCheck = nullptr;
	/** The saved Load RynthCore choice, below Load Decal where it is offered (UAcPreWorldDomain::IsLoadRynthCoreOffered). */
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> LoadRynthCoreCheck = nullptr;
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
	/** Over the picture: the in-game Map's own drawing, once its tiles are there (#10180). */
	UPROPERTY(Transient) TObjectPtr<UAcPreWorldTownMap> TownMap;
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
	UPROPERTY(Transient) TObjectPtr<USizeBox> BrandRuleWidth = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BrandTagline = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BrandStatusText = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> TipCard = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TipText = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> TipSteps;
	/** #8196: the Seasons notice, the snowfall over the backdrop and the emblem's Winter hat. */
	UPROPERTY(Transient) TObjectPtr<UWidget> SeasonsNotice = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SeasonsNoticeOptionsButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SeasonsNoticeDismissButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcPreWorldSnowfall> Snowfall = nullptr;
	/** #9476: character select over its scene; null in the current layout. */
	UPROPERTY(Transient) TObjectPtr<UAcCharacterSelectStage> SelectStage = nullptr;
	/** #9476: character create over its scene, with SelectStage. */
	UPROPERTY(Transient) TObjectPtr<UAcCharacterCreateStage> CreateStage = nullptr;
	/** Asked before the creator over the scene is left with a changed character. */
	UPROPERTY(Transient) TObjectPtr<class UAcCharacterLeaveQuestion> LeaveQuestion = nullptr;
	bool IsLeaveQuestionOpen() const;
	/** The clothing's choice rows over the scene, across the figure from the face's (AppearanceEditor). */
	UPROPERTY(Transient) TObjectPtr<UAcAppearanceEditor> ClothingEditor = nullptr;
	/** The current layout's column, which the scene layout keeps for the waits. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> RootBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UImage> WinterHat = nullptr;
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
	UPROPERTY(Transient) TObjectPtr<UScrollBox> CreationSkillDetailScroll = nullptr;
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
	/** Over the scene: the rows were put in order while the draft was still settling, so once more when it has. */
	bool bCreateSkillOrderUnsettled = false;
	/** The Text Scale the rows' button columns were arranged at. */
	float CreationSkillTextScale = -1.0f;
	/** A click on a row's button that moves it waits until Slate lets the clicked tree go (#1928). */
	FAcUiDeferredRebuild CreationSkillLayoutRebuild;
	/** A key that changes the step waits so too: the stage moves the rows' column, which may hold the focus (#10118). */
	FAcUiDeferredRebuild CreationPageTurn;
	/** The list's scroll offset before a skill step, kept through its re-sort for the frames left (#8355). */
	float CreationSkillHeldScroll = 0.0f;
	int32 CreationSkillHeldScrollFrames = 0;
	/** Over the scene, the page just opened: for the frames left, until its rows are laid out, the skill it opens at is
	 *  brought to the middle of the list. */
	int32 CreationSkillOpenFrames = 0;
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
	/** The markers were last placed on the Map's drawing, not on the picture. */
	bool bMarkersOnLand = false;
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
	/** What the server refused, once the player has changed the name since: the creator's scene no longer shows it. */
	FString AnsweredRefusal;
	/** The create action is off because the account is full, as its tooltip was last told. */
	bool bToldAccountFull = false;
	bool bDeleteConfirmationOpen = false;
	/** This screen opened the calibration once already (by itself or for tooling); it never re-offers. */
	bool bBrightnessCalibrationOffered = false;
	/** This screen opened the keybind prompt once already; it never re-offers. */
	bool bKeybindPresetOffered = false;
	/** This screen opened the theme picker once already; it never re-offers. */
	bool bThemePickerOffered = false;
	/** The tip this screen shows (an AcPreWorldTips::ETip), chosen once; INDEX_NONE before the first choice. */
	int32 TipChoice = INDEX_NONE;
	/** The card tells a player with no character yet how to begin. */
	bool bTipForNewcomer = false;
	bool bTipForGamepad = false;
	/** The bindings revision the tip was last worded for, so a rebind rewords it. */
	uint64 TipBindingsRevision = MAX_uint64;
	bool bTipFeedbackAvailable = false;
	/** ApplyWaitingState's last answer: the card hides while the screen waits. */
	bool bTipWaiting = true;
	/** FitTipCard's last answer: the Codex block has no room for the card on this screen. */
	bool bTipNoRoom = false;
	/** True when the brand emblem file loaded in BuildBrandEmblem. */
	bool bHasBrandEmblem = false;
	/** Optional branding collapsed when RosterBrandColumn lacks vertical room (e.g. UI 1.5 + Text 1.5). */
	bool bBrandEmblemCollapsed = false;
	bool bBrandTaglineCollapsed = false;
	/** #8196: this screen shows the Seasons notice; it stays until answered. */
	bool bSeasonsNoticeShowing = false;
	/** The player answered the notice on this screen: it does not come back, even when forced. */
	bool bSeasonsNoticeAnswered = false;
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
	/** #9476: how solid the ground behind the interface is: 1 hides the scene while it is not whole. */
	float BackdropOpacity = 1.0f;
	FAcCharacterFigureTurn FigureTurn;
	/** The player last used the pointer: focus the scene layout hands back shows no keyboard edge. */
	bool bPointerLeads = true;
	/** How much of the snowfall shows: it falls only where the scene has snow. */
	float SnowLight = 0.0f;
	/** Until when the starting gear waits to look again for pictures still loading; negative when it has them all. */
	float CreateGearSeconds = -1.0f;
	/** The creator's row held while the keyboard reads on through the words after its list. */
	TWeakObjectPtr<UWidget> CreateReadPast;
	/** The scene still shows the character before the one selected, and the screen says so. */
	bool bSceneOnTheWay = false;
	/** The place that is coming, while it has a name. */
	FText ScenePlaceOnTheWay;
	/** What the creator says meanwhile: "Loading", and the place. Empty: nothing is on its way. */
	FText DescribeSceneOnTheWay() const;
	/** A refresh waits for the old screen's interface to leave (IsChangingStage). */
	bool bRefreshHeld = false;
	/** Character select: scrolls the selected row whole into view when the selection, its place in the list or the list's size changes. */
	void KeepSelectedRowInView();
	int64 RowInViewGid = 0;
	/** The list's height, and that of its rows down to the selected one, when that was last done. */
	FVector2D RowInViewSize = FVector2D::ZeroVector;
	/** How long the way into the world has taken so far, over the scene. */
	float EnteringSeconds = 0.0f;
	/** The appearance choice last made was a piece of clothing (FrameCreationField). */
	bool bCreationShowsClothing = false;
	/** What the gender strip was last labelled: it is relabelled only on a change, as a rebuild drops its focus. */
	FText CreationGenderLabels;
	/** The look records' revision the rows were last filled from. */
	uint32 PresentedLookRevision = 0;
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
	bool bRosterScrollSkinned = false;
	bool bSkillDetailScrollSkinned = false;
	FVector2D LayoutSettleCanvas = FVector2D::ZeroVector;
	SWidget* LayoutSettleContent = nullptr;
	FGeometry LayoutSettleGeometry;
	bool bLayoutSettlePrepassed = false;
};
