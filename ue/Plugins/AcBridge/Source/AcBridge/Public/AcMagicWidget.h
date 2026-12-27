#pragma once

#include "CoreMinimal.h"
#include "AcEscapeDismissable.h"
#include "AcGamepadWindow.h"
#include "AcHudPanel.h"
#include "AcLayoutProfileStore.h"
#include "Kit/AcUiKitTypes.h"
#include "AcMagicWidget.generated.h"

class UAcMagicDomain;
class UAcMagicModel;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiConfirmation;
class UAcUiContextMenu;
class UAcUiDropdown;
class UAcUiInventoryModel;
class UAcUiListRow;
class UAcUiStateBlock;
class UAcUiTabStrip;
class UAcUiTextField;
class UAcUiWindowFrame;
class UAcSpellDragOperation;
class UBorder;
class UHorizontalBox;
class UPanelWidget;
class UScrollBox;
class UTextBlock;
class UWidgetSwitcher;
struct FAcMagicEffectValue;
struct FAcMagicSpellValue;

/**
 * ADR 0035 Magic window, on the ADR 0046 P3 kit: the Spellbook tab (a search, school and level
 * check boxes, the learned spells in columns, paged 200 at a time, and the selected spell's
 * detail) and the Effects tab (a segmented filter, the active effects with their time left, and
 * the selected effect's detail). Rows are pooled by slot (MagicSpellRow<n>, MagicEffectRow<n>) and
 * rebound when the search, filters, page or model change; a state block stands in for a list with
 * nothing to show. Its size comes from the panel registry, and it resizes by the frame's grip.
 */
/** A shown row's spell art (#2334), so a newly resident icon, bubble or mark reaches it. */
struct FAcMagicIconBinding
{
	int64 IconId = 0;
	int32 ScarabLevel = 0;
	int32 Bitfield = 0;
	TWeakObjectPtr<UAcUiListRow> Row;
};

UCLASS()
class ACBRIDGE_API UAcMagicWidget final : public UAcHudPanel,
	public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcMagicWidget(const FObjectInitializer& ObjectInitializer);
	void SetMagicDomain(UAcMagicDomain* InDomain);
	void SetMagicOpen(bool bOpen);
	bool IsMagicOpen() const { return bMagicOpen; }
	virtual bool DismissForEscape() override;
	void DescribeForGamepad(FAcGamepadWindow& Out) override;
	/**
	 * The search field ui.window_search focuses (ADR 0046 section 6): MagicSearch, which filters
	 * the Spellbook tab, so the focus shows that tab first.
	 */
	virtual bool HasSearchField() const override;
	virtual bool FocusSearchField() override;
	/** Select a spell (or an effect) by its id, as a click on its row does. */
	void ActivateRow(int64 Identity, bool bEffect);
	/** Show or hide one school's (or level's) spells, tick its check box to match, and save the filters. */
	void SetFilter(bool bSchool, int32 Value, bool bEnabled);
	/** #9857: filter the Spellbook by target (All, Self, Other, CombatAndUtility), sync the strip, and save per character. */
	void SetTargetFilter(EAcSpellTargetFilter Filter);
	EAcSpellTargetFilter GetTargetFilter() const { return TargetFilter; }
	/**
	 * Show the schools and levels the character's layout profile saved (every one when it saved none): the domain
	 * calls it on each profile push, and the window when it gets its domain. The search is not saved.
	 */
	void FollowSavedSpellFilters();
	/**
	 * #7798: show the Components tab's filter and sort the character's layout profile saved (All, by name, when it
	 * saved none): on each profile push, and when the window gets its domain.
	 */
	void FollowSavedComponentView();
	/** #7798: the Components tab's filter (0 All, 1 In inventory, 2 Desired) and sort (0 Name, 1 Carried, 2 Desired). */
	void SetComponentView(int32 Filter, int32 Sort);
	int32 GetComponentFilter() const { return ComponentFilter; }
	int32 GetComponentSort() const { return ComponentSort; }
	void SetActiveTabForVerification(int32 Index);
	/**
	 * Open on the Effects tab with Filter (0 All, 1 Beneficial, 2 Harmful): what a click on one of the
	 * HUD's effects indicators asks for (ADR 0046 P4-6).
	 */
	void ShowEffects(int32 Filter);
	/** Open, on the Effects tab, with Filter selected. */
	bool IsShowingEffects(int32 Filter) const;
	/**
	 * #2190: open on the Effects tab with this effect selected and in view (a click on its HUD pin); a filter
	 * that would hide it goes back to All.
	 */
	void ShowEffect(int64 RawEnchantmentId);
	/**
	 * #2190: open on the Spellbook tab with this learned spell selected and in view (a click on an inactive HUD
	 * pin); a search or filter that would hide it is cleared.
	 */
	void ShowSpell(int64 SpellId);
	/** The selected effect's and spell's ids (0: none). */
	int64 GetSelectedEffectId() const { return SelectedEffectId; }
	int64 GetSelectedSpellId() const { return SelectedSpellId; }
	/** Open on the Effects tab. */
	bool IsShowingEffectsTab() const { return bMagicOpen && ActiveTab == 1; }
	/**
	 * What dragging Row carries (ADR 0035 P1, #2191): a spell drag for a shown learned spell's row (its
	 * id, icon and name), null for anything else. Effect rows have no drag at all.
	 */
	UAcSpellDragOperation* MakeSpellDrag(const UAcUiListRow& Row);
	/** How many model changes re-listed the window (tests: a catalog-only change does not). */
	int32 GetModelApplyCountForVerification() const { return ModelApplyCount; }

	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	UFUNCTION() void HandleModelChanged();
	UFUNCTION() void HandleSearchChanged(const FText& Value);
	/** The frame's tab strip: 0 Spellbook, 1 Effects. */
	UFUNCTION() void HandleTabSelected(int32 TabIndex);
	/** The effect filter's segments: 0 All, 1 Beneficial, 2 Harmful. */
	UFUNCTION() void HandleEffectFilterSelected(int32 Filter);
	/** #9857: the Spellbook target filter's segments: 0 All, 1 Self, 2 Other, 3 Combat & Utility. */
	UFUNCTION() void HandleTargetFilterSelected(int32 Filter);
	UFUNCTION() void PreviousPage();
	UFUNCTION() void NextPage();
	UFUNCTION() void HandleCastClicked();
	UFUNCTION() void HandleForgetClicked();
	UFUNCTION() void HandleComponentApply();
	/** #7798: the Components filter's segments, and the inventory changing what the player carries. */
	UFUNCTION() void HandleComponentFilterSelected(int32 Filter);
	UFUNCTION() void HandleInventoryChanged();
	void HandleComponentSortChanged(UAcUiDropdown& Dropdown, FName Key);
	void HandleForgetConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);
	void HandleComponentSelected(UAcUiListRow& Row, const FAcUiPayload& Payload);
	/** #2190: the Effects detail's Pin button (MagicEffectPin): pin the selected effect to the HUD, or unpin it. */
	UFUNCTION() void HandlePinClicked();
	/** A spell passes the Spellbook's search and its school and level filters. */
	bool PassesSpellFilters(const FAcMagicSpellValue& Spell) const;
	/** The selected effect, or null. */
	const FAcMagicEffectValue* FindSelectedEffect() const;
	/** The Pin button's label, state and reason for the selected effect. */
	void UpdatePinButton(const FAcMagicEffectValue* Selected);
	void HandleSpellRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleEffectRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleFilterChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	void HandleStateAction(UAcUiStateBlock& Block, const FAcUiPayload& Payload);

	/** Keep Level of the component Id, or say why not by the amount field. */
	void SetComponentLevel(uint32 Id, int32 Level);

	//~ A gamepad's presses (AcMagicWidgetGamepad.cpp)
	FAcGamepadWindow::FItemPress DescribeSpellPress(const UAcUiListRow& Row);
	FAcGamepadWindow::FItemPress DescribeEffectPress(const UAcUiListRow& Row);
	FAcGamepadWindow::FItemPress DescribeComponentPress(const UAcUiListRow& Row);
	void OpenSpellMenu(int64 SpellId, const UAcUiListRow& Row);
	void HandleSpellMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload);
	void HandleComponentPromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);

	/** The Spellbook page: search, filters, header, rows (and their state block), paging, detail. */
	UWidget* BuildSpellbookPage();
	UWidget* BuildComponentsPage();
	void RefreshComponentsPage();
	/** The Effects page: filter, header, rows (and their state block), detail. */
	UWidget* BuildEffectsPage();
	/** A detail well (MagicSpellDetail, MagicEffectDetail) holding a name, a line under it and a body. */
	UBorder* BuildDetail(FName Name, TObjectPtr<UTextBlock>& OutName, TObjectPtr<UTextBlock>& OutMeta,
		TObjectPtr<UTextBlock>& OutBody);
	/** Paint the window's own text (captions, paging, details) and the detail wells from the theme. */
	void PaintTexts();

	void SetActiveTab(int32 Index);
	void SetEffectFilter(int32 Filter);
	/** Every school and level shown again, and no search: what "Clear search and filters" does. */
	void ClearSearchAndFilters();
	/** The check boxes as the school and level filters say. */
	void SyncFilterChecks();
	/** Only the schools and levels the server has get a check box. */
	void RefreshOfferedFilters();
	/** Save the school and level filters in the character's layout profile (through the domain). */
	void SaveSpellFilters() const;
	void ApplyModel();
	void RebuildSpellRows();
	void RebuildEffectRows();
	/** The pooled row for a slot, created (and added to its list) the first time it is needed. */
	UAcUiListRow* AcquireSpellRow(int32 SlotIndex);
	UAcUiListRow* AcquireEffectRow(int32 SlotIndex);
	void UpdateEffectDurations();
	void RefreshVisibleIcons();
	/** A row's spell art into its Item column (#2334). */
	void ApplyIconBinding(const FAcMagicIconBinding& Binding, int32 Column) const;
	void UpdateSpellDetail();
	void UpdateEffectDetail();

	UPROPERTY(Transient) TObjectPtr<UAcMagicDomain> Domain;
	UPROPERTY(Transient) TObjectPtr<UAcMagicModel> Model;
	/**
	 * The window's chrome: title, close control, the Spellbook and Effects tabs (ADR 0046 P2), and
	 * the status line (the learned and active counts).
	 */
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome;
	UPROPERTY(Transient) TObjectPtr<UWidgetSwitcher> TabSwitcher;
	/** The spellbook's search (MagicSearch), a Search-role kit text field. */
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> SearchBox;
	/** The search and the filter rows, hidden while the book has nothing to filter. */
	UPROPERTY(Transient) TObjectPtr<UPanelWidget> SpellControls;
	/** #9857: MagicTargetFilter (All, Self, Other, Combat & Utility), a segmented strip inside SpellControls. */
	UPROPERTY(Transient) TObjectPtr<UAcUiTabStrip> TargetFilterStrip = nullptr;
	/** MagicSchool1..5 and MagicLevel1..8, each carrying its school or level in its payload. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiCheckBox>> FilterChecks;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> SpellHeader;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> EffectHeader;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> SpellRows;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> EffectRows;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> SpellRowPool;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> EffectRowPool;
	/** What stands in for a list with nothing to show (MagicSpellState, MagicEffectState). */
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> SpellState;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> EffectState;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBox> PagingRow;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PageText;
	UPROPERTY(Transient) TObjectPtr<UBorder> SpellDetail;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SpellDetailName;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SpellDetailMeta;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SpellDetailBody;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CastButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ForgetButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> ForgetPrompt = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ComponentRows = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> ComponentLevel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ComponentApply = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> ComponentHeader = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> ComponentRowPool;
	/** #7798: MagicComponentFilter (All, In inventory, Desired), MagicComponentSort, and the list's state block. */
	UPROPERTY(Transient) TObjectPtr<UAcUiTabStrip> ComponentFilterStrip = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> ComponentSortDropdown = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> ComponentState = nullptr;
	/** The Inventory's model, bound while the window has its domain, for the carried counts. */
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> InventoryModel = nullptr;
	/** Asks a gamepad's player how many of a component to keep, in place of the edit row. */
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> ComponentPrompt = nullptr;
	/** A gamepad's menu for a spell, made when it is first asked for. */
	UPROPERTY(Transient) TObjectPtr<UAcUiContextMenu> SpellMenu = nullptr;
	uint32 SelectedComponent = 0;
	int32 ComponentFilter = 0;
	int32 ComponentSort = 0;
	UPROPERTY(Transient) TObjectPtr<UBorder> EffectDetail;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> EffectDetailName;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> EffectDetailMeta;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> EffectDetailBody;
	/** #2190: Pin to HUD / Unpin from HUD, under the selected effect's detail. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PinButton = nullptr;
	/** The captions before the filter rows (Schools, Levels). */
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> Captions;
	/** The Effects tab's filter (MagicEffectFilter): a segmented strip, All, Beneficial, Harmful. */
	UPROPERTY(Transient) TObjectPtr<UAcUiTabStrip> EffectFilterStrip;
	/** Paging (MagicPrevious, MagicNext) through the learned spells, PageSize at a time. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PreviousButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> NextButton;
	/** Each shown effect row's effect, by slot: its index in the model's effects. */
	TArray<int32> ShownEffects;
	bool bMagicOpen = false;
	/** Theme state used when the spell and effect row tooltips were last built. */
	bool bUsingHoverCardTooltips = false;
	int32 ActiveTab = 0;
	int32 EffectFilter = 0;
	EAcSpellTargetFilter TargetFilter = EAcSpellTargetFilter::All;
	int32 PageIndex = 0;
	int64 SelectedSpellId = 0;
	int64 SelectedEffectId = 0;
	FString SearchText;
	int32 ModelApplyCount = 0;
	int32 LastEffectRefreshSecond = INDEX_NONE;
	uint64 LastIconResidencyGeneration = 0u;
	TSet<int32> EnabledSchools;
	TSet<int32> EnabledLevels;
	/** The spell art each shown row draws (its first column, an Item column). */
	TArray<FAcMagicIconBinding> SpellIconBindings;
	TArray<FAcMagicIconBinding> EffectIconBindings;
	FDelegateHandle PresentationRefreshHandle;
	FDelegateHandle EffectPinsChangedHandle;
	static constexpr int32 PageSize = 200;
	static constexpr int32 MaxComponentLevel = 5000;
};
