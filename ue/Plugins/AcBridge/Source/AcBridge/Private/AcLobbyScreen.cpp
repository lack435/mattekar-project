// The lobby screen's refresh, input and handlers (ADR 0054). Its widget tree is built in AcLobbyScreenLayout.cpp.

#include "AcLobbyScreen.h"

#include "AcAudioDomain.h"
#include "AcHudPanel.h"
#include "AcLobbyDomain.h"
#include "AcNativeDatDirectory.h"
#include "AcTextStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Components/VerticalBox.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/WidgetSwitcher.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProcess.h"
#include "InputCoreTypes.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "MattekarSettingsSubsystem.h"

static FAcUiListColumn AcLobbyColumn(float FixedWidth, float FillWeight = 1.0f,
	EHorizontalAlignment Align = HAlign_Left, EAcUiCellKind Kind = EAcUiCellKind::Text)
{
	FAcUiListColumn Column;
	Column.FixedWidth = FixedWidth;
	Column.FillWeight = FillWeight;
	Column.Align = Align;
	Column.Kind = Kind;
	return Column;
}

static FText AcLobbyEndpoint(const FString& Host, int32 Port, EAcLobbyEmulator Emulator)
{
	return FText::Format(NSLOCTEXT("MattekarLobby", "Endpoint", "{0}:{1}  -  {2}"), FText::FromString(Host),
		FText::AsNumber(Port, &FNumberFormattingOptions::DefaultNoGrouping()),
		FText::FromString(AcLobbyStore::EmulatorKey(Emulator)));
}

static FText AcLobbyAccountLabel(const FAcLobbyAccount& Account)
{
	return Account.Alias.IsEmpty() ? FText::FromString(Account.UserName)
		: FText::Format(NSLOCTEXT("MattekarLobby", "AccountWithAlias", "{0} ({1})"),
			FText::FromString(Account.Alias), FText::FromString(Account.UserName));
}

static AcTextStyle::EAcPaletteRole AcLobbyToneRole(EAcUiTone Tone)
{
	switch (Tone)
	{
	case EAcUiTone::Muted:
		return AcTextStyle::EAcPaletteRole::TextMuted;
	case EAcUiTone::Positive:
		return AcTextStyle::EAcPaletteRole::Positive;
	case EAcUiTone::Warning:
		return AcTextStyle::EAcPaletteRole::Warning;
	case EAcUiTone::Negative:
		return AcTextStyle::EAcPaletteRole::Negative;
	case EAcUiTone::Accent:
		return AcTextStyle::EAcPaletteRole::Accent;
	default:
		return AcTextStyle::EAcPaletteRole::Text;
	}
}

static void AcLobbySetNote(UTextBlock* Block, const FText& Text, EAcUiTone Tone)
{
	if (!Block)
	{
		return;
	}
	Block->SetText(Text);
	AcTextStyle::RegisterTextColor(Block, AcLobbyToneRole(Tone));
	Block->SetVisibility(Text.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

static void AcLobbyShow(UWidget* Widget, bool bShown)
{
	if (Widget)
	{
		Widget->SetVisibility(bShown ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
}

void UAcLobbyScreen::SetLobbyDomain(UAcLobbyDomain* InDomain)
{
	if (Domain)
	{
		Domain->OnChanged().RemoveAll(this);
	}
	Domain = InDomain;
	if (Domain)
	{
		Domain->OnChanged().AddUObject(this, &UAcLobbyScreen::HandleDomainChanged);
		LoadServerForm(FString());
		LoadAccountForm(FString());
	}
	Refresh();
}

void UAcLobbyScreen::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	SetIsFocusable(true);
	BuildLayout();
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* Settings = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			Settings->RegisterEscapeDismissable(this);
		}
	}
}

void UAcLobbyScreen::NativeConstruct()
{
	Super::NativeConstruct();
	// Native UI over the whole viewport: world input leaves its presses alone (as the pre-world's).
	UAcHudPanel::RegisterHudPointerBlocker(this);
	if (UAcAudioDomain* Audio = UAcAudioDomain::FindInterfaceAudio(*this))
	{
		Audio->BindInterfaceControls(this);
	}
	bFocusPending = true;
}

void UAcLobbyScreen::NativeDestruct()
{
	UAcHudPanel::UnregisterHudPointerBlocker(this);
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* Settings = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			Settings->UnregisterEscapeDismissable(this);
		}
	}
	if (Domain)
	{
		Domain->OnChanged().RemoveAll(this);
	}
	Super::NativeDestruct();
}

void UAcLobbyScreen::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (bFocusPending)
	{
		bFocusPending = false;
		FocusPage();
	}
	RefreshStatus();
}

void UAcLobbyScreen::HandleDomainChanged()
{
	Refresh();
}

void UAcLobbyScreen::Refresh()
{
	if (!Domain || !Pages)
	{
		return;
	}
	RefreshPlay();
	RefreshBrowse();
	RefreshServers();
	RefreshAccounts();
	RefreshStatus();
}

UAcUiListRow* UAcLobbyScreen::FindOrAddRow(UScrollBox& List, TArray<TObjectPtr<UAcUiListRow>>& Pool,
	const TCHAR* Prefix, int32 Index, const TArray<FAcUiListColumn>& Columns)
{
	while (Pool.Num() <= Index)
	{
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("%s%d"), Prefix, Pool.Num())));
		Row->SetColumns(Columns);
		if (UScrollBoxSlot* RowSlot = Cast<UScrollBoxSlot>(List.AddChild(Row)))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 2.0f));
		}
		Pool.Add(Row);
	}
	UAcUiListRow* Row = Pool[Index];
	Row->SetVisibility(ESlateVisibility::Visible);
	return Row;
}

void UAcLobbyScreen::TrimRows(TArray<TObjectPtr<UAcUiListRow>>& Pool, int32 Used)
{
	for (int32 Index = Used; Index < Pool.Num(); ++Index)
	{
		Pool[Index]->SetVisibility(ESlateVisibility::Collapsed);
	}
}

void UAcLobbyScreen::RefreshPlay()
{
	const FAcLobbyState& State = Domain->GetState();
	if (!State.FindServer(PlayServerId))
	{
		PlayServerId = State.FindServer(State.LastServerId) ? State.LastServerId
			: (State.Servers.Num() > 0 ? State.Servers[0].Id : FString());
	}
	const TArray<FAcUiListColumn> Columns = {AcLobbyColumn(0.0f), AcLobbyColumn(64.0f, 1.0f, HAlign_Right)};
	for (int32 Index = 0; Index < State.Servers.Num(); ++Index)
	{
		const FAcLobbyServer& Server = State.Servers[Index];
		UAcUiListRow* Row = FindOrAddRow(*PlayList, PlayRows, TEXT("LobbyPlayServerRow"), Index, Columns);
		if (!Row->OnPayloadClicked().IsBoundToObject(this))
		{
			Row->OnPayloadClicked().AddUObject(this, &UAcLobbyScreen::HandlePlayRowClicked);
			Row->OnPayloadDoubleClicked().AddUObject(this, &UAcLobbyScreen::HandlePlayRowDoubleClicked);
		}
		Row->SetCells({FText::FromString(Server.Name), FText::FromString(AcLobbyStore::EmulatorKey(Server.Emulator))});
		Row->SetCellTone(1, EAcUiTone::Muted);
		FAcUiPayload Payload;
		Payload.Text = Server.Id;
		Payload.Aux = Index;
		Row->SetPayload(Payload);
		Row->SetSelected(Server.Id == PlayServerId);
	}
	TrimRows(PlayRows, State.Servers.Num());
	AcLobbyShow(PlayEmpty, State.Servers.IsEmpty());

	const FAcLobbyServer* Server = State.FindServer(PlayServerId);
	PlayName->SetText(Server ? FText::FromString(Server->Name)
		: NSLOCTEXT("MattekarLobby", "PlayNoServerTitle", "No server chosen"));
	PlayEndpoint->SetText(Server ? AcLobbyEndpoint(Server->Host, Server->Port, Server->Emulator) : FText::GetEmpty());
	PlayDescription->SetText(Server ? FText::FromString(Server->Description) : FText::GetEmpty());
	AcLobbyShow(PlayDescription, Server && !Server->Description.IsEmpty());
	AcLobbyShow(PlayWebsiteButton, Server && !Server->WebsiteUrl.IsEmpty());
	AcLobbyShow(PlayDiscordButton, Server && !Server->DiscordUrl.IsEmpty());

	TArray<FAcUiDropdownOption> Options;
	for (const FAcLobbyAccount& Account : State.Accounts)
	{
		Options.Add({FName(*Account.Id), AcLobbyAccountLabel(Account)});
	}
	FString AccountId = GetPlayAccountId();
	if (!State.FindAccount(AccountId))
	{
		AccountId = State.FindAccount(State.LastAccountId) ? State.LastAccountId
			: (State.Accounts.Num() > 0 ? State.Accounts[0].Id : FString());
	}
	PlayAccount->SetOptions(Options);
	PlayAccount->SetSelectedKey(AccountId.IsEmpty() ? NAME_None : FName(*AccountId));
	PlayAccount->SetIsEnabled(Options.Num() > 0);
	FText AccountNote;
	if (State.Accounts.IsEmpty())
	{
		AccountNote = NSLOCTEXT("MattekarLobby", "PlayNoAccounts", "No saved accounts yet. Add one on the Accounts page.");
	}
	else if (!Domain->HasSavedPassword(AccountId))
	{
		AccountNote = NSLOCTEXT("MattekarLobby", "PlayAccountNoPassword", "This account has no saved password.");
	}
	AcLobbySetNote(PlayAccountNote, AccountNote, EAcUiTone::Warning);

	// Off, unticked, with the reason, where Decal is not installed: a login then never asks for it.
	const bool bDecalInstalled = Domain->IsDecalInstalled();
	PlayDecal->SetIsChecked(bDecalInstalled && Domain->IsLoadDecalChosen());
	PlayDecal->SetIsEnabled(bDecalInstalled);
	const FText DecalNote = bDecalInstalled ? FText::GetEmpty()
		: Domain->IsDecalHostMissing()
			? NSLOCTEXT("MattekarLobby", "NativeDecalHostMissing", "This Mattekar install has no Decal plugin host. Reinstall Mattekar to load Decal plugins.")
			: NSLOCTEXT("MattekarLobby", "PlayDecalNotInstalled", "Decal isn't installed on this computer. Install Decal to load its plugins.");
	AcLobbySetNote(PlayDecalNote, DecalNote, EAcUiTone::Muted);
	AcLobbyShow(PlayRynthCore, UAcLobbyDomain::IsLoadRynthCoreOffered() && Domain->IsNativeBackend());
	PlayRynthCore->SetIsChecked(State.bLoadRynthCore);

	FText Reason;
	const bool bCanPlay = Domain->CanPlay(PlayServerId, AccountId, Reason);
	// During a login the button cancels it (the host closes the client it started).
	const bool bCanLogoff = Domain->GetPhase() == EAcLobbyPhase::NativeInWorld;
	const bool bCanCancel = Domain->GetPhase() == EAcLobbyPhase::LoggingIn || bCanLogoff;
	const bool bLoginShown = bCanCancel || (Domain->IsPreview() && Domain->IsBusy());
	PlayButton->SetIsEnabled(bCanPlay || bCanCancel);
	PlayButton->SetRole(bLoginShown ? EAcUiButtonRole::Secondary : EAcUiButtonRole::Primary);
	PlayButton->SetLabel(bCanLogoff ? NSLOCTEXT("MattekarLobby", "NativeLogoff", "Log off")
		: (bLoginShown ? NSLOCTEXT("MattekarLobby", "CancelLogin", "Cancel")
			: NSLOCTEXT("MattekarLobby", "Play", "Play")));
	AcLobbySetNote(PlayReason, bCanPlay || bLoginShown ? FText::GetEmpty() : Reason, EAcUiTone::Muted);
}

void UAcLobbyScreen::HandleDecalChanged(UAcUiCheckBox& CheckBox, bool bIsChecked, const FAcUiPayload& Payload)
{
	// A failed save keeps the choice on disk; the domain says why and its refresh puts the box back.
	if (Domain)
	{
		Domain->SetLoadDecal(bIsChecked);
	}
}

void UAcLobbyScreen::HandleRynthCoreChanged(UAcUiCheckBox& CheckBox, bool bIsChecked, const FAcUiPayload& Payload)
{
	if (Domain)
	{
		Domain->SetLoadRynthCore(bIsChecked);
	}
}

void UAcLobbyScreen::RefreshBrowse()
{
	const TArray<FAcLobbyDirectoryEntry>& Directory = Domain->GetDirectory();
	const FAcLobbyState& State = Domain->GetState();
	if (!Directory.IsValidIndex(BrowseIndex))
	{
		BrowseIndex = Directory.Num() > 0 ? 0 : INDEX_NONE;
	}
	const TArray<FAcUiListColumn> Columns = {AcLobbyColumn(0.0f), AcLobbyColumn(64.0f), AcLobbyColumn(64.0f),
		AcLobbyColumn(104.0f)};
	for (int32 Index = 0; Index < Directory.Num(); ++Index)
	{
		const FAcLobbyDirectoryEntry& Entry = Directory[Index];
		UAcUiListRow* Row = FindOrAddRow(*BrowseList, BrowseRows, TEXT("LobbyBrowseRow"), Index, Columns);
		if (!Row->OnPayloadClicked().IsBoundToObject(this))
		{
			Row->OnPayloadClicked().AddUObject(this, &UAcLobbyScreen::HandleBrowseRowClicked);
		}
		Row->SetCells({FText::FromString(Entry.Name), FText::FromString(Entry.Type),
			FText::FromString(AcLobbyStore::EmulatorKey(Entry.Emulator)), FText::FromString(Entry.Status)});
		Row->SetCellTone(1, EAcUiTone::Muted);
		Row->SetCellTone(2, EAcUiTone::Muted);
		Row->SetCellTone(3, EAcUiTone::Muted);
		FAcUiPayload Payload;
		Payload.Aux = Index;
		Row->SetPayload(Payload);
		Row->SetSelected(Index == BrowseIndex);
	}
	TrimRows(BrowseRows, Directory.Num());
	BrowseStatus->SetText(Domain->GetDirectoryStatus());
	BrowseRefreshButton->SetIsEnabled(!Domain->IsDirectoryLoading());
	if (Directory.IsEmpty())
	{
		FAcUiPayload RefreshPayload;
		RefreshPayload.Key = TEXT("Refresh");
		if (Domain->IsDirectoryLoading())
		{
			BrowseEmpty->SetState(EAcUiStateKind::Loading,
				NSLOCTEXT("MattekarLobby", "BrowseLoadingTitle", "Getting the community list"), FText::GetEmpty());
			BrowseEmpty->SetAction(FText::GetEmpty(), RefreshPayload);
		}
		else
		{
			BrowseEmpty->SetState(EAcUiStateKind::Unavailable,
				NSLOCTEXT("MattekarLobby", "BrowseUnavailableTitle", "The community list isn't available"),
				Domain->GetDirectoryStatus());
			BrowseEmpty->SetAction(NSLOCTEXT("MattekarLobby", "Refresh", "Refresh"), RefreshPayload);
			if (!BrowseEmpty->OnPayloadActionClicked().IsBoundToObject(this))
			{
				BrowseEmpty->OnPayloadActionClicked().AddUObject(this, &UAcLobbyScreen::HandleStateAction);
			}
		}
	}
	AcLobbyShow(BrowseEmpty, Directory.IsEmpty());

	const FAcLobbyDirectoryEntry* Entry = Directory.IsValidIndex(BrowseIndex) ? &Directory[BrowseIndex] : nullptr;
	AcLobbyShow(BrowseDetail, Entry != nullptr);
	if (!Entry)
	{
		return;
	}
	BrowseName->SetText(FText::FromString(Entry->Name));
	FText Endpoint = AcLobbyEndpoint(Entry->Host, Entry->Port, Entry->Emulator);
	if (!Entry->Type.IsEmpty() || !Entry->Status.IsEmpty())
	{
		Endpoint = FText::Format(NSLOCTEXT("MattekarLobby", "EndpointKind", "{0}  -  {1} {2}"), Endpoint,
			FText::FromString(Entry->Type), FText::FromString(Entry->Status));
	}
	BrowseEndpoint->SetText(Endpoint);
	BrowseDescription->SetText(FText::FromString(Entry->Description));
	AcLobbyShow(BrowseDescription, !Entry->Description.IsEmpty());
	const bool bSaved = State.Servers.ContainsByPredicate([Entry](const FAcLobbyServer& Server)
		{
			return Server.Host.Equals(Entry->Host, ESearchCase::IgnoreCase) && Server.Port == Entry->Port;
		});
	BrowseAddButton->SetIsEnabled(!bSaved);
	BrowseAddButton->SetLabel(bSaved ? NSLOCTEXT("MattekarLobby", "BrowseSaved", "In my servers")
		: NSLOCTEXT("MattekarLobby", "BrowseAdd", "Add to my servers"));
	AcLobbyShow(BrowseWebsiteButton, !Entry->WebsiteUrl.IsEmpty());
	AcLobbyShow(BrowseDiscordButton, !Entry->DiscordUrl.IsEmpty());
}

void UAcLobbyScreen::RefreshServers()
{
	const FAcLobbyState& State = Domain->GetState();
	if (!EditServerId.IsEmpty() && !State.FindServer(EditServerId))
	{
		LoadServerForm(FString());
	}
	const TArray<FAcUiListColumn> Columns = {AcLobbyColumn(0.0f), AcLobbyColumn(0.0f)};
	for (int32 Index = 0; Index < State.Servers.Num(); ++Index)
	{
		const FAcLobbyServer& Server = State.Servers[Index];
		UAcUiListRow* Row = FindOrAddRow(*ServersList, ServersRows, TEXT("LobbyServersRow"), Index, Columns);
		if (!Row->OnPayloadClicked().IsBoundToObject(this))
		{
			Row->OnPayloadClicked().AddUObject(this, &UAcLobbyScreen::HandleServersRowClicked);
		}
		Row->SetCells({FText::FromString(Server.Name), FText::FromString(FString::Printf(TEXT("%s:%d"), *Server.Host,
			Server.Port))});
		Row->SetCellTone(1, EAcUiTone::Muted);
		FAcUiPayload Payload;
		Payload.Text = Server.Id;
		Row->SetPayload(Payload);
		Row->SetSelected(Server.Id == EditServerId);
	}
	TrimRows(ServersRows, State.Servers.Num());
	AcLobbyShow(ServersEmpty, State.Servers.IsEmpty());
	const bool bEditing = !EditServerId.IsEmpty();
	ServerFormTitle->SetText(bEditing ? NSLOCTEXT("MattekarLobby", "ServerEditTitle", "Edit server")
		: NSLOCTEXT("MattekarLobby", "ServerNewTitle", "New server"));
	ServerSaveButton->SetLabel(bEditing ? NSLOCTEXT("MattekarLobby", "ServerSave", "Save")
		: NSLOCTEXT("MattekarLobby", "ServerAdd", "Add server"));
	AcLobbyShow(ServerRemoveButton, bEditing);
}

void UAcLobbyScreen::RefreshAccounts()
{
	const FAcLobbyState& State = Domain->GetState();
	if (!EditAccountId.IsEmpty() && !State.FindAccount(EditAccountId))
	{
		LoadAccountForm(FString());
	}
	const TArray<FAcUiListColumn> Columns = {AcLobbyColumn(0.0f), AcLobbyColumn(150.0f, 1.0f, HAlign_Right)};
	for (int32 Index = 0; Index < State.Accounts.Num(); ++Index)
	{
		const FAcLobbyAccount& Account = State.Accounts[Index];
		UAcUiListRow* Row = FindOrAddRow(*AccountsList, AccountsRows, TEXT("LobbyAccountsRow"), Index, Columns);
		if (!Row->OnPayloadClicked().IsBoundToObject(this))
		{
			Row->OnPayloadClicked().AddUObject(this, &UAcLobbyScreen::HandleAccountsRowClicked);
		}
		const bool bPassword = Domain->HasSavedPassword(Account.Id);
		Row->SetCells({AcLobbyAccountLabel(Account), bPassword
			? NSLOCTEXT("MattekarLobby", "PasswordSaved", "Password saved")
			: NSLOCTEXT("MattekarLobby", "PasswordMissing", "No password")});
		Row->SetCellTone(1, bPassword ? EAcUiTone::Muted : EAcUiTone::Warning);
		FAcUiPayload Payload;
		Payload.Text = Account.Id;
		Row->SetPayload(Payload);
		Row->SetSelected(Account.Id == EditAccountId);
	}
	TrimRows(AccountsRows, State.Accounts.Num());
	AcLobbyShow(AccountsEmpty, State.Accounts.IsEmpty());
	const bool bEditing = !EditAccountId.IsEmpty();
	AccountFormTitle->SetText(bEditing ? NSLOCTEXT("MattekarLobby", "AccountEditTitle", "Edit account")
		: NSLOCTEXT("MattekarLobby", "AccountNewTitle", "New account"));
	AccountSaveButton->SetLabel(bEditing ? NSLOCTEXT("MattekarLobby", "AccountSave", "Save")
		: NSLOCTEXT("MattekarLobby", "AccountAdd", "Add account"));
	AccountPasswordField->SetPlaceholder(bEditing
		? NSLOCTEXT("MattekarLobby", "AccountPasswordKeep", "Leave empty to keep the saved password")
		: FText::GetEmpty());
	AcLobbyShow(AccountRemoveButton, bEditing);
}

void UAcLobbyScreen::RefreshStatus()
{
	if (!Domain || !StatusText)
	{
		return;
	}
	FString Shown = Domain->GetStatusText().ToString();
	if (Domain->IsBusy() && !Shown.IsEmpty())
	{
		// The login's progress: the dots run while the host works (its sentences end with a period).
		while (Shown.EndsWith(TEXT(".")))
		{
			Shown.LeftChopInline(1, EAllowShrinking::No);
		}
		const int32 Dots = 1 + static_cast<int32>(FPlatformTime::Seconds() * 2.0) % 3;
		Shown += FString::ChrN(Dots, TEXT('.'));
	}
	const FString Key = Shown + FString::FromInt(static_cast<int32>(Domain->GetStatusTone()));
	if (Key == ShownStatus)
	{
		return;
	}
	ShownStatus = Key;
	StatusText->SetText(FText::FromString(Shown));
	AcTextStyle::RegisterTextColor(StatusText, AcLobbyToneRole(Domain->GetStatusTone()));
}

static constexpr TCHAR AcLobbyDataFolderPrefix[] = TEXT("folder:");

static FName AcLobbyDataFolderKey(const FString& Id)
{
	return Id.IsEmpty() ? FName(TEXT("DefaultDataFolder")) : FName(*(FString(AcLobbyDataFolderPrefix) + Id));
}

void UAcLobbyScreen::LoadServerForm(const FString& ServerId)
{
	const FAcLobbyServer* Server = Domain ? Domain->GetState().FindServer(ServerId) : nullptr;
	EditServerId = Server ? ServerId : FString();
	if (!ServerNameField)
	{
		return;
	}
	ServerNameField->SetText(Server ? FText::FromString(Server->Name) : FText::GetEmpty());
	ServerHostField->SetText(Server ? FText::FromString(Server->Host) : FText::GetEmpty());
	ServerPortField->SetText(Server ? FText::AsNumber(Server->Port, &FNumberFormattingOptions::DefaultNoGrouping())
		: FText::GetEmpty());
	ServerEmulator->SetSelectedKey(Server ? FName(AcLobbyStore::EmulatorKey(Server->Emulator)) : FName(TEXT("ACE")));
	const FName DataFolderKey = AcLobbyDataFolderKey(Server ? Server->DatFolderId : FString());
	TArray<FAcUiDropdownOption> DataFolders;
	DataFolders.Add({AcLobbyDataFolderKey({}), NSLOCTEXT("MattekarLobby", "DefaultDataFolder", "Use default folder")});
	for (const FAcNativeDatFolder& Folder : AcConfiguredDatFolders())
	{
		if (!Folder.Name.IsEmpty())
		{
			DataFolders.Add({AcLobbyDataFolderKey(Folder.Id), FText::FromString(Folder.Name)});
		}
	}
	if (!DataFolders.ContainsByPredicate([DataFolderKey](const FAcUiDropdownOption& Option) { return Option.Key == DataFolderKey; }))
	{
		DataFolders.Add({DataFolderKey, NSLOCTEXT("MattekarLobby", "UnavailableDataFolder", "Unavailable folder")});
	}
	ServerDataFolderRow->SetVisibility(DataFolders.Num() > 1 ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	ServerDataFolder->SetOptions(DataFolders);
	ServerDataFolder->SetSelectedKey(DataFolderKey);
	ServerDescriptionField->SetText(Server ? FText::FromString(Server->Description) : FText::GetEmpty());
	AcLobbySetNote(ServerFormNote, FText::GetEmpty(), EAcUiTone::Muted);
	if (ServerRemovePrompt)
	{
		ServerRemovePrompt->Dismiss();
	}
}

void UAcLobbyScreen::LoadAccountForm(const FString& AccountId)
{
	const FAcLobbyAccount* Account = Domain ? Domain->GetState().FindAccount(AccountId) : nullptr;
	EditAccountId = Account ? AccountId : FString();
	if (!AccountNameField)
	{
		return;
	}
	AccountNameField->SetText(Account ? FText::FromString(Account->UserName) : FText::GetEmpty());
	AccountAliasField->SetText(Account ? FText::FromString(Account->Alias) : FText::GetEmpty());
	AccountPasswordField->SetText(FText::GetEmpty());
	AcLobbySetNote(AccountFormNote, FText::GetEmpty(), EAcUiTone::Muted);
	if (AccountRemovePrompt)
	{
		AccountRemovePrompt->Dismiss();
	}
}

bool UAcLobbyScreen::IsDestructiveControl(const UWidget& Widget) const
{
	return &Widget == QuitButton.Get() ||
		(ServerRemovePrompt && &Widget == ServerRemovePrompt->GetConfirmButton()) ||
		(AccountRemovePrompt && &Widget == AccountRemovePrompt->GetConfirmButton());
}

bool UAcLobbyScreen::SetFieldTextForTooling(const FString& FieldName, const FString& Text)
{
	for (UAcUiTextField* Field : {ServerNameField.Get(), ServerHostField.Get(), ServerPortField.Get(),
		ServerDescriptionField.Get(), AccountNameField.Get(), AccountPasswordField.Get(), AccountAliasField.Get()})
	{
		if (Field && Field->GetName() == FieldName)
		{
			Field->SetText(FText::FromString(Text));
			return true;
		}
	}
	return false;
}

FString UAcLobbyScreen::GetPlayAccountId() const
{
	return PlayAccount && !PlayAccount->GetSelectedKey().IsNone() ? PlayAccount->GetSelectedKey().ToString().ToLower()
		: FString();
}

void UAcLobbyScreen::ShowPage(EAcLobbyPage InPage)
{
	const int32 Index = FMath::Clamp(static_cast<int32>(InPage), 0, static_cast<int32>(EAcLobbyPage::Count) - 1);
	Page = static_cast<EAcLobbyPage>(Index);
	if (Tabs && Tabs->GetSelectedIndex() != Index)
	{
		Tabs->SetSelectedIndex(Index);
	}
	if (Pages)
	{
		Pages->SetActiveWidgetIndex(Index);
	}
	if (ServerRemovePrompt)
	{
		ServerRemovePrompt->Dismiss();
	}
	if (AccountRemovePrompt)
	{
		AccountRemovePrompt->Dismiss();
	}
	if (Page == EAcLobbyPage::Browse && Domain && Domain->GetDirectory().IsEmpty() && !Domain->IsDirectoryLoading())
	{
		Domain->RefreshDirectory();
	}
}

void UAcLobbyScreen::ClickPageTab(EAcLobbyPage InPage)
{
	if (Tabs)
	{
		Tabs->SelectTab(static_cast<int32>(InPage));
	}
}

void UAcLobbyScreen::HandleTabSelected(int32 TabIndex)
{
	ShowPage(static_cast<EAcLobbyPage>(TabIndex));
}

void UAcLobbyScreen::FocusControl(UWidget* Widget)
{
	if (!Widget)
	{
		return;
	}
	if (APlayerController* Player = GetOwningPlayer())
	{
		Widget->SetUserFocus(Player);
	}
	else
	{
		Widget->SetKeyboardFocus();
	}
}

void UAcLobbyScreen::FocusPage()
{
	if (Page == EAcLobbyPage::Play && PlayButton && PlayButton->GetIsEnabled())
	{
		FocusControl(PlayButton);
		return;
	}
	FocusControl(Tabs ? Tabs->GetTabButton(static_cast<int32>(Page)) : nullptr);
}

bool UAcLobbyScreen::IsTextFieldFocused() const
{
	for (const UAcUiTextField* Field : {ServerNameField.Get(), ServerHostField.Get(), ServerPortField.Get(),
		ServerDescriptionField.Get(), AccountNameField.Get(), AccountPasswordField.Get(), AccountAliasField.Get()})
	{
		if (Field && Field->HasKeyboardFocus())
		{
			return true;
		}
	}
	return false;
}

bool UAcLobbyScreen::MoveSelection(int32 Direction)
{
	if (!Domain)
	{
		return false;
	}
	const FAcLobbyState& State = Domain->GetState();
	auto Step = [Direction](int32 Current, int32 Count)
	{
		return Current == INDEX_NONE ? 0 : FMath::Clamp(Current + Direction, 0, Count - 1);
	};
	auto IndexOfServer = [&State](const FString& Id)
	{
		return State.Servers.IndexOfByPredicate([&Id](const FAcLobbyServer& Server) { return Server.Id == Id; });
	};
	switch (Page)
	{
	case EAcLobbyPage::Play:
		if (State.Servers.IsEmpty())
		{
			return false;
		}
		PlayServerId = State.Servers[Step(IndexOfServer(PlayServerId), State.Servers.Num())].Id;
		Domain->SetLastSelection(PlayServerId, GetPlayAccountId());
		RefreshPlay();
		if (UAcUiListRow* Row = PlayRows.IsValidIndex(IndexOfServer(PlayServerId)) ? PlayRows[IndexOfServer(PlayServerId)].Get() : nullptr)
		{
			PlayList->ScrollWidgetIntoView(Row, false);
		}
		return true;
	case EAcLobbyPage::Browse:
		if (Domain->GetDirectory().IsEmpty())
		{
			return false;
		}
		BrowseIndex = Step(BrowseIndex, Domain->GetDirectory().Num());
		RefreshBrowse();
		if (BrowseRows.IsValidIndex(BrowseIndex))
		{
			BrowseList->ScrollWidgetIntoView(BrowseRows[BrowseIndex], false);
		}
		return true;
	case EAcLobbyPage::Servers:
		if (State.Servers.IsEmpty())
		{
			return false;
		}
		LoadServerForm(State.Servers[Step(IndexOfServer(EditServerId), State.Servers.Num())].Id);
		RefreshServers();
		return true;
	case EAcLobbyPage::Accounts:
	{
		if (State.Accounts.IsEmpty())
		{
			return false;
		}
		const int32 Current = State.Accounts.IndexOfByPredicate(
			[this](const FAcLobbyAccount& Account) { return Account.Id == EditAccountId; });
		LoadAccountForm(State.Accounts[Step(Current, State.Accounts.Num())].Id);
		RefreshAccounts();
		return true;
	}
	default:
		return false;
	}
}

FReply UAcLobbyScreen::NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right)
	{
		if (UGameInstance* GameInstance = GetGameInstance())
		{
			if (UMattekarSettingsSubsystem* Settings = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
			{
				return Settings->HandleEscape() ? FReply::Handled() : FReply::Unhandled();
			}
		}
		return DismissForEscape() ? FReply::Handled() : FReply::Unhandled();
	}
	const int32 PageDirection = Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::PageUp ? -1
		: Key == EKeys::Gamepad_RightShoulder || Key == EKeys::PageDown ? 1 : 0;
	if (PageDirection != 0)
	{
		const int32 Count = static_cast<int32>(EAcLobbyPage::Count);
		ShowPage(static_cast<EAcLobbyPage>((static_cast<int32>(Page) + PageDirection + Count) % Count));
		FocusPage();
		return FReply::Handled();
	}
	if (!IsTextFieldFocused())
	{
		const int32 Direction = Key == EKeys::Up || Key == EKeys::Gamepad_DPad_Up ? -1
			: Key == EKeys::Down || Key == EKeys::Gamepad_DPad_Down ? 1 : 0;
		if (Direction != 0 && MoveSelection(Direction))
		{
			return FReply::Handled();
		}
	}
	return Super::NativeOnPreviewKeyDown(InGeometry, InKeyEvent);
}

bool UAcLobbyScreen::DismissForEscape()
{
	if (ServerRemovePrompt && ServerRemovePrompt->Dismiss())
	{
		return true;
	}
	if (AccountRemovePrompt && AccountRemovePrompt->Dismiss())
	{
		return true;
	}
	if (Page != EAcLobbyPage::Play)
	{
		ShowPage(EAcLobbyPage::Play);
		FocusPage();
		return true;
	}
	return false;
}

void UAcLobbyScreen::HandlePlayRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	PlayServerId = Payload.Text;
	Domain->SetLastSelection(PlayServerId, GetPlayAccountId());
	RefreshPlay();
}

void UAcLobbyScreen::HandlePlayRowDoubleClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	PlayServerId = Payload.Text;
	RefreshPlay();
	HandlePlay();
}

void UAcLobbyScreen::HandleAccountChosen(UAcUiDropdown& Dropdown, FName Key)
{
	Domain->SetLastSelection(PlayServerId, GetPlayAccountId());
	RefreshPlay();
}

void UAcLobbyScreen::HandlePlay()
{
	if (Domain && (Domain->GetPhase() == EAcLobbyPhase::LoggingIn ||
		Domain->GetPhase() == EAcLobbyPhase::NativeInWorld))
	{
		Domain->RequestCloseClient();
		return;
	}
	if (Domain && Domain->RequestPlay(PlayServerId, GetPlayAccountId()))
	{
		RefreshPlay();
	}
}

static void AcLobbyOpenLink(const FString& Url)
{
	if (AcLobbyStore::IsOfferableLink(Url))
	{
		FPlatformProcess::LaunchURL(*Url, nullptr, nullptr);
	}
}

void UAcLobbyScreen::HandlePlayWebsite()
{
	if (const FAcLobbyServer* Server = Domain ? Domain->GetState().FindServer(PlayServerId) : nullptr)
	{
		AcLobbyOpenLink(Server->WebsiteUrl);
	}
}

void UAcLobbyScreen::HandlePlayDiscord()
{
	if (const FAcLobbyServer* Server = Domain ? Domain->GetState().FindServer(PlayServerId) : nullptr)
	{
		AcLobbyOpenLink(Server->DiscordUrl);
	}
}

void UAcLobbyScreen::HandleBrowseRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	BrowseIndex = Payload.Aux;
	RefreshBrowse();
}

void UAcLobbyScreen::HandleBrowseRefresh()
{
	if (Domain)
	{
		Domain->RefreshDirectory();
	}
}

void UAcLobbyScreen::HandleBrowseAdd()
{
	if (!Domain)
	{
		return;
	}
	const FString ServerId = Domain->AddDirectoryServer(BrowseIndex);
	if (!ServerId.IsEmpty())
	{
		PlayServerId = ServerId;
		Refresh();
	}
}

void UAcLobbyScreen::HandleBrowseWebsite()
{
	if (Domain && Domain->GetDirectory().IsValidIndex(BrowseIndex))
	{
		AcLobbyOpenLink(Domain->GetDirectory()[BrowseIndex].WebsiteUrl);
	}
}

void UAcLobbyScreen::HandleBrowseDiscord()
{
	if (Domain && Domain->GetDirectory().IsValidIndex(BrowseIndex))
	{
		AcLobbyOpenLink(Domain->GetDirectory()[BrowseIndex].DiscordUrl);
	}
}

void UAcLobbyScreen::HandleServersRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	LoadServerForm(Payload.Text);
	RefreshServers();
}

void UAcLobbyScreen::HandleNewServer()
{
	LoadServerForm(FString());
	RefreshServers();
	FocusControl(ServerNameField);
}

void UAcLobbyScreen::HandleSaveServer()
{
	if (!Domain)
	{
		return;
	}
	FAcLobbyServer Server;
	Server.Id = EditServerId;
	Server.Name = ServerNameField->GetText().ToString();
	Server.Host = ServerHostField->GetText().ToString();
	const FString PortText = ServerPortField->GetText().ToString().Replace(TEXT(","), TEXT("")).TrimStartAndEnd();
	Server.Port = PortText.IsNumeric() && PortText.Len() <= 5 ? FCString::Atoi(*PortText) : 0;
	AcLobbyStore::ParseEmulator(ServerEmulator->GetSelectedKey().ToString(), Server.Emulator);
	FString DataFolderKey = ServerDataFolder->GetSelectedKey().ToString();
	if (DataFolderKey.RemoveFromStart(AcLobbyDataFolderPrefix, ESearchCase::IgnoreCase))
	{
		Server.DatFolderId = DataFolderKey.ToLower();
	}
	Server.Description = ServerDescriptionField->GetText().ToString();
	FText Error;
	const bool bNew = EditServerId.IsEmpty();
	const FString SavedId = Domain->SaveServer(Server, Error);
	if (SavedId.IsEmpty())
	{
		AcLobbySetNote(ServerFormNote, Error, EAcUiTone::Negative);
		return;
	}
	EditServerId = SavedId;
	RefreshServers();
	AcLobbySetNote(ServerFormNote, bNew ? NSLOCTEXT("MattekarLobby", "ServerAdded", "Server added.")
		: NSLOCTEXT("MattekarLobby", "ServerSaved", "Server saved."), EAcUiTone::Positive);
}

void UAcLobbyScreen::HandleRemoveServer()
{
	const FAcLobbyServer* Server = Domain ? Domain->GetState().FindServer(EditServerId) : nullptr;
	if (!Server)
	{
		return;
	}
	FAcUiPayload Payload;
	Payload.Text = Server->Id;
	ServerRemovePrompt->Ask(FText::Format(NSLOCTEXT("MattekarLobby", "ServerRemoveQuestion",
		"Remove {0} from your servers? Your accounts stay."), FText::FromString(Server->Name)),
		NSLOCTEXT("MattekarLobby", "ServerRemove", "Remove"), EAcUiButtonRole::Destructive, Payload, EAcUiClaim::None);
}

void UAcLobbyScreen::HandleRemoveServerConfirmed(UAcUiConfirmation& Confirmation, const FAcUiPayload& Payload)
{
	if (Domain && Domain->RemoveServer(Payload.Text))
	{
		LoadServerForm(FString());
		Refresh();
	}
	else if (Domain)
	{
		AcLobbySetNote(ServerFormNote, NSLOCTEXT("MattekarLobby", "ServerNotRemoved", "The server couldn't be removed: Mattekar couldn't save the change."), EAcUiTone::Negative);
	}
}

void UAcLobbyScreen::HandleAccountsRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	LoadAccountForm(Payload.Text);
	RefreshAccounts();
}

void UAcLobbyScreen::HandleNewAccount()
{
	LoadAccountForm(FString());
	RefreshAccounts();
	FocusControl(AccountNameField);
}

void UAcLobbyScreen::HandleSaveAccount()
{
	if (!Domain)
	{
		return;
	}
	FString Password = AccountPasswordField->GetText().ToString();
	AccountPasswordField->SetText(FText::GetEmpty());
	const FString UserName = AccountNameField->GetText().ToString();
	const FString Alias = AccountAliasField->GetText().ToString();
	FText Error;
	const bool bNew = EditAccountId.IsEmpty();
	bool bSaved = false;
	if (bNew)
	{
		const FString Id = Domain->AddAccount(Alias, UserName, Password, Error);
		bSaved = !Id.IsEmpty();
		if (bSaved)
		{
			EditAccountId = Id;
		}
	}
	else
	{
		bSaved = Domain->UpdateAccount(EditAccountId, Alias, UserName, Password, Error);
	}
	AcLobbyCredentials::Scrub(Password);
	if (!bSaved)
	{
		AcLobbySetNote(AccountFormNote, Error, EAcUiTone::Negative);
		return;
	}
	RefreshAccounts();
	AcLobbySetNote(AccountFormNote, bNew ? NSLOCTEXT("MattekarLobby", "AccountAdded", "Account added.")
		: NSLOCTEXT("MattekarLobby", "AccountSaved", "Account saved."), EAcUiTone::Positive);
}

void UAcLobbyScreen::HandleRemoveAccount()
{
	const FAcLobbyAccount* Account = Domain ? Domain->GetState().FindAccount(EditAccountId) : nullptr;
	if (!Account)
	{
		return;
	}
	FAcUiPayload Payload;
	Payload.Text = Account->Id;
	AccountRemovePrompt->Ask(FText::Format(NSLOCTEXT("MattekarLobby", "AccountRemoveQuestion",
		"Remove {0}? Its saved password is deleted too."), AcLobbyAccountLabel(*Account)),
		NSLOCTEXT("MattekarLobby", "AccountRemove", "Remove"), EAcUiButtonRole::Destructive, Payload, EAcUiClaim::None);
}

void UAcLobbyScreen::HandleRemoveAccountConfirmed(UAcUiConfirmation& Confirmation, const FAcUiPayload& Payload)
{
	if (Domain && Domain->RemoveAccount(Payload.Text))
	{
		LoadAccountForm(FString());
		Refresh();
	}
	else if (Domain)
	{
		AcLobbySetNote(AccountFormNote, NSLOCTEXT("MattekarLobby", "AccountNotRemoved", "The account couldn't be removed: Mattekar couldn't save the change."), EAcUiTone::Negative);
	}
}

void UAcLobbyScreen::HandleStateAction(UAcUiStateBlock& Block, const FAcUiPayload& Payload)
{
	if (Payload.Key == TEXT("Browse"))
	{
		ShowPage(EAcLobbyPage::Browse);
	}
	else if (Payload.Key == TEXT("Refresh") && Domain)
	{
		Domain->RefreshDirectory();
	}
}

void UAcLobbyScreen::HandleSettings()
{
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* Settings = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			Settings->OpenSettings(NAME_None, NAME_None);
		}
	}
}

void UAcLobbyScreen::HandleQuit()
{
	if (Domain)
	{
		Domain->RequestQuit();
	}
}
