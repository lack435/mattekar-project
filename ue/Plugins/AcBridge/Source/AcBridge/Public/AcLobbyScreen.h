#pragma once

#include "AcEscapeDismissable.h"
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
class UTextBlock;
class UVerticalBox;
class UWidget;
class UWidgetSwitcher;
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
	virtual FReply NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;

private:
	friend class FAcLobbyScreenLayoutTest;
	friend class FAcLobbyScreenBrowseOrderTest;

	void BuildLayout();
	UVerticalBox* BuildFrame();
	/** #7714: the Codex block (the emblem, the wordmark, the tagline) in its own column, as character select's. */
	void BuildBrand(UHorizontalBox& Columns);
	/** The backdrop map's tint and the kicker's tracking, again after every presentation change. */
	void PaintCodexSurfaces();
	/** The dimmed map of Dereth behind the frame, when the pre-world art is installed. */
	void ApplyBackdropArt();
	/** The community list's columns, shared by its rows and the header over them. */
	static TArray<FAcUiListColumn> BrowseColumns();
	void BuildPlayPage();
	void BuildBrowsePage();
	void BuildServersPage();
	void BuildAccountsPage();
	void BuildFooter(UVerticalBox& Root);

	void Refresh();
	void RefreshPlay();
	void RefreshBrowse();
	void RefreshServers();
	void RefreshAccounts();
	void RefreshStatus();
	void RefreshServerStatuses();
	/** Fill the server form from a saved server (an empty id: a new one). */
	void LoadServerForm(const FString& ServerId);
	void LoadAccountForm(const FString& AccountId);
	void FocusControl(UWidget* Widget);
	void FocusPage();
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
	void HandleQuit();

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
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SettingsButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> QuitButton = nullptr;

	// Play
	UPROPERTY(Transient) TObjectPtr<UScrollBox> PlayList = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> PlayRows;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> PlayEmpty = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> PlayDetail = nullptr;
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
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiListRow>> ServersRows;
	UPROPERTY(Transient) TObjectPtr<UAcUiStateBlock> ServersEmpty = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ServerFormTitle = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> ServerNameField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> ServerHostField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> ServerPortField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> ServerEmulator = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> ServerDataFolderRow = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiDropdown> ServerDataFolder = nullptr;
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
	FString ShownStatus;
	bool bFocusPending = true;
};
