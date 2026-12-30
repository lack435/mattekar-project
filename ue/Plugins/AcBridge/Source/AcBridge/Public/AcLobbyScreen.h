#pragma once

#include "AcCharacterFigureTurn.h"
#include "AcEscapeDismissable.h"
#include "AcLobbyStatus.h"
#include "Blueprint/UserWidget.h"
#include "Kit/AcUiKitTypes.h"
#include "AcLobbyScreen.generated.h"

class UAcLobbyDomain;
class UAcUiButton;
class UAcUiCheckBox;
class UAcUiConfirmation;
class UAcUiDropdown;
class UAcUiListRow;
class UAcUiStateBlock;
class UAcUiTabStrip;
class UAcUiTextField;
class UBorder;
class UHorizontalBox;
class UImage;
class UScrollBox;
class USizeBox;
class UTextBlock;
class UVerticalBox;
class UWidget;
class UWidgetSwitcher;
class UWrapBox;
struct FAcLobbyDirectoryEntry;

/** The lobby's pages, in tab order. */
enum class EAcLobbyPage : uint8
{
	Play,
	Browse,
	Servers,
	Accounts,
	Count,
};

/** What Play's button does over a scene (#9476): it leads a first launch to a server, an account and its password. */
enum class EAcLobbyPlayStep : uint8
{
	Play,
	FindServer,
	AddAccount,
	SetPassword,
};

/**
 * ADR 0054: the built-in server lobby, a full-screen shell like character select (UAcPreWorldScreen) on the
 * kit (ADR 0046): Play (a saved server, an account, Play), Browse servers (the community directory), My
 * servers (add, edit, remove) and Accounts (add, update the password, remove), over a status line that
 * carries the host's words. Its buttons and page tabs are shell-focusable; the arrow keys move a list's
 * selection and the shoulders or Page Up and Down change page. UAcLobbyDomain owns it and everything it shows.
 */
UCLASS()
class ACBRIDGE_API UAcLobbyScreen final : public UUserWidget, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	void SetLobbyDomain(UAcLobbyDomain* InDomain);
	virtual bool DismissForEscape() override;

	EAcLobbyPage GetPage() const { return Page; }
	void ShowPage(EAcLobbyPage InPage);
	/**
	 * Character select is up under it, over the same scene: gives up the keyboard and pointer and its domain, fades out
	 * and removes itself. False, with nothing done, where it is not laid out over a scene.
	 */
	bool LeaveOverScene();
	static EAcLobbyPlayStep FindPlayStep(int32 ServerCount, int32 AccountCount, bool bHasPassword);
	/** Tooling: select a page as a click on its tab does (through the tab strip). */
	void ClickPageTab(EAcLobbyPage InPage);
	/** The Play page's choice (tests and tooling). */
	const FString& GetPlayServerId() const { return PlayServerId; }
	FString GetPlayAccountId() const;
	/** ac_ui: Quit and a removal's Confirm need allow_destructive. */
	bool IsDestructiveControl(const UWidget& Widget) const;
	/** Tooling (ac.Lobby.Type): set one of the screen's text fields by name, as typing would; false when absent. */
	bool SetFieldTextForTooling(const FString& FieldName, const FString& Text);

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	virtual FReply NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;

private:
	friend class FAcLobbyPadShell;
	friend class FAcLobbyFolderDialogTest;
	friend class FAcLobbyScreenLayoutTest;
	friend class FAcLobbyScreenBrowseOrderTest;
	friend class FAcLobbyScreenRulesTest;
	friend struct FAcLobbySceneTestAccess;
	friend class FAcShellPadLobbyTest;
	friend class FAcUiKitSkinRemainingScrollBoxesTest;

	/** Gamepad play (#9506): the pad's layer asks this shell through PadShell, and its keys come here before the keyboard's. */
	void StartPad();
	void StopPad();
	/** The page's selected row; without rows the tab when the pad came along the tabs, else what FocusPage gives. */
	void FocusPadPage(bool bAlongTabs = false);
	void TickPad(float DeltaSeconds);
	bool HandlePadKey(const FKeyEvent& KeyEvent);
	TSharedPtr<class IAcGamepadShell> PadShell;

	void BuildLayout();
	UVerticalBox* BuildFrame();
	/** #7714: the Codex block (the emblem, the wordmark, the tagline) in its own column, as character select's. */
	void BuildBrand(UHorizontalBox& Columns);
	/** The backdrop map's tint, the kicker's tracking and the scroll bars, again after every presentation change. */
	void PaintCodexSurfaces();
	/** Fit or restore every lobby scroll bar's skin painter (returns true when skinning changed). */
	bool ApplyScrollBarTheme();
	/** A lobby rule (the title's, Play's footer, the page footer): the theme's accent band, or a skin's hairline. */
	UBorder* MakeLobbyRule(FName Name);
	/**
	 * #8689: under a skin with the hairline piece (ACUI) each lobby rule is that piece at its own height, with no
	 * room around it; the other themes keep the 1-unit accent band and its border's room.
	 */
	void ApplyRuleTheme();
	/** Step BrowseHeader in by BrowseList's scroll bar room so its columns stand over the rows'. */
	void AlignBrowseHeader();
	/** The dimmed map of Dereth behind the frame, when the pre-world art is installed. */
	void ApplyBackdropArt();
	/** The community list's columns, shared by its rows and the header over them. */
	static TArray<FAcUiListColumn> BrowseColumns();
	void BuildPlayPage();
	void BuildBrowsePage();
	void BuildServersPage();
	void BuildAccountsPage();
	void BuildFooter(UVerticalBox& Root);
	/** With ac.CharacterScreens on: moves the controls onto Stage, over the last character's place (#9476). */
	void DressForScene();
	void DressPlayForScene();
	/** The scene, while the character last played stands in it for the player to turn; null else. */
	class UAcCharacterSceneDomain* FindSceneToTurn() const;
	/** The scene is open there, with no panel over it: a drag from it turns the figure. */
	bool MayTurnFigureFrom(const FVector2D& ScreenPosition) const;
	/** Ends a drag under way and lets the pointer go: the page or the scene it began on is no longer there. */
	void StopTurningFigure();
	void TickScene(const FVector2D& ViewSize, float DeltaSeconds);
	/** Shows the stage's part for the page: at once, as a control not shown takes no focus. */
	void ShowStagePage();
	/** The pages' inner panels, flat on Stage's one panel; again after a presentation change. */
	void PaintStagePanels();
	/** Structured status block on Stage (#9910): compact centered <= 2 lines, left-aligned scrolling panel past that. */
	void PresentStageStatus();
	void PaintStageStatusSurface();
	/** Play's parts as Stage says them, over what RefreshPlay set. */
	void PresentStagePlay(bool bLoginShown);
	void PresentStageServer();
	EAcLobbyPlayStep GetPlayStep() const;
	/** Goes where the button's step leads; false when that is to play. */
	bool TakePlayStep();
	/** Back to Play once a first launch's step, Before, is done. */
	void FinishPlayStep(EAcLobbyPlayStep Before);

	/** #10296: the dialog over everything while a login waits for its server's folder (AcLobbyScreenFolderWait.cpp). */
	void BuildFolderWait();
	void PaintFolderWait();
	void PresentFolderWait(float ViewWidth);
	/** The keyboard on the dialog's button; false when it is not up. */
	bool FocusFolderWait(EFocusCause Cause = EFocusCause::SetDirectly);
	bool HandleFolderWaitKey(const FKeyEvent& KeyEvent);
	/** What Setup still has to do for a server, after its emulator in the list. */
	void PresentFolderNote(UAcUiListRow& Row, const struct FAcLobbyServer& Server) const;
	UFUNCTION()
	void HandleFolderWaitClose();
	UFUNCTION()
	void HandleFolderWaitRetry();

	void Refresh();
	void RefreshPlay();
	void RefreshBrowse();
	void RefreshServers();
	void RefreshAccounts();
	/** #8201: Check for updates (or Restart) and the skipped-update line. */
	void RefreshUpdates();
	void RefreshStatus();
	void RefreshServerStatuses();
	/** Fill the server form from a saved server (an empty id: a new one). */
	void LoadServerForm(const FString& ServerId);
	void LoadAccountForm(const FString& AccountId);
	/** Navigation, from a key: the control marks the focus, where after a click or on opening it may not. */
	void FocusControl(UWidget* Widget, EFocusCause Cause = EFocusCause::SetDirectly);
	void FocusPage(EFocusCause Cause = EFocusCause::SetDirectly);
	/** Move the shown list's selection by Direction rows; false when the page has no list or it is empty. */
	bool MoveSelection(int32 Direction);
	bool IsTextFieldFocused() const;

	UFUNCTION()
	void HandleTabSelected(int32 TabIndex);
	void HandleDomainChanged();
	void HandlePlayRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandlePlayRowDoubleClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleAccountChosen(UAcUiDropdown& Dropdown, FName Key);
	void HandleDecalChanged(UAcUiCheckBox& CheckBox, bool bIsChecked, const FAcUiPayload& Payload);
	void HandleRynthCoreChanged(UAcUiCheckBox& CheckBox, bool bIsChecked, const FAcUiPayload& Payload);
	void HandleBrowseRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleServersRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleAccountsRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	void HandleStateAction(UAcUiStateBlock& Block, const FAcUiPayload& Payload);
	void HandleRemoveServerConfirmed(UAcUiConfirmation& Confirmation, const FAcUiPayload& Payload);
	void HandleRemoveAccountConfirmed(UAcUiConfirmation& Confirmation, const FAcUiPayload& Payload);
	UFUNCTION()
	void HandlePlay();
	UFUNCTION()
	void HandlePlayWebsite();
	UFUNCTION()
	void HandlePlayDiscord();
	UFUNCTION()
	void HandleBrowseRefresh();
	UFUNCTION()
	void HandleBrowseAdd();
	UFUNCTION()
	void HandleBrowseWebsite();
	UFUNCTION()
	void HandleBrowseDiscord();
	UFUNCTION()
	void HandleBrowseSearchChanged(const FText& Text);
	/**
	 * The community list as Browse shows it (#7714): the indices into Directory of the entries whose name, type,
	 * software or status contains Query (any case; every entry for an empty one), by name A to Z.
	 */
	static TArray<int32> BrowseOrder(const TArray<FAcLobbyDirectoryEntry>& Directory, const FString& Query);
	UFUNCTION()
	void HandleNewServer();
	UFUNCTION()
	void HandleSaveServer();
	UFUNCTION()
	void HandleRemoveServer();
	UFUNCTION()
	void HandleNewAccount();
	UFUNCTION()
	void HandleSaveAccount();
	UFUNCTION()
	void HandleRemoveAccount();
	UFUNCTION()
	void HandleSettings();
	UFUNCTION()
	void HandlePrepareDatFolder();
	UFUNCTION()
	void HandleStatusAction();
	UFUNCTION()
	void HandleToggleServerSaid();
	UFUNCTION()
	void HandleCheckForUpdates();
	UFUNCTION()
	void HandleQuit();

	/** Keep the Play page's account stack scrolling and stack narrow server rows when tight (UI/Text 1.5). */
	void UpdateResponsivePlayLayout();
	/** The pooled row Index of a list, made on first use (named <Prefix><Index>). */
	UAcUiListRow* FindOrAddRow(UScrollBox& List, TArray<TObjectPtr<UAcUiListRow>>& Pool, const TCHAR* Prefix,
		int32 Index, const TArray<FAcUiListColumn>& Columns);
	static void TrimRows(TArray<TObjectPtr<UAcUiListRow>>& Pool, int32 Used);

	UPROPERTY(Transient) TObjectPtr<UAcLobbyDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UImage> BackdropArt = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BrandKicker = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTabStrip> Tabs = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidgetSwitcher> Pages = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StatusText = nullptr;
	/** #8020: beside a status that names an unprepared DAT folder, hands it to the installed Setup. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PrepareDatFolderButton = nullptr;
	/** #8201: Check for updates in an installed release; Restart once a check has installed one. */
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CheckForUpdatesButton = nullptr;
	/** "Skipping update <version>" while the player has chosen to skip a newer release. */
	UPROPERTY(Transient) TObjectPtr<UTextBlock> SkippedUpdateText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SettingsButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> QuitButton = nullptr;

	// Play
	UPROPERTY(Transient) TObjectPtr<UScrollBox> PlayList = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> PlayRows;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> PlayEmpty = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> PlayDetailBody = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> PlayDetailScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> PlayDetail = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> PlayFooterRule = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> PlayOptionsFrame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> PlayOptionsScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> PlayOptionsBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> PlaySizeBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PlayName = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PlayEndpoint = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PlayDescription = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PlayWebsiteButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PlayDiscordButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> PlayAccount = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PlayAccountNote = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> PlayDecal = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PlayDecalNote = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> PlayRynthCore = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PlayButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PlayReason = nullptr;

	// Browse
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BrowseStatus = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiListRow> BrowseHeader = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> BrowseRefreshButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> BrowseSearch = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> BrowseList = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> BrowseRows;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> BrowseEmpty = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> BrowseDetail = nullptr;
	/** The details panel's footer (Add, Website, Discord): shown with the details, for a selected entry only. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> BrowseFooter = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BrowseName = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BrowseEndpoint = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> BrowseDescription = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> BrowseAddButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> BrowseWebsiteButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> BrowseDiscordButton = nullptr;

	// My servers
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ServersList = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> ServersFormScroll = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> ServersRows;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> ServersEmpty = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ServerFormTitle = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> ServerNameField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> ServerHostField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> ServerPortField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> ServerEmulator = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> ServerDataFolderRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> ServerDataFolder = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ServerDataFolderCurrent = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> ServerDescriptionField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ServerFormNote = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ServerSaveButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ServerRemoveButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> ServerRemovePrompt = nullptr;

	// Accounts
	UPROPERTY(Transient) TObjectPtr<UScrollBox> AccountsList = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> AccountsRows;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> AccountsEmpty = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> AccountFormTitle = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> AccountAliasField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> AccountNameField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> AccountPasswordField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> AccountFormNote = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> AccountSaveButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> AccountRemoveButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> AccountRemovePrompt = nullptr;

	EAcLobbyPage Page = EAcLobbyPage::Play;
	FString PlayServerId;
	/** The selected entry's index into the community list (not its row). */
	int32 BrowseIndex = INDEX_NONE;
	/** BrowseOrder as last shown: row N shows Directory[BrowseView[N]]. */
	TArray<int32> BrowseView;
	/** The server the form edits; empty for a new one. */
	FString EditServerId;
	FString EditAccountId;
	UPROPERTY(Transient) TArray<TObjectPtr<UScrollBox>> LobbyScrolls;
	UPROPERTY(Transient) TArray<TObjectPtr<UBorder>> LobbyRules;
	UPROPERTY(Transient) TObjectPtr<UWidget> FolderWaitLayer = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> FolderWaitPanel = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> FolderWaitWidth = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FolderWaitTitle = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FolderWaitText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> FolderWaitProgress = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UProgressBar> FolderWaitBar = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FolderWaitStep = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FolderWaitPercent = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> FolderWaitClose = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> FolderWaitRetryBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> FolderWaitRetry = nullptr;
	/** What the dialog shows; null while it is not up. */
	TSharedPtr<struct FAcFolderWait> FolderWaitShown;
	FString ShownStatus;
	bool bFocusPending = true;
	bool bScrollBarsSkinned = false;
	bool bStackPlayRows = false;
	/** The scene layout's; null with the switch off. */
	UPROPERTY(Transient) TObjectPtr<class UAcLobbyStage> Stage = nullptr;
	/** Structured status widgets built only on Stage (ac.CharacterScreens 1, #9910). */
	UPROPERTY(Transient) TObjectPtr<UBorder> StageStatusPanel = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> StageStatusScrollFrame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> StageStatusScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StageStatusDetail = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> StageStatusServerText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWrapBox> StageStatusActions = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> StatusActionButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ServerSaidToggleButton = nullptr;
	FAcLobbyStatusMessage ShownStageStatus;
	EAcUiTone ShownStageStatusTone = EAcUiTone::Muted;
	bool bStageStatusPanelStyle = false;
	bool bServerSaidExpanded = false;
	bool bForceShowDataFolder = false;
	float LastStageStatusWidth = -1.0f;
	float LastStageStatusTextScale = -1.0f;
	float LastStageStatusMaxHeight = -1.0f;
	/** How much of the plain dark stage still covers the scene, 1 all of it. */
	float Ground = 1.0f;
	/** How far a place has come up behind the title, 1 all of it. */
	float PlaceShare = 0.0f;
	float LookWait = 0.0f;
	/** How long the last session has been closing: a moment's close is not worth a line that comes and goes. */
	float EndingSeconds = 0.0f;
	bool bPlayWasReady = false;
	bool bLeavingOverScene = false;
	FAcCharacterFigureTurn FigureTurn;
	bool bStackServersRows = false;
	float AppliedPlayOptionsMaxHeight = -1.0f;
};
