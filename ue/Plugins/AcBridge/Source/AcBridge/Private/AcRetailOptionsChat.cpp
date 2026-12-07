#include "AcRetailOptionsChat.h"

#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcUiInventoryModel.h"
#include "HAL/PlatformTime.h"

// The page's headings and the opacity sliders' end labels are in the Options table; the filter rows' and the sliders'
// labels and tooltips are in the chat options table.
static constexpr uint32 ChatPageOptionStrings = 0x23000003u;
static constexpr uint32 ChatPageFilterStrings = 0x2300000Du;
static constexpr uint32 ChatPageGeneralHeading = 0x0597580Eu;
static constexpr uint32 ChatPageWindowHeadings[AcOptionsChat::WindowCount] = {
	0x011F3E2Eu, 0x0DC3B9FEu, 0x0DC3B8FEu, 0x0DC3B7FEu, 0x0DC3B6FEu};
static constexpr uint32 ChatPageTransparent = 0x0C22EB24u;
static constexpr uint32 ChatPageOpaque = 0x0478FAD5u;
static constexpr uint32 ChatPageRestingLabel = 0x0BB249E9u;
static constexpr uint32 ChatPageRestingTooltip = 0x0E688803u;
static constexpr uint32 ChatPageActiveLabel = 0x0CE74559u;
static constexpr uint32 ChatPageActiveTooltip = 0x053DD8C3u;
static constexpr uint32 ChatPageMainChat = 0x08u;
// A window id whose saved filter is absent routes every text type to the main chat (AcChatRetail::SelectsFilteredText).
static constexpr uint64 ChatPageAllText = MAX_uint64;

namespace
{
	struct FFilterRowStrings
	{
		uint32 Label = 0;
		uint32 Tooltip = 0;
	};
}

// In AcCore::GetUiChatFilterRows' order: Gameplay, Combat, Magic, Area, Tells, Allegiance, Fellowship, General, Trade,
// LFG, Roleplay, Society, Errors.
static constexpr FFilterRowStrings ChatPageFilterRowStrings[] = {
	{0x0B6D1BD9u, 0x0D657D23u},
	{0x092969E4u, 0x0E113A03u},
	{0x06ABA8E3u, 0x0EF91613u},
	{0x07CFBE78u, 0x07BF5773u},
	{0x06E27823u, 0x02FD8B13u},
	{0x0AB5B4E5u, 0x0E18F7D3u},
	{0x0407DA80u, 0x0823D133u},
	{0x0571DEECu, 0x0F54B173u},
	{0x06E352B5u, 0x0BDD99B3u},
	{0x0516A877u, 0x07A2C613u},
	{0x097D1C99u, 0x09847D53u},
	{0x028CEA59u, 0x05DB6233u},
	{0x06944E72u, 0x072AE873u},
};

static const FName ChatPageRestingRow(TEXT("ChatRestingOpacity"));
static const FName ChatPageActiveRow(TEXT("ChatActiveOpacity"));

static FName ChatPageFilterRow(int32 WindowIndex)
{
	return FName(TEXT("ChatFilter"), WindowIndex + 1);
}

bool FAcRetailChatOptionValues::operator==(const FAcRetailChatOptionValues& Other) const
{
	for (int32 Index = 0; Index < AcOptionsChat::WindowCount; ++Index)
	{
		if (Filters[Index] != Other.Filters[Index])
		{
			return false;
		}
	}
	return Opacity.Resting == Other.Opacity.Resting && Opacity.Active == Other.Opacity.Active;
}

FAcRetailChatOptionValues FAcRetailChatOptionValues::FromGameplayOptions(
	const AcCore::FPlayerDescriptionGameplayOptions* Options)
{
	FAcRetailChatOptionValues Values;
	for (int32 Index = 0; Index < AcOptionsChat::WindowCount; ++Index)
	{
		const uint32 WindowId = AcOptionsChat::WindowIds[Index];
		const std::optional<uint64_t> Saved =
			Options ? AcCore::FindUiWindowOptions(*Options, WindowId).ChatTextFilter : std::nullopt;
		Values.Filters[Index] = Saved ? *Saved : (WindowId == ChatPageMainChat ? ChatPageAllText : AcCore::GetUiChatFilterDefault(WindowId));
	}
	Values.Opacity = AcCore::ApplyUiChatOpacity({AcOptionsChat::DefaultResting, AcOptionsChat::DefaultActive},
		Options ? AcCore::FindUiChatOpacity(*Options) : AcCore::FUiSavedChatOpacity{});
	return Values;
}

void FAcRetailOptionsChat::Tick(UAcBridgeSubsystem& Subsystem)
{
	UAcRetailUiDomain* Host = Subsystem.GetDomain<UAcRetailUiDomain>();
	const UAcLobbyDomain* Lobby = Subsystem.GetDomain<UAcLobbyDomain>();
	if (!Host || !Lobby)
	{
		ClearSession();
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Lobby->IsNativeBackend())
	{
		const TWeakObjectPtr<UAcRetailUiDomain> WeakHost(Host);
		FAcRetailChatOptionsStore NativeStore;
		NativeStore.SetFilter = [WeakHost](uint32 WindowId, uint64 Mask)
		{
			UAcRetailUiDomain* Domain = WeakHost.Get();
			return Domain && Domain->SetChatWindowFilter(WindowId, Mask);
		};
		NativeStore.SetOpacity = [WeakHost](float Resting, float Active)
		{
			UAcRetailUiDomain* Domain = WeakHost.Get();
			return Domain && Domain->SetChatOpacity(Resting, Active);
		};
		NativeStore.Save = [WeakHost]()
		{
			UAcRetailUiDomain* Domain = WeakHost.Get();
			return Domain && Domain->SaveChatOptions();
		};
		NativeStore.Reset = [WeakHost]()
		{
			UAcRetailUiDomain* Domain = WeakHost.Get();
			return Domain && Domain->ResetChatOptions();
		};
		Observe(FAcRetailChatOptionValues::FromGameplayOptions(Host->FindNativeGameplayOptions()), MoveTemp(NativeStore), Now);
		return;
	}
	// The retail client keeps its own options: the page shows what it publishes, read-only. Writing them would need a
	// bridge op of its own.
	FAcRetailChatOptionValues Published = FAcRetailChatOptionValues::FromGameplayOptions(nullptr);
	const FAcBridgeReader* Reader = Subsystem.GetReader();
	const UAcUiInventoryModel* Inventory = Subsystem.GetInventoryModel();
	AcRetailChatFilters Filters{};
	if (Reader && Inventory && Inventory->GetPlayerIid() &&
		Reader->ReadRetailChatFilters(Inventory->GetPlayerIid(), Inventory->GetPlayerEpoch(), Filters))
	{
		for (int32 Index = 0; Index < AcOptionsChat::WindowCount; ++Index)
		{
			if ((Filters.window_mask & (1u << Index)) != 0u)
			{
				Published.Filters[Index] = Filters.masks[Index];
			}
		}
	}
	// A floating chat's opacities are the global pair applied to the page's own defaults.
	Host->FindChatOpacity(AcRetailUiWindow::FloatingChat[0], Published.Opacity.Resting, Published.Opacity.Active);
	Observe(Published, {}, Now);
}

void FAcRetailOptionsChat::Observe(const FAcRetailChatOptionValues& Values, FAcRetailChatOptionsStore InStore, double Now)
{
	Store = MoveTemp(InStore);
	LastObserved = Now;
	if (!bHasSession)
	{
		bHasSession = true;
		Current = Values;
		Baseline = Values;
		return;
	}
	if (Expected && !(Values == *Expected) && Now < ExpectedUntil)
	{
		// The session has not copied the page's last write yet.
		return;
	}
	Expected.Reset();
	if (Current == Baseline)
	{
		Baseline = Values;
	}
	Current = Values;
}

void FAcRetailOptionsChat::ExpectEcho()
{
	Expected = Current;
	ExpectedUntil = LastObserved + 1.0;
}

bool FAcRetailOptionsChat::CanEdit() const
{
	return bHasSession && Store.SetFilter && Store.SetOpacity && Store.Save && Store.Reset;
}

void FAcRetailOptionsChat::BuildRows(const IAcOriginalViewRetailWindow& Window)
{
	const auto Text = [&Window](uint32 Table, uint32 StringId) { return FText::FromString(Window.ResolveTableText(Table, StringId)); };
	Rows->AddHeader(Text(ChatPageOptionStrings, ChatPageGeneralHeading));
	Rows->AddSlider(ChatPageRestingRow, {Text(ChatPageFilterStrings, ChatPageRestingLabel), Text(ChatPageFilterStrings, ChatPageRestingTooltip), false},
		{}, Current.Opacity.Resting, [this](float Value, EAcRetailOptionEdit Edit) { EditOpacity(false, Value, Edit); });
	FAcRetailOptionRange ActiveRange;
	ActiveRange.MinimumLabel = Text(ChatPageOptionStrings, ChatPageTransparent);
	ActiveRange.MaximumLabel = Text(ChatPageOptionStrings, ChatPageOpaque);
	Rows->AddSlider(ChatPageActiveRow, {Text(ChatPageFilterStrings, ChatPageActiveLabel), Text(ChatPageFilterStrings, ChatPageActiveTooltip), false},
		MoveTemp(ActiveRange), Current.Opacity.Active,
		[this](float Value, EAcRetailOptionEdit Edit) { EditOpacity(true, Value, Edit); });
	const std::vector<AcCore::FUiChatFilterRow>& FilterRows = AcCore::GetUiChatFilterRows();
	ensure(FilterRows.size() == UE_ARRAY_COUNT(ChatPageFilterRowStrings));
	for (int32 WindowIndex = 0; WindowIndex < AcOptionsChat::WindowCount; ++WindowIndex)
	{
		const bool bMainChat = AcOptionsChat::WindowIds[WindowIndex] == ChatPageMainChat;
		TArray<FAcRetailOptionFlag> Flags;
		for (int32 RowIndex = 0; RowIndex < static_cast<int32>(FilterRows.size()) &&
			RowIndex < UE_ARRAY_COUNT(ChatPageFilterRowStrings); ++RowIndex)
		{
			if (bMainChat && FilterRows[RowIndex].bFloatingOnly)
			{
				continue;
			}
			const FFilterRowStrings& Strings = ChatPageFilterRowStrings[RowIndex];
			Flags.Add({FilterRows[RowIndex].Bits,
				{Text(ChatPageFilterStrings, Strings.Label), Text(ChatPageFilterStrings, Strings.Tooltip), true}});
		}
		// The stock builder divides each window's group from the one above it.
		Rows->AddSeparator();
		Rows->AddHeader(Text(ChatPageOptionStrings, ChatPageWindowHeadings[WindowIndex]));
		Rows->AddFlags(ChatPageFilterRow(WindowIndex), {{}, {}, false}, MoveTemp(Flags), Current.Filters[WindowIndex],
			[this, WindowIndex](uint64 Mask, bool bSet) { ToggleFilter(WindowIndex, Mask, bSet); });
	}
	Rows->AddSeparator();
	bRowsBuilt = true;
}

void FAcRetailOptionsChat::Sync(IAcOriginalViewRetailWindow& Window)
{
	if (!bRowsBuilt)
	{
		BuildRows(Window);
	}
	const bool bEditable = CanEdit();
	for (int32 WindowIndex = 0; WindowIndex < AcOptionsChat::WindowCount; ++WindowIndex)
	{
		Rows->SetEnabled(ChatPageFilterRow(WindowIndex), bEditable);
		Rows->SetMask(ChatPageFilterRow(WindowIndex), Current.Filters[WindowIndex]);
	}
	Rows->SetEnabled(ChatPageRestingRow, bEditable);
	Rows->SetEnabled(ChatPageActiveRow, bEditable);
	if (!Rows->IsSliderHeld())
	{
		Rows->SetValue(ChatPageRestingRow, Current.Opacity.Resting);
		Rows->SetValue(ChatPageActiveRow, Current.Opacity.Active);
	}
	Rows->Present(Window, AcOptionsChat::List);
	const bool bHasChanges = !(Current == Baseline);
	Window.SetChildGhosted(AcOptionsChat::Page, AcOptionsChat::Apply, !bEditable || !bHasChanges);
	Window.SetChildGhosted(AcOptionsChat::Page, AcOptionsChat::Reset, !bEditable || !bHasChanges);
	Window.SetChildGhosted(AcOptionsChat::Page, AcOptionsChat::Defaults, !bEditable);
}

void FAcRetailOptionsChat::ToggleFilter(int32 WindowIndex, uint64 RowBits, bool bOn)
{
	if (!CanEdit() || WindowIndex < 0 || WindowIndex >= AcOptionsChat::WindowCount)
	{
		return;
	}
	// Only the row's bits change (BitUtils::SetBitsOnOrOff); the chat windows route by the new mask at once.
	Current.Filters[WindowIndex] = AcCore::ToggleUiChatFilterRow(Current.Filters[WindowIndex], RowBits, bOn);
	if (Store.SetFilter(AcOptionsChat::WindowIds[WindowIndex], Current.Filters[WindowIndex]))
	{
		ExpectEcho();
	}
}

void FAcRetailOptionsChat::EditOpacity(bool bActive, float Value, EAcRetailOptionEdit Edit)
{
	// The slider moved wins, and the other follows it so resting stays at or below active (ChatInterface's setters).
	AcCore::FUiChatOpacity Opacity = Current.Opacity;
	if (bActive)
	{
		AcCore::SetUiChatActiveOpacity(Opacity, Value);
	}
	else
	{
		AcCore::SetUiChatRestingOpacity(Opacity, Value);
	}
	Rows->SetValue(ChatPageRestingRow, Opacity.Resting);
	Rows->SetValue(ChatPageActiveRow, Opacity.Active);
	if (Edit != EAcRetailOptionEdit::Commit || !CanEdit())
	{
		return;
	}
	Current.Opacity = Opacity;
	if (Store.SetOpacity(Opacity.Resting, Opacity.Active))
	{
		ExpectEcho();
	}
}

void FAcRetailOptionsChat::HandleButton(uint32 ElementId)
{
	if (!CanEdit())
	{
		return;
	}
	switch (ElementId)
	{
	case AcOptionsChat::Apply:
		if (!(Current == Baseline) && Store.Save())
		{
			Baseline = Current;
		}
		break;
	case AcOptionsChat::Reset:
		Revert();
		break;
	case AcOptionsChat::Defaults:
	{
		// Written as changes, not saved: Apply, the module's next save or the logoff decides (retail's
		// RestoreDefaultValue). The main chat's default leaves Errors and Society off, as retail's does.
		bool bWritten = false;
		for (int32 Index = 0; Index < AcOptionsChat::WindowCount; ++Index)
		{
			const uint64 Default = AcCore::GetUiChatFilterDefault(AcOptionsChat::WindowIds[Index]);
			if (Current.Filters[Index] != Default)
			{
				Current.Filters[Index] = Default;
				bWritten |= Store.SetFilter(AcOptionsChat::WindowIds[Index], Default);
			}
		}
		const FAcRetailChatOptionValues Defaults;
		if (Current.Opacity.Resting != Defaults.Opacity.Resting || Current.Opacity.Active != Defaults.Opacity.Active)
		{
			Current.Opacity = Defaults.Opacity;
			bWritten |= Store.SetOpacity(Defaults.Opacity.Resting, Defaults.Opacity.Active);
		}
		if (bWritten)
		{
			ExpectEcho();
		}
		break;
	}
	default:
		break;
	}
}

void FAcRetailOptionsChat::Revert()
{
	if (!CanEdit() || Current == Baseline)
	{
		return;
	}
	if (Store.Reset())
	{
		Current = Baseline;
		ExpectEcho();
	}
}

void FAcRetailOptionsChat::Leave()
{
	Rows->CloseMenu();
	Rows->EndSlider(true);
	Revert();
}

void FAcRetailOptionsChat::ReleaseRows()
{
	Rows->Reset();
	bRowsBuilt = false;
}

void FAcRetailOptionsChat::ClearSession()
{
	Store = {};
	Expected.Reset();
	bHasSession = false;
	Current = {};
	Baseline = {};
}
