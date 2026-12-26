#pragma once

#include "CoreMinimal.h"
#include "AcEscapeDismissable.h"
#include "AcCharacterModel.h"
#include "AcTitleModel.h"
#include "AcHousingModel.h"
#include "AcHudPanel.h"
#include "AcUiInventoryModel.h"
#include "AcCharacterSheetTypes.h"
#include "Kit/AcUiDeferredRebuild.h"
#include "Kit/AcUiKitTypes.h"
#include "AcCharacterSheet.generated.h"

class UAcCharacterDomain;
class UAcHousingDomain;
class UAcMagicModel;
class UAcSocialModel;
class UAcUiInventoryModel;
class UAcUiButton;
class UAcUiConfirmation;
class UAcUiLevelFrame;
class UAcUiListRow;
class UAcUiSection;
class UAcUiStateBlock;
class UAcUiTextField;
class UAcUiWindowFrame;
class UBorder;
class UHorizontalBox;
class UOverlay;
class UPanelWidget;
class UProgressBar;
class UScrollBox;
class USizeBox;
class UTextBlock;
class UVerticalBox;
struct FAcCantripReport;
struct FAcCantripRow;
struct FAcUiRichTooltipContent;

/**
 * The sheet's preferences as the player left them, which is what SavePreferences writes: a change
 * tooling makes (ac_ui, the UI gallery) shows on screen but never reaches it.
 */
struct FAcCharacterSheetPreferences
{
	EAcCharacterSheetTab LastTab = EAcCharacterSheetTab::Attributes;
	FString SkillSearch;
	FString TitleSearch;
	TMap<FName, bool> SectionCollapsed;
};

/**
 * A tab's page as last refreshed: the rows it shows (RowKey, in order), and whether it is stale; and where the player
 * left it (its scroll offset and selected row), so a tab switch comes back to the same place.
 */
struct FAcCharacterSheetPageState
{
	TArray<uint64> ShownRows;
	bool bStale = true;
	float ScrollOffset = 0.0f;
	EAcCharacterSheetRowKind SelectedKind = EAcCharacterSheetRowKind::None;
	int32 SelectedId = 0;
};
/**
 * ADR 0018 native character sheet on the ADR 0046 kit: a framed, resizable window (its title,
 * eight tabs and status line on UAcUiWindowFrame), collapsible sections (UAcUiSection) of list rows
 * in columns (UAcUiListRow) with rich tooltips, a Search-role kit field for skills and titles, kit
 * buttons, a state block (CharacterState) for the loading, empty and no-match states, and two kit
 * confirmations that ask in place: Train (CharacterTrainPrompt, over the selection footer) and
 * Abandon (CharacterAbandonPrompt, on the Property tab). Each tab is a page of its own, built when
 * it first shows and kept (#2418): a tab switch shows its page, refreshed only when what it shows
 * changed since. Rows are kept by what they show and named for it (CharacterSkillRow14), sections
 * by key (CharacterSectionAugmentationsNotAcquired), the Property controls by name (CharacterHouseRecall); a
 * refresh updates them in place and a search hides the rows it leaves out. Also the replacement
 * seam for a skinned sheet.
 */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcCharacterSheetWidget : public UAcHudPanel, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcCharacterSheetWidget(const FObjectInitializer& ObjectInitializer);
	void SetCharacterDomain(UAcCharacterDomain* InDomain);
	void SetCharacterSheetOpen(bool bOpen);
	bool IsCharacterSheetOpen() const { return bCharacterSheetOpen; }
	virtual bool DismissForEscape() override;
	/** The skill and title search (ui.window_search); shown on the Skills and Titles tabs. */
	virtual bool HasSearchField() const override;
	virtual bool FocusSearchField() override;
	EAcCharacterSheetTab GetActiveTab() const { return ActiveTab; }
	/** The rows the shown tab shows now (in expanded sections, matching the search). */
	int32 GetVisibleRowCount() const;
	int32 GetSelectedRowId() const { return SelectedId; }
	FString GetSkillSearchText() const { return SkillSearchText; }
	uint64 GetContentRebuildCount() const { return ContentRebuildCount; }
	/** The window's size in layout units (the resizable frame's), or zero before it is built. */
	FVector2D GetFrameSize() const;

	void SelectTab(EAcCharacterSheetTab Tab);
	void SetSkillSearchText(const FString& SearchText);
	bool SelectFirstVisibleRow();
	void SelectRow(EAcCharacterSheetRowKind Kind, int32 Id);
	/** Expand or collapse a section as a click on its header does. */
	void ToggleSection(FName Section);

	virtual void DescribeForGamepad(FAcGamepadWindow& Out) override;

	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	friend class UAcCharacterDomain;
	friend class UAcCharacterOperationController;
	/** Automation tests reach the sheet's state and models (Private/AcCharacterSheetWidgetTests.cpp). */
	friend struct FAcCharacterSheetWidgetTestAccess;

	/** What the sheet shows changed: every page is stale, and the shown one refreshes. */
	void ApplyModel();
	/** RebuildWidget's part: the selection footer under Root, inside the training prompt. */
	void BuildFooter(UVerticalBox* Root);
	/** Retail's header over the Attributes list: who the character is, its experience and its level. */
	void BuildHeader(UVerticalBox* Root);
	void RefreshHeader();
	/** The Luminance tab's spent summary row over the seer list ("Luminance Spent", "0 / 19,000,000 (0%)"). */
	void BuildLuminanceBar(UVerticalBox* Root);
	void RefreshLuminanceBar();
	/** Size the header XP bar for the skin in effect (ACUI's meter_xp vs Mattekar/Classic's 5-unit strip). */
	void ApplyHeaderProgressStyle();
	/** The header's identity: the domain's, or the one a test set. */
	FAcCharacterSheetIdentity GetIdentity() const;
	/** The footer's heading and its two label/value lines on the Attributes and Skills tabs (RefreshFooter). */
	/** The Attributes and Skills footer's words: what to do, or what the selection costs to raise or train. */
	void RefreshStatFooter();
	/**
	 * The heading's runs after its value, as retail's: what vitae takes from Raw (on a skill or vital) and what
	 * enchantments add or take from there to Effective; a zero part shows nothing.
	 */
	void SetFooterHeadingModifiers(int32 Effective, int32 Raw, float VitaeMultiplier);
	void SetFooterLines(const FText& Heading, const FText& FirstLabel, const FText& FirstValue,
		const FText& SecondLabel, const FText& SecondValue);
	/** The frame's status line: level, unassigned XP and skill credits (exact values on hover). */
	void ApplyStatus();
	/** Refresh the shown tab's page from the models (Content is that page). */
	void RebuildContent();
	/** Show the active tab's page, the others collapsed; refresh it only when it is stale or not built. */
	void ShowActivePage();
	/** Scroll the active page back to where the player left it and select its row again, if it still shows. */
	void RestorePagePlace();
	/** The page Tab's search filters goes stale (refreshed when it next shows). */
	void MarkPageStale(EAcCharacterSheetTab Tab);
	/**
	 * Put Child next under Parent in this refresh (with Padding): a child already there stays, with its
	 * Slate; one that is not there takes the place, and what followed it in Parent is taken out (placed
	 * again when it comes). RebuildContent takes out whatever a placed panel holds past its placed children.
	 */
	void PlaceChild(UPanelWidget& Parent, UWidget& Child, const FMargin& ChildPadding);
	/** A kept text block of a page by name (CharacterTitlesCurrentHeading, CharacterSkillHeadingTrained), placed under Content. */
	UTextBlock* PlacePageText(FName Name, const FText& Text, int32 Size, const FLinearColor& Color,
		const FMargin& ChildPadding);
	/**
	 * A kept group heading of a page by name, placed under Content: a skin with heading pieces (ACUI) draws its
	 * marker, title and line (AcUiKitHeading); any other is PlacePageText's accent text at size 12.
	 */
	UWidget* PlacePageHeading(FName Name, const FText& Text, const FMargin& ChildPadding);
	/**
	 * Show the pooled state block (CharacterState) in the content, in Kind, with an optional
	 * action ("Clear search"); an empty ActionLabel shows none.
	 */
	void ShowState(EAcUiStateKind Kind, const FText& Title, const FText& Detail,
		const FText& ActionLabel = FText::GetEmpty());
	void BuildAttributes();
	void BuildSkills();
	void BuildAugmentations();
	void BuildTitles();
	void BuildProperty();
	void BuildInformation();
	void BuildCantrips();
	void RefreshCantripIcons();
	void BuildLuminance();
	/** Retail's Character Information facts: a test's override, else the domain's. */
	bool GetInformation(FAcCharacterInformation& OutInformation) const;
	/** Under ACUI, frame ContentScroll in list_box while the Information tab shows populated facts. */
	void UpdateInformationScrollFrame();
	/**
	 * Rebuilds the open Information page when the Society it shows changed (#8978): a membership or
	 * rank update reaches the player's qualities without a character-model change, so nothing else
	 * marks the page stale. Throttled by the caller; returns whether it rebuilt.
	 */
	bool RefreshInformationIfSocietyChanged();
	/** The Property tab without a house, and its parts with one. */
	void BuildPropertyNoHouse();
	void BuildPropertyActions();
	/** The guest list (pooled kit rows, one selectable), what acts on the selected guest, and Add guest. */
	void BuildPropertyGuests();
	/** Mark the selected guest's row and relabel what acts on it (no rebuild: a click on a row). */
	void ApplyGuestSelection();
	/** The selected guest as the model has them now; false when none is selected or they left. */
	bool FindSelectedGuest(FAcHousingGuestValue& OutGuest) const;
	void BuildPropertyDangerZone();
	/**
	 * Add the pooled section Key under Parent, titled and counted, expanded as the player left it: its
	 * rows box to add rows to, or null while it is collapsed (a collapsed section holds no rows).
	 */
	UVerticalBox* AddSection(UVerticalBox* Parent, FName Key, const FText& Title, int32 Count,
		float TopPadding = 10.0f);
	/** An attribute's or vital's row; TopGap sets it apart from the row above (the vitals after the attributes). */
	void AddStatRow(UVerticalBox* Parent, const FAcCharacterStatValue& Value, float TopGap = 0.0f);
	/** A skill's row; one the search leaves out stays in its place, hidden (bShown false). */
	void AddSkillRow(UVerticalBox* Parent, const FAcCharacterSkillValue& Value, bool bShown);
	void AddAugmentationRow(
		UVerticalBox* Parent, const FAcCharacterAugmentationValue& Value);
	void AddCantripRow(UVerticalBox* Parent, const FAcCantripRow& Value);
	void AddLuminanceRow(UVerticalBox* Parent, const struct FAcLuminanceAuraDefinition& Aura, int32 Rank);
	/**
	 * Kind and Id's row, given these cells and placed next under Parent; hidden when not bShown (a
	 * search's filter). Its rich tooltip reads the model as it shows.
	 */
	UAcUiListRow* AddRow(UVerticalBox* Parent, EAcCharacterSheetRowKind Kind, int32 Id,
		const FText& Name, const FText& Detail, const FText& Value, EAcUiTone ValueTone,
		bool bUnavailable = false, bool bShown = true, float TopGap = 0.0f);
	/** The pools: rows by what they show, sections by key, the Property controls by name. */
	UAcUiListRow* AcquireRow(EAcCharacterSheetRowKind Kind, int32 Id);
	UAcUiListRow* AcquireGuestRow(int32 Index);
	UAcUiSection* AcquireSection(FName Key);
	UAcUiButton* AcquirePropertyButton(FName Name, const FText& Label,
		EAcUiButtonRole Role = EAcUiButtonRole::Secondary);
	void RefreshFooter();
	void RefreshTabs();
	/** Shows the tabs of what the server supports, and leaves one it does not (AcServerFeatures). */
	void RefreshOfferedTabs();
	bool IsTabOffered(EAcCharacterSheetTab Tab) const;
	void ClearSelection();
	void LoadPreferences();
	/**
	 * The player changed the tab, the shown search or Section's state: keep it as theirs, to save.
	 * Not while tooling acts (see SavePreferences): what it changes lasts this session only.
	 */
	void NoteTabChanged();
	void NoteSearchChanged();
	void NoteSectionChanged(FName Section);
	/**
	 * Write the player's preferences (SavedPreferences) to their user config when they changed
	 * one, and with bFlush the config to disk (a close does; #2418: a tab or section click only
	 * writes the config, so it costs no file write). Never while a tooling op acts
	 * (FAcUiToolingLayoutScope) or the layout profile is session read-only.
	 */
	void SavePreferences(bool bFlush = true);
	/** SavePreferences' part: SavedPreferences into the user config (in memory). */
	void WritePreferencesToConfig();
	bool IsPreferenceWriteBlocked() const;
	bool IsSectionCollapsed(FName Section) const;
	void SetDefaultSectionStates();
	/** A section's header was clicked (or ToggleSection): keep its new state and rebuild. */
	void ApplySectionExpansion(FName Section, bool bExpanded);
	bool SkillMatchesSearch(const FAcCharacterSkillValue& Value) const;
	bool TitleMatchesSearch(const FAcTitleValue& Value) const;
	/** The rich tooltip of the row showing Kind and Id, from the model as it is now; empty when gone. */
	FAcUiRichTooltipContent BuildRowTooltip(EAcCharacterSheetRowKind Kind, int32 Id) const;
	/** The footer's lines for the selection (retail's: the value, then what raising costs). */
	FText SelectedDetail() const;
	EAcCharacterAdvancementTarget SelectedAdvancementTarget() const;
	/** Ask the training question in place of the footer (the domain's proposal is pending). */
	void ShowTrainConfirmation(
		const FString& SkillName, int32 CreditCost,
		int32 RemainingCredits);
	/** The domain ended its proposal: put the footer back (the prompt's answer then asks nothing more). */
	void DismissTrainConfirmation();
	bool IsTrainPromptPending() const;
	bool IsAbandonPromptPending() const;
	bool ActivateTrainConfirmationForDiagnostic(bool bConfirm);
	bool ActivateSetTitleForDiagnostic(int32 TitleId);
	/** A value's tone against its base: buffed Positive, debuffed Negative. */
	EAcUiTone DeltaTone(int32 BaseValue, int32 EffectiveValue) const;
	void SubmitHousingManagement(uint32 Action, bool bValue,
		const FString& Name = FString());
	void RefreshHousingButtons();
	/** The bridge's Housing domain (its actions and their refusals); null without a bridge. */
	UAcHousingDomain* FindHousingDomain() const;

	void HandleRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleGuestRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleSectionExpansionChanged(UAcUiSection& Section, bool bExpanded, const FAcUiPayload& Payload);
	UFUNCTION() void HandleTabSelected(int32 TabIndex);
	UFUNCTION() void HandleModelChanged();
	UFUNCTION() void HandleTitleModelChanged();
	UFUNCTION() void HandleHousingModelChanged();
	/** Rebuilds the Property tab only when the player joins or leaves an allegiance. */
	UFUNCTION() void HandleSocialModelChanged();
	/** Refreshes the Information tab on burden changes and the Cantrips page on equipped item, appraisal, or spell table changes. */
	UFUNCTION() void HandleInventoryModelChanged();
	UFUNCTION() void HandleInventoryDetailChanged(const FAcUiInventoryDetail& Detail);
	UFUNCTION() void HandleMagicModelChanged();
	UFUNCTION() void HandleSearchChanged(const FText& Text);
	UFUNCTION() void HandleRaise1Clicked();
	UFUNCTION() void HandleRaise10Clicked();
	UFUNCTION() void HandleTrainClicked();
	UFUNCTION() void HandleSetTitleClicked();
	void HandleTrainPromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void HandleTrainPromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void HandleAbandonPromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void HandleStateActionClicked(UAcUiStateBlock& State, const FAcUiPayload& Payload);
	UFUNCTION() void HandleHouseRecallClicked();
	UFUNCTION() void HandleMansionRecallClicked();
	UFUNCTION() void HandleOpenHouseClicked();
	UFUNCTION() void HandleAllegianceGuestClicked();
	UFUNCTION() void HandleAllegianceStorageClicked();
	UFUNCTION() void HandleHookVisibilityClicked();
	UFUNCTION() void HandleGuestAddClicked();
	UFUNCTION() void HandleGuestRemoveClicked();
	/** Grant or revoke the selected guest's storage access, by what they have now. */
	UFUNCTION() void HandleGuestStorageClicked();
	/** Boot the selected guest, by the model's name for them (retail's /house boot). */
	UFUNCTION() void HandleGuestBootClicked();
	/** Boot whoever the name field names: an open house's visitors are on no list. */
	UFUNCTION() void HandleNamedBootClicked();
	UFUNCTION() void HandleBootAllClicked();
	UFUNCTION() void HandleRemoveAllGuestsClicked();
	UFUNCTION() void HandleRemoveAllStorageClicked();
	UFUNCTION() void HandleAbandonBeginClicked();
	UFUNCTION() void HandleHousingGuestNameChanged(const FText& Text);

	UPROPERTY(Transient) TObjectPtr<UAcCharacterDomain> Domain;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterModel> Model;
	UPROPERTY(Transient) TObjectPtr<UAcTitleModel> TitleModel;
	UPROPERTY(Transient) TObjectPtr<UAcHousingModel> HousingModel;
	/** Whether the player is in an allegiance decides the allegiance access buttons. */
	UPROPERTY(Transient) TObjectPtr<UAcSocialModel> SocialModel = nullptr;
	/** Carried burden (Information) and equipped items, appraisals, and spell catalog (Cantrips). */
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> InventoryModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcMagicModel> MagicModel = nullptr;
	TSharedPtr<FAcCantripReport> CachedCantripReport;
	uint64 LastCantripIconResidencyGeneration = 0u;
	bool bKnownOutsideAllegiance = false;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> SearchBox;
	/** The Luminance tab's summary row above ContentScroll (pinned above the list_box). */
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> LuminanceBar = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LuminanceSpentLabel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LuminanceSpentValue = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ContentScroll;
	/** The tabs' pages, in tab order (CharacterPage<n>), under the scroll box's CharacterSheetContent. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> PagesBox = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UVerticalBox>> Pages;
	/** The active tab's page: what the tab builders build into. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Content;
	UPROPERTY(Transient) TObjectPtr<UBorder> Footer;
	/** Asks the training question in place of the footer's row (CharacterTrainPrompt). */
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> TrainPrompt;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FooterText;
	/** The Attributes and Skills footer: what to do, or the selection ("Self: 10"), over two label/value lines. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> FooterLines = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FooterHeading = nullptr;
	/** After the heading's value, as retail's: what vitae takes (" (-1)"), then what enchantments add or take. */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FooterHeadingVitae = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FooterHeadingModifier = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> FooterLabels;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> FooterValues;
	/** The Attributes tab's header (BuildHeader). */
	UPROPERTY(Transient) TObjectPtr<UBorder> Header = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HeaderName = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HeaderDescription = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HeaderPlayerKiller = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HeaderTotalXp = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HeaderNextLevelLabel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> HeaderNextLevelXp = nullptr;
	UPROPERTY(Transient) TObjectPtr<UProgressBar> HeaderLevelProgress = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> HeaderLevelProgressTrack = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> HeaderLevelProgressSize = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiLevelFrame> HeaderLevel = nullptr;
	/** A test's identity for the header, in place of the domain's (FAcCharacterSheetWidgetTestAccess). */
	TOptional<FAcCharacterSheetIdentity> TestIdentity;
	/** A test's Character Information facts, in place of the domain's (FAcCharacterSheetWidgetTestAccess). */
	TOptional<FAcCharacterInformation> TestInformation;
	/** The loading, empty and no-match states (CharacterState), shown in the content. */
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> StateBlock;
	/** The Attributes and Skills footer's action cell: +1 over +10 (FooterRaise), or Train for an untrained skill. */
	UPROPERTY(Transient) TObjectPtr<UOverlay> FooterActions = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> FooterRaise = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Raise1Button;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> Raise10Button;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> TrainButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SetTitleButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> HousingGuestName;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> HouseRecallButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> MansionRecallButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> OpenHouseButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> AllegianceGuestButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> AllegianceStorageButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> HookVisibilityButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> GuestAddButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> GuestRemoveButton;
	/** The selected guest's storage toggle (CharacterGuestStorage), labelled from their access. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> GuestStorageButton;
	/** Boots the selected guest (CharacterGuestBoot). */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> GuestBootButton = nullptr;
	/** Boots the player the name field names (CharacterBootNamed). */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> NamedBootButton = nullptr;
	/** Boots everyone else on the property (CharacterBootAll). */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> BootAllButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> RemoveAllGuestsButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> RemoveAllStorageButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> AbandonButton;
	/** Asks before abandoning, in place of the Abandon button (CharacterAbandonPrompt); pooled. */
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> AbandonPrompt;
	/** Rows by what they show (RowKey: kind and id), named for it (CharacterSkillRow14). */
	UPROPERTY(Transient) TMap<uint64, TObjectPtr<UAcUiListRow>> RowPool;
	/** The pages' kept text blocks by name (PlacePageText). */
	UPROPERTY(Transient) TMap<FName, TObjectPtr<UTextBlock>> PageTextPool;
	/** The pages' kept skinned group headings by name (PlacePageHeading). */
	UPROPERTY(Transient) TMap<FName, TObjectPtr<UHorizontalBox>> PageHeadingPool;
	/** The Property tab's guest rows by slot (CharacterGuestRow<n>), under their header (CharacterGuestHeader). */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> GuestRowPool;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> GuestHeader = nullptr;
	/** A test's Housing domain, in place of the bridge's (FAcCharacterSheetWidgetTestAccess). */
	UPROPERTY(Transient) TObjectPtr<UAcHousingDomain> TestHousingDomain = nullptr;
	/** A test's record of what the sheet asks the Housing domain to do, in place of asking it. */
	TFunction<void(uint32 Action, bool bValue, const FString& Name)> TestHousingSubmit;
	/** Sections by key (CharacterSectionAugmentationsNotAcquired), each over its own rows box. */
	UPROPERTY(Transient) TMap<FName, TObjectPtr<UAcUiSection>> SectionPool;
	/** The Property tab's controls by name (CharacterHouseRecall). */
	UPROPERTY(Transient) TMap<FName, TObjectPtr<UAcUiButton>> PropertyButtonPool;

	TMap<FName, bool> SectionCollapsed;
	EAcCharacterSheetTab ActiveTab = EAcCharacterSheetTab::Attributes;
	/** The tab Attributes stands in for on a server that lacks it, until a server has it or another tab is chosen. */
	TOptional<EAcCharacterSheetTab> ReplacedTab;
	EAcCharacterSheetRowKind SelectedKind = EAcCharacterSheetRowKind::None;
	int32 SelectedId = 0;
	/** Per tab, in tab order. */
	TArray<FAcCharacterSheetPageState> PageStates;
	/** The children each panel placed into has had placed this refresh (PlaceChild). */
	TMap<UPanelWidget*, int32> PlacedCounts;
	FString SkillSearchText;
	FString TitleSearchText;
	FString HousingGuestDraft;
	/** The guest the player picked in the list (their object id), kept across rebuilds while they stay. */
	int64 SelectedGuestIid = 0;
	/** The user-config section the preferences live in (a test gives its own). */
	FString PreferencesSection;
	/** The preferences as the player left them (what is saved). */
	FAcCharacterSheetPreferences SavedPreferences;
	/** A rebuild asked for inside a click on the content (a Property button) waits for the next tick. */
	FAcUiDeferredRebuild ContentRebuild;
	uint64 ContentRebuildCount = 0;
	int32 LastInformationBurdenWeight = -1;
	int32 LastInformationBurdenCapacity = -1;
	/** The Society the Information page was built with, and the time to the next check of it. */
	FString LastInformationSocietyName;
	int32 LastInformationSocietyStanding = 0;
	float InformationSocietyCheckSeconds = 0.0f;
	bool bInformationPopulated = false;
	bool bCharacterSheetOpen = false;
	bool bPreferencesLoaded = false;
	/** The player changed a preference since the last write. */
	bool bPreferencesDirty = false;
	/** The config holds preferences written since the last flush to disk. */
	bool bPreferencesUnflushed = false;
	/** SavePreferences flushes the user config to disk (a test keeps it in memory). */
	bool bFlushPreferences = true;
};
