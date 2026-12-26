#include "AcRetailJournalDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeReaderTypes.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcMapRetailLayout.h"
#include "AcJournalDomain.h"
#include "AcNotificationsDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailContracts.h"
#include "AcRetailJournal.h"
#include "AcRetailJournalLayout.h"
#include "AcRetailKeymap.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcServerFeatures.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/Char.h"
#include "Misc/Paths.h"
#include "ac_bridge_protocol.h"

#define LOCTEXT_NAMESPACE "MattekarRetailJournal"

namespace JournalLayout = AcRetailJournalLayout;
using AcRetailJournal::EBox;
using AcRetailJournal::FPage;

/** The Journal tab's edit boxes: their element, the page field they hold and their character limit. */
struct FAcRetailJournalBox
{
	uint32 ElementId = 0;
	EBox Box = EBox::Label;
	int32 Limit = 0;
};

static const FAcRetailJournalBox GAcRetailJournalBoxes[] = {
	{JournalLayout::LabelBox, EBox::Label, AcRetailJournal::LabelLimit},
	{JournalLayout::TitleBox, EBox::Title, AcRetailJournal::TitleLimit},
	{JournalLayout::NotesBox, EBox::Notes, AcRetailJournal::NotesLimit},
	{JournalLayout::DaysBox, EBox::Days, AcRetailJournal::TimerBoxLimit},
	{JournalLayout::HoursBox, EBox::Hours, AcRetailJournal::TimerBoxLimit},
	{JournalLayout::MinutesBox, EBox::Minutes, AcRetailJournal::TimerBoxLimit},
};

static const FAcRetailJournalBox* FindJournalBox(uint32 ElementId)
{
	for (const FAcRetailJournalBox& Box : GAcRetailJournalBoxes)
	{
		if (Box.ElementId == ElementId)
		{
			return &Box;
		}
	}
	return nullptr;
}

static bool IsTimerBox(uint32 ElementId)
{
	return ElementId == JournalLayout::DaysBox || ElementId == JournalLayout::HoursBox ||
		ElementId == JournalLayout::MinutesBox;
}

UAcRetailJournalDomain::UAcRetailJournalDomain()
	: Journal(MakePimpl<AcRetailJournal::FJournal>())
	, Contracts(MakePimpl<AcRetailContracts::FPage>())
{
}

void UAcRetailJournalDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
}

void UAcRetailJournalDomain::Deinitialize()
{
	EndLogin();
	Release();
	Surface = nullptr;
	Subsystem = nullptr;
}

void UAcRetailJournalDomain::OnBridgeLost()
{
	EndLogin();
	Release();
}

void UAcRetailJournalDomain::SetOpen(bool bInOpen)
{
	bOpen = bInOpen;
}

void UAcRetailJournalDomain::OpenTab(int32 InTab)
{
	SetOpen(true);
	if (InTab != INDEX_NONE)
	{
		SwitchTab(InTab == 0 ? ETab::Contracts : InTab == 2 ? ETab::PageList : ETab::Journal);
	}
}

void UAcRetailJournalDomain::Release()
{
	EndEdit();
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Surface)
	{
		if (Host)
		{
			// View and session changes release directly so they do not reopen a covered page.
			Host->ReleaseWindow(*Surface);
		}
		Surface->Bind(nullptr);
	}
	Window.Reset();
	WindowAppearance.Reset();
}

void UAcRetailJournalDomain::EndLogin()
{
	// The page hides with the login: retail saves as it does.
	HideTabs();
	FilePath.Empty();
	LoadedPlayer = 0u;
	bOpen = false;
	Tab = ETab::Contracts;
	ContractSequence = 0u;
	Contracts->Reset();
	SearchText.Empty();
	RowFilter.Empty();
	RowPages.Reset();
	SelectedRow = INDEX_NONE;
	SortColumn = 0;
	bSortReverse = false;
	LastRowPress = INDEX_NONE;
}

void UAcRetailJournalDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	// Retail reads the file once a login.
	if (!Ctx.bInWorld || (LoadedPlayer != 0u && LoadedPlayer != Ctx.PlayerGuid))
	{
		EndLogin();
	}
	ReadFrame(Ctx);
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Legacy && Host && Host->IsHosting() && Ctx.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Appearance)
	{
		// Leaving Original View hides the page (and saves); it keeps its open state for the next time.
		HideTabs();
		if (Window || (Surface && Host && Host->IsHosted(*Surface)))
		{
			Release();
		}
		return;
	}
	EnsureLoaded(*Host, Ctx.PlayerGuid);
	ReadContracts(Ctx);
	if (!bOpen || LoadedPlayer == 0u)
	{
		HideTabs();
		EndEdit();
		if (Surface)
		{
			Host->ReleasePanelPage(*Surface);
		}
		return;
	}
	if (!Window || WindowAppearance.Pin() != Appearance)
	{
		Release();
		Window = Appearance->CreateRetailWindowTab(JournalLayout::LayoutId, JournalLayout::RootKey, {});
		WindowAppearance = Appearance;
		if (!Window)
		{
			return;
		}
		Window->RegisterTabButton(JournalLayout::ContractsTab);
		Window->RegisterTabButton(JournalLayout::JournalTab);
		Window->RegisterTabButton(JournalLayout::PageListTab);
		HideUnsupportedTab();
		ShowPage();
	}
	UWorld* World = Subsystem->GetWorld();
	UAcRetailWindowSurface* PageSurface = World ? EnsureSurface(*World) : nullptr;
	if (!PageSurface)
	{
		return;
	}
	PageSurface->Bind(Window);
	ShowOpenTab();
	Refresh();
	PageSurface->Present();
	// The panels window shows this page; another page opened over it closes it, as gmPanelUI's one page at a time.
	const TWeakObjectPtr<UAcRetailJournalDomain> Weak(this);
	FAcRetailPanelPageActions Actions;
	Actions.Close = [Weak]()
	{
		if (UAcRetailJournalDomain* Domain = Weak.Get())
		{
			Domain->SetOpen(false);
		}
	};
	Actions.Reopen = [Weak]()
	{
		if (UAcRetailJournalDomain* Domain = Weak.Get())
		{
			Domain->SetOpen(true);
		}
	};
	Host->HostPanelPage(*PageSurface, Window, MoveTemp(Actions));
}

void UAcRetailJournalDomain::ReadFrame(const FAcFrameContextV2& Ctx)
{
	// The timers run on the frame's synchronised game time: the client's Timer::cur_time from the bridge, or the native
	// session's own clock.
	const AcLighting* Lighting = Ctx.Frame ? &Ctx.Frame->header.lighting : nullptr;
	if (Lighting && (Lighting->flags & AC_LIGHTING_STATE_VALID) != 0u && FMath::IsFinite(Lighting->game_time))
	{
		GameTime = Lighting->game_time;
	}
	// InqPlayerCoords: the bridge's map snapshot (the client's own query) for this epoch and player; the native session
	// gives the land cell's coordinates, and fails off the landscape.
	PlayerCoordinates.Reset();
	if (!Ctx.bInWorld || Ctx.PlayerGuid == 0u || !Ctx.Reader)
	{
		return;
	}
	if (!Ctx.Reader->IsNative())
	{
		FAcMapPlayerState State;
		if (Ctx.Reader->ReadMapPlayer(State) && State.bSnapshotValid && State.BridgeEpoch == Ctx.BridgeEpoch &&
			State.PlayerIid == Ctx.PlayerGuid && State.bCoordinateQueryValid)
		{
			PlayerCoordinates = FVector2D(State.CoordinateEastWest, State.CoordinateNorthSouth);
		}
		return;
	}
	const TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> WorldContext =
		Ctx.PresentationProvider.GetWorldPresentationContext();
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	if (WorldContext && WorldContext->bHavePlayerLandblock &&
		AcMapRetail::FindLandCellCoordinates(WorldContext->PlayerCellId, EastWest, NorthSouth))
	{
		PlayerCoordinates = FVector2D(EastWest, NorthSouth);
	}
}

void UAcRetailJournalDomain::EnsureLoaded(const UAcRetailUiDomain& Host, uint32 PlayerId)
{
	if (LoadedPlayer != 0u)
	{
		return;
	}
	FString World;
	FString Character;
	if (!Host.FindPlayerFileNames(PlayerId, World, Character))
	{
		return;
	}
	// The client's preferences folder: Documents\Asheron's Call, Documents as the shell's known folder resolves it.
	LoadNamedPages(AcRetailKeymap::KeymapDirectory(), World, Character, PlayerId);
}

void UAcRetailJournalDomain::LoadNamedPages(const FString& Directory, const FString& World, const FString& Character,
	uint32 PlayerId)
{
	FString Path;
	if (!AcRetailJournal::MakeFilePath(Directory, World, Character, Path))
	{
		// A name that cannot stand in the file's name reads and writes nothing this login.
		UE_LOG(LogAcUi, Warning, TEXT("Retail journal: no file for world '%s' and character '%s'; this login's pages are not saved."),
			*World, *Character);
		Journal->Reset({});
		FilePath.Empty();
		LoadedPlayer = PlayerId;
		return;
	}
	LoadPages(Path, PlayerId);
}

void UAcRetailJournalDomain::LoadPages(const FString& Path, uint32 PlayerId)
{
	TArray<FPage> Pages;
	FilePath = Path;
	switch (AcRetailJournal::LoadFile(Path, Pages))
	{
	case AcRetailJournal::ELoadResult::NoNewPage:
		Pages.Reset();
		if (UAcNotificationsDomain* Notifications = Subsystem ? Subsystem->GetDomain<UAcNotificationsDomain>() : nullptr)
		{
			Notifications->Post(LOCTEXT("ProblemLoading", "Problem loading journal: Your journal file does not create a new page!"),
				EAcNotificationSeverity::Warning);
		}
		break;
	case AcRetailJournal::ELoadResult::Unreadable:
		// Retail would start afresh and write over it; a file that is there but cannot be read now is left alone.
		UE_LOG(LogAcUi, Warning, TEXT("Retail journal: '%s' could not be read; this session's pages are not saved."), *Path);
		FilePath.Empty();
		break;
	default:
		break;
	}
	Journal->Reset(MoveTemp(Pages));
	LoadedPlayer = PlayerId;
}

void UAcRetailJournalDomain::SaveFile()
{
	if (LoadedPlayer == 0u || FilePath.IsEmpty())
	{
		return;
	}
	if (!AcRetailJournal::SaveFile(FilePath, Journal->GetPages()))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Retail journal: '%s' could not be written."), *FilePath);
	}
}

void UAcRetailJournalDomain::ApplyVisibility(bool bContractsShow, bool bJournalShows, bool bPageListShows)
{
	if (bContractsShow != bContractsShown)
	{
		// The Contracts tab shows: its list rebuilt from the trackers and sorted (OnVisibilityChanged).
		bContractsShown = bContractsShow;
		if (bContractsShow)
		{
			if (!Contracts->HasTable())
			{
				Contracts->SetTable(AcRetailContracts::FindTable());
			}
			Contracts->Rebuild(GameTime.Get(0.0));
		}
	}
	if (bJournalShows != bJournalShown)
	{
		// The Journal tab's page shows or hides: the open page saved and the file written, each time.
		bJournalShown = bJournalShows;
		if (!bJournalShows && EditBox != JournalLayout::SearchBox)
		{
			EndEdit();
		}
		if (LoadedPlayer != 0u)
		{
			Journal->SaveThisPage();
			SaveFile();
		}
	}
	if (bPageListShows != bPageListShown)
	{
		// The Page List shows: its rows rebuilt (filtered when the box has text) and sorted.
		bPageListShown = bPageListShows;
		if (bPageListShows)
		{
			RebuildRows(!SearchText.IsEmpty());
		}
		else if (EditBox == JournalLayout::SearchBox)
		{
			EndEdit();
		}
	}
}

UAcRetailWindowSurface* UAcRetailJournalDomain::EnsureSurface(UWorld& World)
{
	if (Surface)
	{
		return Surface;
	}
	Surface = CreateWidget<UAcRetailWindowSurface>(&World, UAcRetailWindowSurface::StaticClass());
	if (!Surface)
	{
		return nullptr;
	}
	const TWeakObjectPtr<UAcRetailJournalDomain> Weak(this);
	Surface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailJournalDomain* Domain = Weak.Get())
		{
			Domain->HandleButton(ElementId);
		}
	};
	Surface->OnSlotPressed = [Weak](uint32 ListId, int32 Index)
	{
		UAcRetailJournalDomain* Domain = Weak.Get();
		if (Domain && ListId == JournalLayout::PageList)
		{
			Domain->PressRow(Index, FPlatformTime::Seconds());
		}
		else if (Domain && ListId == JournalLayout::ContractList)
		{
			// One press selects the row and fills the detail; a second does nothing more (retail ignores double-clicks).
			Domain->Contracts->Select(Index, Domain->GameTime.Get(0.0));
		}
	};
	Surface->OnEditPressed = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailJournalDomain* Domain = Weak.Get();
		return Domain && Domain->BeginEdit(Pixel);
	};
	Surface->OnEditCharacter = [Weak](TCHAR Character)
	{
		UAcRetailJournalDomain* Domain = Weak.Get();
		return Domain && Domain->HandleCharacter(Character);
	};
	Surface->OnEditKey = [Weak](const FKeyEvent& Event)
	{
		UAcRetailJournalDomain* Domain = Weak.Get();
		return Domain && Domain->HandleEditKey(Event);
	};
	Surface->OnEditFocusLost = [Weak]()
	{
		if (UAcRetailJournalDomain* Domain = Weak.Get())
		{
			Domain->EndEdit();
		}
	};
	return Surface;
}

void UAcRetailJournalDomain::ShowPage()
{
	Window->SetVisible(JournalLayout::RootKey, true);
}

void UAcRetailJournalDomain::Refresh()
{
	// The tab panel: the open tab's page shows and its tab takes state 0x0C, the others 0x0B.
	struct FTabElements
	{
		ETab Tab;
		uint32 Button;
		uint32 Page;
	};
	const FTabElements Tabs[] = {
		{ETab::Contracts, JournalLayout::ContractsTab, JournalLayout::ContractsPage},
		{ETab::Journal, JournalLayout::JournalTab, JournalLayout::JournalPage},
		{ETab::PageList, JournalLayout::PageListTab, JournalLayout::PageListPage},
	};
	for (const FTabElements& Entry : Tabs)
	{
		const bool bShown = Entry.Tab == Tab;
		Window->SetVisible(Entry.Page, bShown);
		Window->SetState(Entry.Button, bShown ? JournalLayout::TabOpenState : JournalLayout::TabClosedState);
	}
	switch (Tab)
	{
	case ETab::Contracts:
		RefreshContracts();
		break;
	case ETab::Journal:
		RefreshJournal();
		break;
	case ETab::PageList:
		RefreshPageList();
		break;
	}
}

void UAcRetailJournalDomain::RefreshContracts()
{
	// Every half second while shown, the rows' statuses and the detail tick (the repeat and Timed countdowns).
	Contracts->Tick(GameTime.Get(0.0));
	const TArray<AcRetailContracts::FRow>& Rows = Contracts->GetRows();
	TArray<FAcRetailListRow> ListRows;
	ListRows.Reserve(Rows.Num());
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		FAcRetailListRow& Row = ListRows.AddDefaulted_GetRef();
		Row.TemplateKey = JournalLayout::ContractRowTemplate;
		if (Index == Contracts->GetSelected())
		{
			Row.State = JournalLayout::RowSelectedState;
		}
		Row.Fields.Add({JournalLayout::ContractRowName, Rows[Index].Name});
		Row.Fields.Add({JournalLayout::ContractRowStatus, Contracts->GetShownStatus(Index)});
	}
	Window->SetLayoutList(JournalLayout::ContractList, JournalLayout::ContractsLayoutId, ListRows,
		Contracts->GetSelected());
	for (const TPair<uint32, FString>& Text : Contracts->GetDetail())
	{
		if (Text.Key == JournalLayout::ContractNotes)
		{
			Window->SetWrappedText(Text.Key, Text.Value);
		}
		else
		{
			Window->SetText(Text.Key, Text.Value);
		}
	}
}

void UAcRetailJournalDomain::ReadContracts(const FAcFrameContextV2& Ctx)
{
	// The trackers as the client's table has them: its notices rebuild the list even while the tab is hidden.
	FAcJournalSnapshotState Snapshot;
	if (!Ctx.bInWorld || !Ctx.Reader || !Ctx.Reader->ReadJournal(ContractSequence, Snapshot))
	{
		return;
	}
	// Retail lists whatever the player's table holds, so a native list still waiting on the login's table shows the
	// updates seen so far: completeness does not gate the rows.
	const bool bPlayers = Snapshot.bValid && Snapshot.PlayerIid == Ctx.PlayerGuid;
	if (!Contracts->HasTable())
	{
		Contracts->SetTable(AcRetailContracts::FindTable());
	}
	Contracts->SetTrackers(bPlayers ? MoveTemp(Snapshot.Contracts) : TArray<FAcJournalContractState>(),
		GameTime.Get(0.0));
}

void UAcRetailJournalDomain::AbandonSelectedContract()
{
	// No question and no local removal: the server's tracker update takes the row away.
	const uint32 ContractId = Contracts->GetSelectedContractId();
	if (ContractId == 0u)
	{
		return;
	}
	if (AbandonSink)
	{
		AbandonSink(ContractId);
	}
	else if (UAcJournalDomain* JournalDomain = Subsystem ? Subsystem->GetDomain<UAcJournalDomain>() : nullptr)
	{
		JournalDomain->AbandonContract(ContractId);
	}
}

void UAcRetailJournalDomain::RefreshJournal()
{
	const FPage& Info = Journal->GetInfo();
	for (const FAcRetailJournalBox& Box : GAcRetailJournalBoxes)
	{
		if (Box.Box == EBox::Notes)
		{
			Window->SetWrappedText(Box.ElementId, Journal->GetBox(Box.Box));
		}
		else
		{
			Window->SetText(Box.ElementId, Journal->GetBox(Box.Box));
		}
	}
	Window->SetText(JournalLayout::PageNumberLabel, AcRetailJournal::FormatPageNumber(Info.PageNumber));
	Window->SetText(JournalLayout::LocationText, AcRetailJournal::FormatLocation(Info));
	// A running timer shows its countdown over the three boxes, which hide with their labels; a stopped one the reverse.
	const bool bRunning = Info.bTimerRunning;
	for (const uint32 ElementId : {JournalLayout::DaysBox, JournalLayout::DaysLabel, JournalLayout::HoursBox,
		JournalLayout::HoursLabel, JournalLayout::MinutesBox, JournalLayout::MinutesLabel})
	{
		Window->SetVisible(ElementId, !bRunning);
	}
	Window->SetVisible(JournalLayout::TimerText, bRunning);
	Window->SetText(JournalLayout::TimerText,
		bRunning ? AcRetailJournal::FormatTimer(true, Info.TimerEnd, GameTime.Get(0.0)) : FString());
	Window->SetText(JournalLayout::TimerButton, bRunning ? TEXT("Reset") : TEXT("Start"));
	if (bRunning && IsTimerBox(EditBox))
	{
		EndEdit();
	}
	const bool bCaretOn = EditBox != 0u && FMath::Fmod(FPlatformTime::Seconds() - LastEditSeconds, 1.0) < 0.5;
	for (const FAcRetailJournalBox& Box : GAcRetailJournalBoxes)
	{
		Window->SetTextCaret(Box.ElementId, bCaretOn && Box.ElementId == EditBox ? TOptional<int32>(Caret) : TOptional<int32>());
	}
}

void UAcRetailJournalDomain::RefreshPageList()
{
	const TArray<FPage>& Pages = Journal->GetPages();
	const double Now = GameTime.Get(0.0);
	TArray<FAcRetailListRow> Rows;
	Rows.Reserve(RowPages.Num());
	for (int32 Index = 0; Index < RowPages.Num(); ++Index)
	{
		const FPage* Page = Pages.IsValidIndex(RowPages[Index] - 1) ? &Pages[RowPages[Index] - 1] : nullptr;
		FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
		Row.TemplateKey = JournalLayout::RowTemplate;
		if (Index == SelectedRow)
		{
			Row.State = JournalLayout::RowSelectedState;
		}
		Row.Fields.Add({JournalLayout::RowNumber, FString::Printf(TEXT("%d"), RowPages[Index])});
		Row.Fields.Add({JournalLayout::RowTitle, Page ? Page->Title : FString()});
		Row.Fields.Add({JournalLayout::RowTimer,
			Page ? AcRetailJournal::FormatTimer(Page->bTimerRunning, Page->TimerEnd, Now) : FString()});
		Row.Fields.Add({JournalLayout::RowLabel, Page ? Page->Label : FString()});
	}
	Window->SetLayoutList(JournalLayout::PageList, JournalLayout::PageListLayoutId, Rows, SelectedRow);
	Window->SetText(JournalLayout::SearchBox, SearchText);
	const bool bCaretOn = EditBox == JournalLayout::SearchBox &&
		FMath::Fmod(FPlatformTime::Seconds() - LastEditSeconds, 1.0) < 0.5;
	Window->SetTextCaret(JournalLayout::SearchBox, bCaretOn ? TOptional<int32>(Caret) : TOptional<int32>());
}

void UAcRetailJournalDomain::HideUnsupportedTab()
{
	if (AcServerFeatures::IsSupported(Subsystem, AcCore::EServerFeature::Contracts))
	{
		return;
	}
	// Contracts is the first tab: the two after it each move up one place.
	FIntRect ContractsBox(0, 0, 0, 0);
	FIntRect JournalBox(0, 0, 0, 0);
	if (Window->FindElementRect(JournalLayout::ContractsTab, ContractsBox) &&
		Window->FindElementRect(JournalLayout::JournalTab, JournalBox))
	{
		Window->MoveElementTo(JournalLayout::JournalTab, ContractsBox.Min);
		Window->MoveElementTo(JournalLayout::PageListTab, JournalBox.Min);
	}
	Window->SetVisible(JournalLayout::ContractsTab, false);
	SwitchTab(ETab::Journal);
}

void UAcRetailJournalDomain::SwitchTab(ETab InTab)
{
	if (InTab == ETab::Contracts && !AcServerFeatures::IsSupported(Subsystem, AcCore::EServerFeature::Contracts))
	{
		InTab = ETab::Journal;
	}
	if (InTab == Tab)
	{
		return;
	}
	EndEdit();
	Tab = InTab;
	// A shown page switches at once: the Journal tab saves as it hides, the Page List and Contracts rebuild as they show.
	if (bContractsShown || bJournalShown || bPageListShown)
	{
		ShowOpenTab();
	}
}

void UAcRetailJournalDomain::HandleButton(uint32 ElementId)
{
	if (ElementId == JournalLayout::CloseButton)
	{
		SetOpen(false);
		return;
	}
	if (ElementId == JournalLayout::ContractsTab || ElementId == JournalLayout::JournalTab ||
		ElementId == JournalLayout::PageListTab)
	{
		SwitchTab(ElementId == JournalLayout::ContractsTab ? ETab::Contracts
			: ElementId == JournalLayout::PageListTab ? ETab::PageList : ETab::Journal);
		return;
	}
	if (Tab == ETab::Contracts)
	{
		// gmContractsUI: a header sorts (again, the other way), Abandon goes at once.
		const double Now = GameTime.Get(0.0);
		switch (ElementId)
		{
		case JournalLayout::ContractNameSortButton:
			Contracts->ClickSort(AcRetailContracts::ESort::Name, Now);
			break;
		case JournalLayout::ContractStatusSortButton:
			Contracts->ClickSort(AcRetailContracts::ESort::Status, Now);
			break;
		case JournalLayout::ContractAbandonButton:
			AbandonSelectedContract();
			break;
		default:
			break;
		}
		return;
	}
	if (Tab == ETab::Journal)
	{
		// gmJournalUI: every navigation saves the open page first.
		switch (ElementId)
		{
		case JournalLayout::PreviousButton:
			Journal->Previous();
			break;
		case JournalLayout::NextButton:
			Journal->Next();
			break;
		case JournalLayout::FirstButton:
			Journal->First();
			break;
		case JournalLayout::LastButton:
			Journal->Last();
			break;
		case JournalLayout::NewButton:
			Journal->New();
			break;
		case JournalLayout::RecordButton:
			Journal->RecordLocation(PlayerCoordinates.IsSet(), PlayerCoordinates.Get(FVector2D::ZeroVector).X,
				PlayerCoordinates.Get(FVector2D::ZeroVector).Y);
			break;
		case JournalLayout::TimerButton:
			// Start needs the clock; Reset does not.
			if (GameTime.IsSet() || Journal->GetInfo().bTimerRunning)
			{
				Journal->ToggleTimer(GameTime.Get(0.0));
			}
			break;
		default:
			break;
		}
		return;
	}
	// gmPageListUI.
	switch (ElementId)
	{
	case JournalLayout::NumberSortButton:
		ClickSort(static_cast<uint8>(AcRetailJournal::ESort::Number));
		break;
	case JournalLayout::TitleSortButton:
		ClickSort(static_cast<uint8>(AcRetailJournal::ESort::Title));
		break;
	case JournalLayout::LabelSortButton:
		ClickSort(static_cast<uint8>(AcRetailJournal::ESort::Label));
		break;
	case JournalLayout::TimerSortButton:
		ClickSort(static_cast<uint8>(AcRetailJournal::ESort::Timer));
		break;
	case JournalLayout::SearchButton:
		RebuildRows(true);
		break;
	case JournalLayout::ResetButton:
		SearchText.Empty();
		RebuildRows(false);
		break;
	case JournalLayout::DeleteButton:
		// No question: the selected row's page goes at once, and every page is listed again (the box keeps its text).
		if (RowPages.IsValidIndex(SelectedRow))
		{
			Journal->DeletePage(RowPages[SelectedRow]);
			RebuildRows(false);
		}
		break;
	default:
		break;
	}
}

void UAcRetailJournalDomain::ClickSort(uint8 Column)
{
	// The active column again flips the order; a new column starts ascending.
	if (Column == SortColumn)
	{
		bSortReverse = !bSortReverse;
	}
	else
	{
		SortColumn = Column;
		bSortReverse = false;
	}
	Sort();
}

void UAcRetailJournalDomain::RebuildRows(bool bFiltered)
{
	RowFilter = bFiltered ? SearchText : FString();
	Sort();
}

void UAcRetailJournalDomain::Sort()
{
	RowPages = AcRetailJournal::ListPages(Journal->GetPages(), RowFilter, static_cast<AcRetailJournal::ESort>(SortColumn),
		bSortReverse);
	SelectedRow = INDEX_NONE;
	LastRowPress = INDEX_NONE;
}

void UAcRetailJournalDomain::PressRow(int32 Index, double Now)
{
	if (!RowPages.IsValidIndex(Index))
	{
		return;
	}
	EndEdit();
	SelectedRow = Index;
	// CheckForDoubleClick: the same row pressed again within a second opens its page on the Journal tab, without a save
	// (the Journal saved as it hid).
	if (Index == LastRowPress && Now - LastRowPressSeconds <= JournalLayout::DoubleClickSeconds)
	{
		LastRowPress = INDEX_NONE;
		Journal->GotoPage(RowPages[Index]);
		SwitchTab(ETab::Journal);
		return;
	}
	LastRowPress = Index;
	LastRowPressSeconds = Now;
}

bool UAcRetailJournalDomain::BeginEdit(const FIntPoint& Pixel)
{
	if (!Window)
	{
		return false;
	}
	uint32 Hit = 0u;
	FIntRect Rect;
	if (Tab == ETab::PageList)
	{
		if (Window->FindElementRect(JournalLayout::SearchBox, Rect) && Rect.Contains(Pixel))
		{
			Hit = JournalLayout::SearchBox;
		}
	}
	else if (Tab == ETab::Journal)
	{
		// Hidden boxes (the timer's while it runs) have no rectangle.
		for (const FAcRetailJournalBox& Box : GAcRetailJournalBoxes)
		{
			if (Window->FindElementRect(Box.ElementId, Rect) && Rect.Contains(Pixel))
			{
				Hit = Box.ElementId;
				break;
			}
		}
	}
	if (Hit != EditBox)
	{
		EndEdit();
	}
	if (Hit == 0u)
	{
		return false;
	}
	EditBox = Hit;
	const int32 Length = GetEditText().Len();
	Caret = Hit == JournalLayout::NotesBox ? Window->FindWrappedTextCaretAt(Hit, Pixel).Get(Length) : Length;
	Caret = FMath::Clamp(Caret, 0, Length);
	LastEditSeconds = FPlatformTime::Seconds();
	if (Surface)
	{
		Surface->BeginKeyboardEdit();
	}
	return true;
}

void UAcRetailJournalDomain::EndEdit()
{
	if (EditBox == 0u)
	{
		return;
	}
	if (Window)
	{
		Window->SetTextCaret(EditBox, {});
	}
	EditBox = 0u;
	if (Surface)
	{
		Surface->EndKeyboardEdit();
	}
}

const FString& UAcRetailJournalDomain::GetEditText() const
{
	if (const FAcRetailJournalBox* Box = FindJournalBox(EditBox))
	{
		return Journal->GetBox(Box->Box);
	}
	return SearchText;
}

void UAcRetailJournalDomain::SetEditText(const FString& Text)
{
	if (const FAcRetailJournalBox* Box = FindJournalBox(EditBox))
	{
		Journal->SetBox(Box->Box, Text);
	}
	else if (EditBox == JournalLayout::SearchBox)
	{
		SearchText = Text;
	}
}

int32 UAcRetailJournalDomain::GetEditLimit() const
{
	const FAcRetailJournalBox* Box = FindJournalBox(EditBox);
	return Box ? Box->Limit : AcRetailJournal::SearchLimit;
}

bool UAcRetailJournalDomain::HandleCharacter(TCHAR Character)
{
	if (EditBox == 0u)
	{
		return false;
	}
	// Enter's newline goes only into the notes; the timer boxes take digits.
	const bool bNewLine = Character == TEXT('\n');
	if (bNewLine ? EditBox == JournalLayout::NotesBox : !FChar::IsControl(Character))
	{
		if (!IsTimerBox(EditBox) || FChar::IsDigit(Character))
		{
			ReplaceText(Caret, 0, FString::Chr(Character));
		}
	}
	return true;
}

static int32 JournalLineStart(const FString& Text, int32 Position)
{
	while (Position > 0 && Text[Position - 1] != TEXT('\n'))
	{
		--Position;
	}
	return Position;
}

static int32 JournalLineEnd(const FString& Text, int32 Position)
{
	while (Position < Text.Len() && Text[Position] != TEXT('\n'))
	{
		++Position;
	}
	return Position;
}

bool UAcRetailJournalDomain::HandleEditKey(const FKeyEvent& Event)
{
	if (EditBox == 0u)
	{
		return false;
	}
	const bool bNotes = EditBox == JournalLayout::NotesBox;
	const FString Text = GetEditText();
	const int32 Length = Text.Len();
	const FKey Key = Event.GetKey();
	const auto MoveCaret = [this, Length](int32 Position)
	{
		Caret = FMath::Clamp(Position, 0, Length);
		LastEditSeconds = FPlatformTime::Seconds();
	};
	if (Key == EKeys::Escape || (Key == EKeys::Enter && !bNotes))
	{
		EndEdit();
	}
	else if (Event.IsControlDown() && Key == EKeys::V)
	{
		FString Paste;
		FPlatformApplicationMisc::ClipboardPaste(Paste);
		Paste.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
		Paste.ReplaceInline(TEXT("\r"), TEXT("\n"));
		FString Accepted;
		for (const TCHAR Character : Paste)
		{
			const bool bTaken = Character == TEXT('\n') ? bNotes : !FChar::IsControl(Character);
			if (bTaken && (!IsTimerBox(EditBox) || FChar::IsDigit(Character)))
			{
				Accepted.AppendChar(Character);
			}
		}
		ReplaceText(Caret, 0, Accepted);
	}
	else if (Key == EKeys::Enter)
	{
		HandleCharacter(TEXT('\n'));
	}
	else if (Key == EKeys::BackSpace && Caret > 0)
	{
		ReplaceText(Caret - 1, 1, FString());
	}
	else if (Key == EKeys::Delete && Caret < Length)
	{
		ReplaceText(Caret, 1, FString());
	}
	else if (Key == EKeys::Left || Key == EKeys::Right)
	{
		MoveCaret(Caret + (Key == EKeys::Left ? -1 : 1));
	}
	else if (Key == EKeys::Home || Key == EKeys::End)
	{
		const bool bHome = Key == EKeys::Home;
		MoveCaret(!bNotes || Event.IsControlDown() ? (bHome ? 0 : Length)
			: (bHome ? JournalLineStart(Text, Caret) : JournalLineEnd(Text, Caret)));
	}
	else if (bNotes && (Key == EKeys::Up || Key == EKeys::Down) && Window)
	{
		// Up and down move over the lines as the notes draw them wrapped, keeping the caret's place along the line (the
		// window wrapping the text as it now is).
		Window->SetWrappedText(EditBox, Text);
		if (const TOptional<int32> Moved = Window->MoveWrappedTextCaret(EditBox, Caret, Key == EKeys::Up ? -1 : 1))
		{
			MoveCaret(*Moved);
		}
	}
	return true;
}

void UAcRetailJournalDomain::ReplaceText(int32 Start, int32 Count, const FString& Insertion)
{
	// The box's character limit, as its max_chars keeps it.
	const FString Text = GetEditText();
	const int32 Retained = Text.Len() - Count;
	const FString Inserted = Insertion.Left(FMath::Max(0, GetEditLimit() - Retained));
	SetEditText(Text.Left(Start) + Inserted + Text.Mid(Start + Count));
	Caret = Start + Inserted.Len();
	LastEditSeconds = FPlatformTime::Seconds();
}

#undef LOCTEXT_NAMESPACE
