// The lobby screen's refresh, input and handlers (ADR 0054). Its widget tree is built in AcLobbyScreenLayout.cpp.

#include "AcLobbyScreen.h"

#include "AcAudioDomain.h"
#include "AcCharacterScreenStyle.h"
#include "AcHudPanel.h"
#include "AcLobbyDomain.h"
#include "AcLobbyServerStatus.h"
#include "AcNativeDatDirectory.h"
#include "AcPreWorldArt.h"
#include "AcProjectLinks.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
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
#include "Misc/Paths.h"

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

static void AcLobbySetServerStatus(UAcUiListRow& Row, int32 Column, EAcLobbyServerStatus Status)
{
	FText Label;
	EAcUiTone Tone = EAcUiTone::Muted;
	switch (Status)
	{
	case EAcLobbyServerStatus::Up:
		Label = NSLOCTEXT("MattekarLobby", "ServerUp", "Up");
		Tone = EAcUiTone::Positive;
		break;
	case EAcLobbyServerStatus::Down:
		Label = NSLOCTEXT("MattekarLobby", "ServerDown", "Down");
		Tone = EAcUiTone::Negative;
		break;
	default:
		Label = NSLOCTEXT("MattekarLobby", "ServerChecking", "Checking");
		break;
	}
	if (!Row.GetCellText(Column).EqualTo(Label))
	{
		Row.SetCellText(Column, Label);
		Row.SetCellTone(Column, Tone);
	}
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

/**
 * #7714: the order every lobby list shows, indices 0 to Count - 1 by NameOf, A to Z in any case; the list's own
 * order breaks a tie, so equal names never swap between refreshes.
 */
static TArray<int32> AcLobbyByName(int32 Count, TFunctionRef<FString(int32)> NameOf)
{
	TArray<int32> Order;
	TArray<FString> Names;
	Order.Reserve(Count);
	Names.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Order.Add(Index);
		Names.Add(NameOf(Index));
	}
	Order.Sort([&Names](int32 A, int32 B)
	{
		const int32 ByName = Names[A].Compare(Names[B], ESearchCase::IgnoreCase);
		return ByName != 0 ? ByName < 0 : A < B;
	});
	return Order;
}

/** The saved servers as the Play and My servers lists show them: indices into State.Servers. */
static TArray<int32> AcLobbyServerOrder(const FAcLobbyState& State)
{
	return AcLobbyByName(State.Servers.Num(), [&State](int32 Index) { return State.Servers[Index].Name; });
}

/** The saved accounts as the Accounts list and Play's account choice show them: indices into State.Accounts. */
static TArray<int32> AcLobbyAccountOrder(const FAcLobbyState& State)
{
	return AcLobbyByName(State.Accounts.Num(),
		[&State](int32 Index) { return AcLobbyAccountLabel(State.Accounts[Index]).ToString(); });
}

void UAcLobbyScreen::SetLobbyDomain(UAcLobbyDomain* InDomain)
{
	if (Domain)
	{
		Domain->OnChanged().RemoveAll(this);
		Domain->OnServerStatusChanged().RemoveAll(this);
	}
	Domain = InDomain;
	if (Domain)
	{
		Domain->OnChanged().AddUObject(this, &UAcLobbyScreen::HandleDomainChanged);
		Domain->OnServerStatusChanged().AddUObject(this, &UAcLobbyScreen::RefreshServerStatuses);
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
		// The map shows once the pre-world art is read (a first run imports it while the lobby is up).
		if (UAcPreWorldArtSubsystem* Art = GameInstance->GetSubsystem<UAcPreWorldArtSubsystem>())
		{
			Art->OnArtChanged().AddWeakLambda(this, [this]() { ApplyBackdropArt(); });
		}
	}
	ApplyBackdropArt();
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
	ApplyScrollBarTheme();
	AlignBrowseHeader();
	StartPad();
	bFocusPending = true;
}

void UAcLobbyScreen::NativeDestruct()
{
	StopPad();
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
		Domain->OnServerStatusChanged().RemoveAll(this);
	}
	Super::NativeDestruct();
}

void UAcLobbyScreen::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	PresentFolderWait(static_cast<float>(MyGeometry.GetLocalSize().X));
	if (bFocusPending)
	{
		bFocusPending = false;
		FocusPage();
	}
	UpdateResponsivePlayLayout();
	RefreshStatus();
	// The frame after a first start's hardware check is seconds long (#10102): the list still comes in from the dark.
	static constexpr float LongestFadeStepSeconds = 0.1f;
	TickScene(FVector2D(MyGeometry.GetLocalSize()), FMath::Min(InDeltaTime, LongestFadeStepSeconds));
	TickPad(InDeltaTime);
}

void UAcLobbyScreen::UpdateResponsivePlayLayout()
{
	const float TextScale = AcUiPresentation::GetTextScale();
	// Narrow server list: give server names their own top line rather than collapsing to one initial beside the
	// fixed-width emulator and status columns.
	if (PlayList)
	{
		const float ListWidth = static_cast<float>(PlayList->GetCachedGeometry().GetLocalSize().X);
		if (ListWidth > 1.0f)
		{
			const float FixedColumns = (56.0f + 88.0f) * TextScale;
			// Scroll bar room (~16) + row horizontal padding (16) + two column gaps (16).
			const float NameRoom = ListWidth - FixedColumns - 48.0f;
			const bool bShouldStack = Stage || NameRoom < 120.0f * TextScale;
			if (bShouldStack != bStackPlayRows)
			{
				bStackPlayRows = bShouldStack;
				for (UAcUiListRow* Row : PlayRows)
				{
					if (Row)
					{
						Row->SetStackPrimaryColumn(bStackPlayRows);
					}
				}
				RefreshServerStatuses();
			}
		}
	}
	if (ServersList)
	{
		const float ListWidth = static_cast<float>(ServersList->GetCachedGeometry().GetLocalSize().X);
		if (ListWidth > 1.0f)
		{
			const float FixedColumns = 88.0f * TextScale;
			const float NameRoom = (ListWidth - FixedColumns - 48.0f) * 0.5f;
			const bool bShouldStack = NameRoom < 110.0f * TextScale;
			if (bShouldStack != bStackServersRows)
			{
				bStackServersRows = bShouldStack;
				for (UAcUiListRow* Row : ServersRows)
				{
					if (Row)
					{
						Row->SetStackPrimaryColumn(bStackServersRows);
					}
				}
			}
		}
	}

	if (!PlayDetailBody || !PlayDetail || !PlayOptionsFrame || !PlayOptionsBox || !PlaySizeBox)
	{
		return;
	}
	const float BodyHeight = static_cast<float>(PlayDetailBody->GetCachedGeometry().GetLocalSize().Y);
	if (BodyHeight <= 1.0f)
	{
		return;
	}
	const float DetailDesired = static_cast<float>(PlayDetail->GetDesiredSize().Y);
	const float OptionsDesired = static_cast<float>(PlayOptionsBox->GetDesiredSize().Y);
	const float RuleHeight = PlayFooterRule ? static_cast<float>(PlayFooterRule->GetDesiredSize().Y) + 4.0f : 5.0f;
	const float PlayButtonHeight = FMath::Max(56.0f, static_cast<float>(PlaySizeBox->GetDesiredSize().Y)) + 18.0f;
	const float ReasonHeight = PlayReason && PlayReason->GetVisibility() != ESlateVisibility::Collapsed
		? static_cast<float>(PlayReason->GetDesiredSize().Y) + 6.0f : 0.0f;
	// 12-unit top padding on LobbyPlayFooter in AcLobbyTwoColumns.
	const float PinnedFooterHeight = 12.0f + RuleHeight + PlayButtonHeight + ReasonHeight;
	const float TotalDesired = DetailDesired + PinnedFooterHeight + OptionsDesired;
	if (TotalDesired <= BodyHeight + 0.5f)
	{
		if (AppliedPlayOptionsMaxHeight >= 0.0f)
		{
			PlayOptionsFrame->ClearMaxDesiredHeight();
			AppliedPlayOptionsMaxHeight = -1.0f;
		}
		if (PlayOptionsScroll && PlayOptionsScroll->GetScrollBarVisibility() != ESlateVisibility::Collapsed)
		{
			PlayOptionsScroll->SetScrollBarVisibility(ESlateVisibility::Collapsed);
		}
		return;
	}
	// Reserve room for the server heading above (so short headers avoid a second scroll bar) and the Play button +
	// reason below; let the account/Decal stack scroll cleanly between them.
	const float MinDetailHeight = FMath::Min(DetailDesired, FMath::Max(96.0f, BodyHeight * 0.36f));
	const float TargetMax = FMath::Max(56.0f, FMath::FloorToFloat(BodyHeight - MinDetailHeight - PinnedFooterHeight));
	if (PlayOptionsScroll && PlayOptionsScroll->GetScrollBarVisibility() != ESlateVisibility::Visible)
	{
		PlayOptionsScroll->SetScrollBarVisibility(ESlateVisibility::Visible);
	}
	if (AppliedPlayOptionsMaxHeight < 0.0f || !FMath::IsNearlyEqual(AppliedPlayOptionsMaxHeight, TargetMax, 1.0f))
	{
		PlayOptionsFrame->SetMaxDesiredHeight(TargetMax);
		AppliedPlayOptionsMaxHeight = TargetMax;
	}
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
	RefreshUpdates();
	RefreshStatus();
}

void UAcLobbyScreen::RefreshUpdates()
{
	AcLobbyShow(CheckForUpdatesButton, Domain->CanCheckForUpdates());
	CheckForUpdatesButton->SetLabel(Domain->IsUpdateInstalled()
		? NSLOCTEXT("MattekarLobby", "RestartIntoUpdate", "Restart")
		: NSLOCTEXT("MattekarLobby", "CheckForUpdates", "Check for Updates"));
	const FString& Skipped = Domain->GetSkippedUpdateVersion();
	AcLobbyShow(SkippedUpdateText, !Skipped.IsEmpty() && !Domain->IsUpdateInstalled());
	SkippedUpdateText->SetText(FText::Format(NSLOCTEXT("MattekarLobby", "SkippingUpdate",
		"Skipping update {0} -- choose Check for Updates to get it."), FText::FromString(Skipped)));
}

void UAcLobbyScreen::RefreshServerStatuses()
{
	const FAcLobbyState& State = Domain->GetState();
	const auto RefreshSaved = [this, &State](const TArray<TObjectPtr<UAcUiListRow>>& Rows)
	{
		for (UAcUiListRow* Row : Rows)
		{
			if (Row->GetVisibility() != ESlateVisibility::Collapsed)
			{
				if (const FAcLobbyServer* Server = State.FindServer(Row->GetPayload().Text))
				{
					AcLobbySetServerStatus(*Row, 2, Domain->GetServerStatus(Server->Host, Server->Port));
					PresentFolderNote(*Row, *Server);
				}
			}
		}
	};
	RefreshSaved(PlayRows);
	RefreshSaved(ServersRows);
	if (Stage)
	{
		PresentStageServer();
	}

	const TArray<FAcLobbyDirectoryEntry>& Directory = Domain->GetDirectory();
	for (int32 RowIndex = 0; RowIndex < BrowseView.Num(); ++RowIndex)
	{
		const FAcLobbyDirectoryEntry& Server = Directory[BrowseView[RowIndex]];
		AcLobbySetServerStatus(*BrowseRows[RowIndex], 3, Domain->GetServerStatus(Server.Host, Server.Port));
	}
}

UAcUiListRow* UAcLobbyScreen::FindOrAddRow(UScrollBox& List, TArray<TObjectPtr<UAcUiListRow>>& Pool,
	const TCHAR* Prefix, int32 Index, const TArray<FAcUiListColumn>& Columns)
{
	while (Pool.Num() <= Index)
	{
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("%s%d"), Prefix, Pool.Num())));
		Row->SetColumns(Columns);
		if (Stage)
		{
			Row->SetQuiet(true, &List == PlayList ? AcCharacterScreenStyle::RowNameSize : 0);
		}
		Row->SetPadFocusable(true);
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
	const TArray<int32> Order = AcLobbyServerOrder(State);
	if (!State.FindServer(PlayServerId))
	{
		PlayServerId = State.FindServer(State.LastServerId) ? State.LastServerId
			: (Order.Num() > 0 ? State.Servers[Order[0]].Id : FString());
	}
	Domain->SetServerStatusPriority(PlayServerId);
	const TArray<FAcUiListColumn> Columns = {
		AcLobbyColumn(0.0f), AcLobbyColumn(56.0f, 1.0f, HAlign_Right), AcLobbyColumn(88.0f, 1.0f, HAlign_Right)};
	for (int32 RowIndex = 0; RowIndex < Order.Num(); ++RowIndex)
	{
		const int32 Index = Order[RowIndex];
		const FAcLobbyServer& Server = State.Servers[Index];
		UAcUiListRow* Row = FindOrAddRow(*PlayList, PlayRows, TEXT("LobbyPlayServerRow"), RowIndex, Columns);
		Row->SetStackPrimaryColumn(bStackPlayRows);
		if (!Row->OnPayloadClicked().IsBoundToObject(this))
		{
			Row->OnPayloadClicked().AddUObject(this, &UAcLobbyScreen::HandlePlayRowClicked);
			Row->OnPayloadDoubleClicked().AddUObject(this, &UAcLobbyScreen::HandlePlayRowDoubleClicked);
		}
		Row->SetCells({FText::FromString(Server.Name), FText::FromString(AcLobbyStore::EmulatorKey(Server.Emulator))});
		Row->SetCellTone(1, EAcUiTone::Muted);
		AcLobbySetServerStatus(*Row, 2, Domain->GetServerStatus(Server.Host, Server.Port));
		PresentFolderNote(*Row, Server);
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
	const TArray<int32> AccountOrder = AcLobbyAccountOrder(State);
	for (const int32 AccountIndex : AccountOrder)
	{
		const FAcLobbyAccount& Account = State.Accounts[AccountIndex];
		Options.Add({FName(*Account.Id), AcLobbyAccountLabel(Account)});
	}
	FString AccountId = GetPlayAccountId();
	if (!State.FindAccount(AccountId))
	{
		AccountId = State.FindAccount(State.LastAccountId) ? State.LastAccountId
			: (AccountOrder.Num() > 0 ? State.Accounts[AccountOrder[0]].Id : FString());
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
	AcLobbyShow(PlayRynthCore, Domain->IsNativeBackend() && UAcLobbyDomain::IsLoadRynthCoreOffered());
	PlayRynthCore->SetIsChecked(State.bLoadRynthCore);

	FText Reason;
	const bool bCanPlay = Domain->CanPlay(PlayServerId, AccountId, Reason);
	// During a login the button cancels it (the host closes the client it started).
	const bool bCanLogoff = Domain->GetPhase() == EAcLobbyPhase::NativeInWorld;
	const bool bCanCancel = Domain->GetPhase() == EAcLobbyPhase::LoggingIn || bCanLogoff;
	const bool bLoginShown = (bCanCancel && !Domain->GetFolderWait()) || (Domain->IsPreview() && Domain->IsBusy());
	PlayButton->SetIsEnabled(bCanPlay || bCanCancel);
	PlayButton->SetRole(bLoginShown ? EAcUiButtonRole::Secondary : EAcUiButtonRole::Primary);
	PlayButton->SetLabel(bCanLogoff ? NSLOCTEXT("MattekarLobby", "NativeLogoff", "Log Off")
		: (bLoginShown ? NSLOCTEXT("MattekarLobby", "CancelLogin", "Cancel")
			: NSLOCTEXT("MattekarLobby", "Play", "Play")));
	AcLobbySetNote(PlayReason, bCanPlay || bLoginShown ? FText::GetEmpty() : Reason, EAcUiTone::Muted);
	if (Stage)
	{
		PresentStagePlay(bLoginShown);
	}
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

TArray<FAcUiListColumn> UAcLobbyScreen::BrowseColumns()
{
	return {AcLobbyColumn(0.0f), AcLobbyColumn(64.0f), AcLobbyColumn(72.0f), AcLobbyColumn(88.0f)};
}

TArray<int32> UAcLobbyScreen::BrowseOrder(const TArray<FAcLobbyDirectoryEntry>& Directory, const FString& Query)
{
	const FString Needle = Query.TrimStartAndEnd();
	TArray<int32> Order = AcLobbyByName(Directory.Num(), [&Directory](int32 Index) { return Directory[Index].Name; });
	if (!Needle.IsEmpty())
	{
		Order.RemoveAll([&Directory, &Needle](int32 Index)
		{
			const FAcLobbyDirectoryEntry& Entry = Directory[Index];
			return !Entry.Name.Contains(Needle) && !Entry.Type.Contains(Needle) && !Entry.Status.Contains(Needle) &&
				!FString(AcLobbyStore::EmulatorKey(Entry.Emulator)).Contains(Needle);
		});
	}
	return Order;
}

void UAcLobbyScreen::RefreshBrowse()
{
	const TArray<FAcLobbyDirectoryEntry>& Directory = Domain->GetDirectory();
	const FAcLobbyState& State = Domain->GetState();
	BrowseView = BrowseOrder(Directory, BrowseSearch ? BrowseSearch->GetText().ToString() : FString());
	if (!BrowseView.Contains(BrowseIndex))
	{
		// The selection the search hid moves to the first match.
		BrowseIndex = BrowseView.Num() > 0 ? BrowseView[0] : INDEX_NONE;
	}
	const TArray<FAcUiListColumn> Columns = BrowseColumns();
	for (int32 RowIndex = 0; RowIndex < BrowseView.Num(); ++RowIndex)
	{
		const int32 Index = BrowseView[RowIndex];
		const FAcLobbyDirectoryEntry& Entry = Directory[Index];
		UAcUiListRow* Row = FindOrAddRow(*BrowseList, BrowseRows, TEXT("LobbyBrowseRow"), RowIndex, Columns);
		if (!Row->OnPayloadClicked().IsBoundToObject(this))
		{
			Row->OnPayloadClicked().AddUObject(this, &UAcLobbyScreen::HandleBrowseRowClicked);
		}
		Row->SetCells({FText::FromString(Entry.Name), FText::FromString(Entry.Type),
			FText::FromString(AcLobbyStore::EmulatorKey(Entry.Emulator))});
		Row->SetCellTone(1, EAcUiTone::Muted);
		Row->SetCellTone(2, EAcUiTone::Muted);
		AcLobbySetServerStatus(*Row, 3, Domain->GetServerStatus(Entry.Host, Entry.Port));
		FAcUiPayload Payload;
		Payload.Aux = Index;
		Row->SetPayload(Payload);
		Row->SetSelected(Index == BrowseIndex);
	}
	TrimRows(BrowseRows, BrowseView.Num());
	// A search is on while it has text, even one every entry matches.
	const bool bFiltered = BrowseSearch && !BrowseSearch->GetText().ToString().TrimStartAndEnd().IsEmpty();
	BrowseStatus->SetText(bFiltered ? FText::Format(NSLOCTEXT("MattekarLobby", "BrowseMatches", "{0} of {1} match."),
		FText::AsNumber(BrowseView.Num()), FText::AsNumber(Directory.Num())) : Domain->GetDirectoryStatus());
	BrowseRefreshButton->SetIsEnabled(!Domain->IsDirectoryLoading());
	// Nothing to search while the list is loading or unavailable.
	AcLobbyShow(BrowseSearch, !Directory.IsEmpty());
	if (!Directory.IsEmpty() && BrowseView.IsEmpty())
	{
		FAcUiPayload ClearPayload;
		ClearPayload.Key = TEXT("ClearSearch");
		BrowseEmpty->SetState(EAcUiStateKind::Empty,
			NSLOCTEXT("MattekarLobby", "BrowseNoMatchTitle", "No servers match"),
			NSLOCTEXT("MattekarLobby", "BrowseNoMatchHint", "Try part of a name, or a type such as PvP."));
		BrowseEmpty->SetAction(NSLOCTEXT("MattekarLobby", "BrowseClearSearch", "Clear Search"), ClearPayload);
		if (!BrowseEmpty->OnPayloadActionClicked().IsBoundToObject(this))
		{
			BrowseEmpty->OnPayloadActionClicked().AddUObject(this, &UAcLobbyScreen::HandleStateAction);
		}
	}
	else if (Directory.IsEmpty())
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
	AcLobbyShow(BrowseEmpty, BrowseView.IsEmpty());

	const FAcLobbyDirectoryEntry* Entry = Directory.IsValidIndex(BrowseIndex) ? &Directory[BrowseIndex] : nullptr;
	AcLobbyShow(BrowseDetail, Entry != nullptr);
	AcLobbyShow(BrowseFooter, Entry != nullptr);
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
	BrowseAddButton->SetLabel(bSaved ? NSLOCTEXT("MattekarLobby", "BrowseSaved", "In My Servers")
		: NSLOCTEXT("MattekarLobby", "BrowseAdd", "Add to My Servers"));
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
	const TArray<FAcUiListColumn> Columns = {
		AcLobbyColumn(0.0f), AcLobbyColumn(0.0f), AcLobbyColumn(88.0f, 1.0f, HAlign_Right)};
	const TArray<int32> Order = AcLobbyServerOrder(State);
	for (int32 RowIndex = 0; RowIndex < Order.Num(); ++RowIndex)
	{
		const FAcLobbyServer& Server = State.Servers[Order[RowIndex]];
		UAcUiListRow* Row = FindOrAddRow(*ServersList, ServersRows, TEXT("LobbyServersRow"), RowIndex, Columns);
		Row->SetStackPrimaryColumn(bStackServersRows);
		if (!Row->OnPayloadClicked().IsBoundToObject(this))
		{
			Row->OnPayloadClicked().AddUObject(this, &UAcLobbyScreen::HandleServersRowClicked);
		}
		Row->SetCells({FText::FromString(Server.Name), FText::FromString(FString::Printf(TEXT("%s:%d"), *Server.Host,
			Server.Port))});
		Row->SetCellTone(1, EAcUiTone::Muted);
		AcLobbySetServerStatus(*Row, 2, Domain->GetServerStatus(Server.Host, Server.Port));
		FAcUiPayload Payload;
		Payload.Text = Server.Id;
		Row->SetPayload(Payload);
		Row->SetSelected(Server.Id == EditServerId);
	}
	TrimRows(ServersRows, State.Servers.Num());
	AcLobbyShow(ServersEmpty, State.Servers.IsEmpty());
	const bool bEditing = !EditServerId.IsEmpty();
	ServerFormTitle->SetText(bEditing ? NSLOCTEXT("MattekarLobby", "ServerEditTitle", "Edit Server")
		: NSLOCTEXT("MattekarLobby", "ServerNewTitle", "New Server"));
	ServerSaveButton->SetLabel(bEditing ? NSLOCTEXT("MattekarLobby", "ServerSave", "Save")
		: NSLOCTEXT("MattekarLobby", "ServerAdd", "Add Server"));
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
	const TArray<int32> Order = AcLobbyAccountOrder(State);
	for (int32 RowIndex = 0; RowIndex < Order.Num(); ++RowIndex)
	{
		const FAcLobbyAccount& Account = State.Accounts[Order[RowIndex]];
		UAcUiListRow* Row = FindOrAddRow(*AccountsList, AccountsRows, TEXT("LobbyAccountsRow"), RowIndex, Columns);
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
	AccountFormTitle->SetText(bEditing ? NSLOCTEXT("MattekarLobby", "AccountEditTitle", "Edit Account")
		: NSLOCTEXT("MattekarLobby", "AccountNewTitle", "New Account"));
	AccountSaveButton->SetLabel(bEditing ? NSLOCTEXT("MattekarLobby", "AccountSave", "Save")
		: NSLOCTEXT("MattekarLobby", "AccountAdd", "Add Account"));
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
	if (Stage)
	{
		PresentStageStatus();
		return;
	}
	AcLobbyShow(PrepareDatFolderButton, Domain->CanPrepareDatFolder());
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
	// Plain digits in every culture: HandleSaveServer reads this text back.
	ServerPortField->SetText(FText::FromString(FString::FromInt(Server ? Server->Port : AcLobbyStore::DefaultPort)));
	ServerEmulator->SetSelectedKey(Server ? FName(AcLobbyStore::EmulatorKey(Server->Emulator)) : FName(TEXT("ACE")));
	const FName DataFolderKey = AcLobbyDataFolderKey(Server ? Server->DatFolderId : FString());
	TArray<FAcUiDropdownOption> DataFolders;
	DataFolders.Add({AcLobbyDataFolderKey({}), NSLOCTEXT("MattekarLobby", "DefaultDataFolder", "Use Default Folder")});
	const TArray<FAcNativeDatFolder> ConfiguredFolders = AcConfiguredDatFolders();
	for (const FAcNativeDatFolder& Folder : ConfiguredFolders)
	{
		if (!Folder.Name.IsEmpty())
		{
			DataFolders.Add({AcLobbyDataFolderKey(Folder.Id), FText::FromString(Folder.Name)});
		}
	}
	if (!DataFolders.ContainsByPredicate([DataFolderKey](const FAcUiDropdownOption& Option) { return Option.Key == DataFolderKey; }))
	{
		DataFolders.Add({DataFolderKey, NSLOCTEXT("MattekarLobby", "UnavailableDataFolder", "Unavailable Folder")});
	}
	ServerDataFolderRow->SetVisibility(DataFolders.Num() > 1 || bForceShowDataFolder
		? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	ServerDataFolder->SetOptions(DataFolders);
	ServerDataFolder->SetSelectedKey(DataFolderKey);
	if (ServerDataFolderCurrent)
	{
		const FString ResolvedDir = AcResolveNativeDatDirectory(Server ? Server->DatFolderId : FString());
		FString CurrentName;
		if (!ResolvedDir.IsEmpty())
		{
			for (const FAcNativeDatFolder& Folder : ConfiguredFolders)
			{
				if (FPaths::IsSamePath(Folder.Directory, ResolvedDir) && !Folder.Name.IsEmpty())
				{
					CurrentName = Folder.Name;
					break;
				}
			}
			if (CurrentName.IsEmpty())
			{
				FString Trimmed = ResolvedDir;
				FPaths::RemoveDuplicateSlashes(Trimmed);
				while (Trimmed.EndsWith(TEXT("/")) || Trimmed.EndsWith(TEXT("\\")))
				{
					Trimmed.LeftChopInline(1, EAllowShrinking::No);
				}
				CurrentName = FPaths::GetCleanFilename(Trimmed);
			}
		}
		if (!CurrentName.IsEmpty())
		{
			ServerDataFolderCurrent->SetText(DataFolders.Num() <= 1
				? FText::Format(NSLOCTEXT("MattekarLobby", "ServerDataFolderCurrentOne",
					"Current folder: {0}. Add another folder in Mattekar Setup."), FText::FromString(CurrentName))
				: FText::Format(NSLOCTEXT("MattekarLobby", "ServerDataFolderCurrent",
					"Current folder: {0}"), FText::FromString(CurrentName)));
			ServerDataFolderCurrent->SetVisibility(ESlateVisibility::HitTestInvisible);
		}
		else if (DataFolders.Num() <= 1)
		{
			ServerDataFolderCurrent->SetText(NSLOCTEXT("MattekarLobby", "ServerDataFolderAddInSetup",
				"Add a game data folder in Mattekar Setup."));
			ServerDataFolderCurrent->SetVisibility(ESlateVisibility::HitTestInvisible);
		}
		else
		{
			ServerDataFolderCurrent->SetText(FText::GetEmpty());
			ServerDataFolderCurrent->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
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
	StopTurningFigure();
	if (Tabs && Tabs->GetSelectedIndex() != Index)
	{
		Tabs->SetSelectedIndex(Index);
	}
	if (Pages)
	{
		Pages->SetActiveWidgetIndex(Index);
	}
	ShowStagePage();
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

void UAcLobbyScreen::FocusControl(UWidget* Widget, EFocusCause Cause)
{
	if (!Widget || Widget->HasKeyboardFocus())
	{
		return;
	}
	if (const TSharedPtr<SWidget> Slate = Cause == EFocusCause::Navigation ? Widget->GetCachedWidget() : nullptr)
	{
		AcShellGamepad::FocusWidget(Slate.ToSharedRef());
	}
	else if (APlayerController* Player = GetOwningPlayer())
	{
		Widget->SetUserFocus(Player);
	}
	else
	{
		Widget->SetKeyboardFocus();
	}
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
	// The lists step in the order they show (A to Z), not the saved order.
	const TArray<int32> ServerOrder = AcLobbyServerOrder(State);
	auto RowOfServer = [&State, &ServerOrder](const FString& Id)
	{
		return ServerOrder.IndexOfByPredicate([&State, &Id](int32 Index) { return State.Servers[Index].Id == Id; });
	};
	switch (Page)
	{
	case EAcLobbyPage::Play:
	{
		if (ServerOrder.IsEmpty())
		{
			return false;
		}
		const int32 RowIndex = Step(RowOfServer(PlayServerId), ServerOrder.Num());
		PlayServerId = State.Servers[ServerOrder[RowIndex]].Id;
		Domain->SetLastSelection(PlayServerId, GetPlayAccountId());
		RefreshPlay();
		if (PlayRows.IsValidIndex(RowIndex))
		{
			AcCharacterScreenStyle::ScrollIntoView(*PlayList, *PlayRows[RowIndex], false);
		}
		return true;
	}
	case EAcLobbyPage::Browse:
	{
		// Steps through the rows as shown (searched, A to Z), not the community list's own order.
		if (BrowseView.IsEmpty())
		{
			return false;
		}
		const int32 RowIndex = Step(BrowseView.IndexOfByKey(BrowseIndex), BrowseView.Num());
		BrowseIndex = BrowseView[RowIndex];
		RefreshBrowse();
		if (BrowseRows.IsValidIndex(RowIndex))
		{
			AcCharacterScreenStyle::ScrollIntoView(*BrowseList, *BrowseRows[RowIndex], false);
		}
		return true;
	}
	case EAcLobbyPage::Servers:
		if (ServerOrder.IsEmpty())
		{
			return false;
		}
		LoadServerForm(State.Servers[ServerOrder[Step(RowOfServer(EditServerId), ServerOrder.Num())]].Id);
		RefreshServers();
		return true;
	case EAcLobbyPage::Accounts:
	{
		const TArray<int32> AccountOrder = AcLobbyAccountOrder(State);
		if (AccountOrder.IsEmpty())
		{
			return false;
		}
		const int32 Current = AccountOrder.IndexOfByPredicate(
			[this, &State](int32 Index) { return State.Accounts[Index].Id == EditAccountId; });
		LoadAccountForm(State.Accounts[AccountOrder[Step(Current, AccountOrder.Num())]].Id);
		RefreshAccounts();
		return true;
	}
	default:
		return false;
	}
}

FReply UAcLobbyScreen::NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	if (FolderWaitShown)
	{
		return HandleFolderWaitKey(InKeyEvent) ? FReply::Handled() : FReply::Unhandled();
	}
	if (HandlePadKey(InKeyEvent))
	{
		return FReply::Handled();
	}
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
		FocusPage(EFocusCause::Navigation);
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
	if (FolderWaitShown)
	{
		return Domain && Domain->CancelFolderWait();
	}
	if (ServerRemovePrompt && ServerRemovePrompt->Dismiss())
	{
		return true;
	}
	if (AccountRemovePrompt && AccountRemovePrompt->Dismiss())
	{
		return true;
	}
	// A search's first Escape empties it, as a kit Search field's does; the next leaves the page.
	if (Page == EAcLobbyPage::Browse && BrowseSearch && BrowseSearch->ClearSearch())
	{
		return true;
	}
	if (Page != EAcLobbyPage::Play)
	{
		bForceShowDataFolder = false;
		ShowPage(EAcLobbyPage::Play);
		FocusPage(EFocusCause::Navigation);
		return true;
	}
	if (Stage && bServerSaidExpanded)
	{
		bServerSaidExpanded = false;
		PresentStageStatus();
		FocusPage(EFocusCause::Navigation);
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
	if (Stage && TakePlayStep())
	{
		return;
	}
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

void UAcLobbyScreen::HandlePlayWebsite()
{
	if (const FAcLobbyServer* Server = Domain ? Domain->GetState().FindServer(PlayServerId) : nullptr)
	{
		AcWebLink::Open(Server->WebsiteUrl);
	}
}

void UAcLobbyScreen::HandlePlayDiscord()
{
	if (const FAcLobbyServer* Server = Domain ? Domain->GetState().FindServer(PlayServerId) : nullptr)
	{
		AcWebLink::Open(Server->DiscordUrl);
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
	const EAcLobbyPlayStep Step = GetPlayStep();
	const FString ServerId = Domain->AddDirectoryServer(BrowseIndex);
	if (!ServerId.IsEmpty())
	{
		PlayServerId = ServerId;
		Refresh();
		FinishPlayStep(Step);
	}
}

void UAcLobbyScreen::HandleBrowseWebsite()
{
	if (Domain && Domain->GetDirectory().IsValidIndex(BrowseIndex))
	{
		AcWebLink::Open(Domain->GetDirectory()[BrowseIndex].WebsiteUrl);
	}
}

void UAcLobbyScreen::HandleBrowseDiscord()
{
	if (Domain && Domain->GetDirectory().IsValidIndex(BrowseIndex))
	{
		AcWebLink::Open(Domain->GetDirectory()[BrowseIndex].DiscordUrl);
	}
}

void UAcLobbyScreen::HandleServersRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	bForceShowDataFolder = false;
	LoadServerForm(Payload.Text);
	RefreshServers();
}

void UAcLobbyScreen::HandleNewServer()
{
	bForceShowDataFolder = false;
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
	const EAcLobbyPlayStep Step = GetPlayStep();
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
	FinishPlayStep(Step);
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
	const EAcLobbyPlayStep Step = GetPlayStep();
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
	FinishPlayStep(Step);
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
	else if (Payload.Key == TEXT("ClearSearch") && BrowseSearch)
	{
		BrowseSearch->ClearSearch();
	}
}

void UAcLobbyScreen::HandleBrowseSearchChanged(const FText& Text)
{
	if (Domain)
	{
		RefreshBrowse();
		// The selection, kept where it still matches, stays in view: the details and actions are its.
		const int32 RowIndex = BrowseView.IndexOfByKey(BrowseIndex);
		if (BrowseRows.IsValidIndex(RowIndex))
		{
			AcCharacterScreenStyle::ScrollIntoView(*BrowseList, *BrowseRows[RowIndex], false);
		}
		else
		{
			BrowseList->ScrollToStart();
		}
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

void UAcLobbyScreen::HandlePrepareDatFolder()
{
	if (Domain)
	{
		Domain->PrepareDatFolder();
	}
}

void UAcLobbyScreen::HandleCheckForUpdates()
{
	if (Domain)
	{
		Domain->CheckForUpdates();
	}
}

void UAcLobbyScreen::HandleQuit()
{
	if (Domain)
	{
		Domain->RequestQuit();
	}
}
