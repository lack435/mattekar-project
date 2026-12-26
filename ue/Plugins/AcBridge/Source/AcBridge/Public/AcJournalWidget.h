#pragma once

#include "CoreMinimal.h"
#include "AcHudPanel.h"
#include "Kit/AcUiKitTypes.h"
#include "AcJournalWidget.generated.h"

class UAcJournalDomain;
class UAcJournalModel;
class UAcUiButton;
class UAcUiConfirmation;
class UAcUiListRow;
class UAcUiPage;
class UAcUiStateBlock;
class UAcUiStepper;
class UAcUiTextArea;
class UAcUiTextField;
class UAcUiWindowFrame;
class UPanelWidget;
class UScrollBox;
class UTextBlock;
class UWidgetSwitcher;

/**
 * ADR 0037 Journal window, on the ADR 0046 P3 kit. Three tabs in the frame: Contracts (the
 * contracts in columns, the selected one's detail on a vellum page, and Abandon, which asks first),
 * Journal (the current page on a vellum page: kit text fields, a text area for the notes, and a
 * stepper for each part of the timer, with a state block when the pages are read-only; paging and
 * New page under it) and Pages (a search, the pages in columns, a state block when the search
 * matches none, and Delete, which asks first for a page with writing on it). The page's edits are
 * saved when the
 * player leaves the Journal tab or acts on the page (a new page, paging, the timer, a location),
 * and when the window closes. Rows are pooled by slot (JournalContractRow<n>, JournalPageRow<n>)
 * and rebound when the model or the search changes. The frame's status line carries the contract
 * count or the page store's state. Its size comes from the panel registry, and it resizes by the
 * frame's grip. It has nothing else to dismiss: Escape answers a pending question no
 * (UAcUiConfirmation), and otherwise closes it through its Close hook.
 */
UCLASS()
class ACBRIDGE_API UAcJournalWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	/** Sets the panel id, which UAcUiWindowManager::Present reads before construction. */
	UAcJournalWidget(const FObjectInitializer& ObjectInitializer);
	void SetJournalDomain(UAcJournalDomain* InDomain);
	void SetJournalOpen(bool bOpen);
	bool IsJournalOpen() const { return bJournalOpen; }
	/** The page-list search (ui.window_search); focusing it switches to the Pages tab. */
	virtual bool HasSearchField() const override;
	virtual bool FocusSearchField() override;
	virtual void DescribeForGamepad(FAcGamepadWindow& Out) override;
	/** Select a contract (or a page) by its id, as a click on its row does. */
	void ActivateContract(int64 ContractId);
	void ActivatePage(int32 PageNumber);
	/** Save the Journal tab's edits to the current page; false when they could not be saved. */
	bool CommitJournalEdits();
	/** The tab shown: 0 Contracts, 1 Journal, 2 Pages. */
	int32 GetActiveTab() const { return ActiveTab; }
	void SetActiveTabForVerification(int32 Index);

	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	UFUNCTION() void HandleModelChanged();
	/** The frame's tab strip: 0 Contracts, 1 Journal, 2 Pages. */
	UFUNCTION() void HandleTabSelected(int32 TabIndex);
	UFUNCTION() void HandleNewPage();
	UFUNCTION() void HandleRecordLocation();
	UFUNCTION() void HandleTimer();
	UFUNCTION() void HandleFirstPage();
	UFUNCTION() void HandlePreviousPage();
	UFUNCTION() void HandleNextPage();
	UFUNCTION() void HandleLastPage();
	UFUNCTION() void HandleDeletePage();
	UFUNCTION() void HandleResetSearch();
	UFUNCTION() void HandleSearchChanged(const FText& Value);
	UFUNCTION() void HandleAbandonContract();
	void HandleContractRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandlePageRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	/** The no-match state block's action: clear the search. */
	void HandlePageStateAction(UAcUiStateBlock& Block, const FAcUiPayload& Payload);
	/** Abandon's or Delete's question was answered yes. */
	void HandlePromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);

	/** The Contracts page: header, rows (and their state block), the contract sheet, Abandon. */
	UWidget* BuildContractsPage();
	/** The selected contract on vellum: its name, facts and text, or a state block with none selected. */
	UWidget* BuildContractSheet();
	/** The Journal page: the current page's label, title, notes, location, timer and paging. */
	UWidget* BuildJournalPage();
	/** The Pages page: search, header, rows, Delete. */
	UWidget* BuildPagesPage();

	void SetActiveTab(int32 Index);
	/** Shows the tabs of what the server supports, and leaves one it does not (AcServerFeatures). */
	void RefreshOfferedTabs();
	void ApplyModel();
	/** The frame's status line: the contract count on Contracts, the page store's state elsewhere. */
	void ApplyStatus();
	/** Paint what the kit controls do not paint themselves (the lists' scroll bars) from the theme. */
	void ApplyTheme();
	void RebuildContractRows();
	UAcUiListRow* AcquireContractRow(int32 SlotIndex);
	void UpdateContractDetail();
	void UpdateAbandonButton();
	void ApplyJournalPage();
	/** The current page's location line (again on a theme reload, which sets the coordinates' decimals). */
	void ApplyPageLocation();
	void RebuildPageList();
	UAcUiListRow* AcquirePageRow(int32 SlotIndex);
	void UpdatePageTimers();
	/** Answer a pending Abandon or Delete question no (the selection, tab or data changed under it). */
	void DismissAbandonPrompt();
	void DismissDeletePrompt();

	UPROPERTY(Transient) TObjectPtr<UAcJournalDomain> Domain;
	UPROPERTY(Transient) TObjectPtr<UAcJournalModel> Model;
	/** The window's chrome: title, close control, the three tabs, and the status line. */
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome;
	UPROPERTY(Transient) TObjectPtr<UWidgetSwitcher> TabSwitcher;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ContractRows;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> ContractRowPool;
	/** What stands in for the contract list with nothing to show (JournalContractState). */
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> ContractState;
	/**
	 * The selected contract on vellum (JournalContractSheet): its name, facts and text in a scroll
	 * box (JournalContractDetail), or a state block while none is selected (JournalContractNone).
	 */
	UPROPERTY(Transient) TObjectPtr<UAcUiPage> ContractSheet;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ContractDetail;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> ContractNone;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ContractName;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ContractStatusValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ContractContactValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ContractContactLocationValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ContractQuestLocationValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ContractTimerValue;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ContractText;
	/** Abandon (JournalAbandon) inside its question (JournalAbandonPrompt). */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> AbandonButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> AbandonPrompt;
	/** The current page on vellum (JournalPageSheet), and what it says while the pages are read-only. */
	UPROPERTY(Transient) TObjectPtr<UAcUiPage> PageSheet;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> PageReadOnly;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> NewPageButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> RecordButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> LabelEdit;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> TitleEdit;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextArea> NotesEdit;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> LocationText;
	/** The timer's length (JournalTimerDays, JournalTimerHours, JournalTimerMinutes), shown while it is stopped. */
	UPROPERTY(Transient) TObjectPtr<UAcUiStepper> DaysStepper;
	UPROPERTY(Transient) TObjectPtr<UAcUiStepper> HoursStepper;
	UPROPERTY(Transient) TObjectPtr<UAcUiStepper> MinutesStepper;
	UPROPERTY(Transient) TObjectPtr<UPanelWidget> TimerFields;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TimerText;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> TimerButton;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PageNumberText;
	/** The paging arrows (JournalFirstPage and the rest), each off where it would page past an end. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> FirstPageButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PreviousPageButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> NextPageButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> LastPageButton;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> PageRows;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> PageRowPool;
	/** What stands in for the page list when the search matches no page (JournalPageState). */
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> PageState;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> SearchEdit;
	/** Delete (JournalDeletePage) inside its question (JournalDeletePrompt). */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> DeleteButton;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> DeletePrompt;
	bool bJournalOpen = false;
	bool bApplyingPage = false;
	int32 ActiveTab = 0;
	int32 PagesOpenedByGamepad = 0;
	int64 SelectedContractId = 0;
	/** The contract generation Abandon's question was asked under; a new one dismisses it. */
	int64 AbandonPromptGeneration = 0;
	int32 SelectedPageNumber = 1;
	/** How many page rows show now (the timers of the rest are not refreshed). */
	int32 ShownPageRows = 0;
	int64 LastAppliedPageRevision = -1;
	int64 LastPageOwnerObjectId = 0;
	int32 LastTimerRefreshSecond = INDEX_NONE;
	FDelegateHandle PresentationRefreshHandle;
};
