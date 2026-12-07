// The Social window's lists: the fellows (each row over its vital meters), the allegiance (monarch,
// patron, vassals), friends and squelches. Each list pools its rows by slot and rebinds them from
// the model; the row the player chose shows the selected plate, and the choice clears once its
// member leaves the list.

#include "AcSocialWidget.h"

#include "AcSocialModel.h"
#include "AcSocialWidgetParts.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiVitalMeter.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

namespace AcSocialWidgetRosters
{
	/** Add a pooled row (or a fellow's slot) to its list, with the gap rows keep between them. */
	void AddToList(UScrollBox& List, UWidget& Entry)
	{
		if (UScrollBoxSlot* EntrySlot = Cast<UScrollBoxSlot>(List.AddChild(&Entry)))
		{
			EntrySlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcSocialWidgetParts::RowGap));
		}
	}

	/** Collapse the pooled rows from First on, and drop their selection. */
	void HideRowsFrom(const TArray<TObjectPtr<UAcUiListRow>>& Pool, int32 First)
	{
		for (int32 SlotIndex = First; SlotIndex < Pool.Num(); ++SlotIndex)
		{
			Pool[SlotIndex]->SetSelected(false);
			Pool[SlotIndex]->SetVisibility(ESlateVisibility::Collapsed);
		}
	}

	FAcUiPayload MemberPayload(FName Key, int64 ObjectId)
	{
		FAcUiPayload Payload;
		Payload.Key = Key;
		Payload.Id = ObjectId;
		return Payload;
	}
}

UAcUiListRow* UAcSocialWidget::AcquireFellowRow(int32 SlotIndex)
{
	using namespace AcSocialWidgetParts;
	while (FellowRowPool.Num() <= SlotIndex)
	{
		// A fellow's slot: its row, and under it its health, stamina and mana, inset as the row's cells.
		const int32 SlotNumber = FellowRowPool.Num();
		UVerticalBox* Entry = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
			FName(*FString::Printf(TEXT("SocialFellowSlot%d"), SlotNumber)));
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("SocialFellowRow%d"), SlotNumber)));
		Row->SetColumns(FellowColumns());
		Row->SetCellTone(FellowLevelColumn, EAcUiTone::Muted);
		Row->SetCellTone(FellowShareColumn, EAcUiTone::Muted);
		Row->OnPayloadClicked().AddUObject(this, &UAcSocialWidget::HandleFellowRowClicked);
		Entry->AddChildToVerticalBox(Row);
		UVerticalBox* Vitals = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
			FName(*FString::Printf(TEXT("SocialFellowVitals%d"), SlotNumber)));
		const auto AddMeter = [this, Vitals, SlotNumber](const TCHAR* Vital, EAcUiVital Kind)
		{
			UAcUiVitalMeter* Meter = WidgetTree->ConstructWidget<UAcUiVitalMeter>(UAcUiVitalMeter::StaticClass(),
				FName(*FString::Printf(TEXT("SocialFellow%s%d"), Vital, SlotNumber)));
			Meter->SetVital(Kind);
			if (UVerticalBoxSlot* MeterSlot = Vitals->AddChildToVerticalBox(Meter))
			{
				MeterSlot->SetPadding(FMargin(0.0f, 1.0f, 0.0f, 0.0f));
			}
			return Meter;
		};
		FellowHealthPool.Add(AddMeter(TEXT("Health"), EAcUiVital::Health));
		FellowStaminaPool.Add(AddMeter(TEXT("Stamina"), EAcUiVital::Stamina));
		FellowManaPool.Add(AddMeter(TEXT("Mana"), EAcUiVital::Mana));
		if (UVerticalBoxSlot* VitalsSlot = Entry->AddChildToVerticalBox(Vitals))
		{
			VitalsSlot->SetPadding(FMargin(AcUiKitMetrics::ListRowPaddingX, 0.0f, AcUiKitMetrics::ListRowPaddingX, 0.0f));
		}
		AcSocialWidgetRosters::AddToList(*Roster, *Entry);
		FellowSlotPool.Add(Entry);
		FellowRowPool.Add(Row);
	}
	return FellowRowPool[SlotIndex];
}

UAcUiListRow* UAcSocialWidget::AcquireVassalRow(int32 SlotIndex)
{
	using namespace AcSocialWidgetParts;
	while (VassalRowPool.Num() <= SlotIndex)
	{
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("SocialVassalRow%d"), VassalRowPool.Num())));
		Row->SetColumns(VassalColumns());
		Row->SetCellTone(VassalXpColumn, EAcUiTone::Muted);
		Row->OnPayloadClicked().AddUObject(this, &UAcSocialWidget::HandleVassalRowClicked);
		AcSocialWidgetRosters::AddToList(*AllegianceRoster, *Row);
		VassalRowPool.Add(Row);
	}
	return VassalRowPool[SlotIndex];
}

UAcUiListRow* UAcSocialWidget::AcquireFriendRow(int32 SlotIndex)
{
	using namespace AcSocialWidgetParts;
	while (FriendRowPool.Num() <= SlotIndex)
	{
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("SocialFriendRow%d"), FriendRowPool.Num())));
		Row->SetColumns(FriendColumns());
		Row->OnPayloadClicked().AddUObject(this, &UAcSocialWidget::HandleFriendRowClicked);
		AcSocialWidgetRosters::AddToList(*FriendsRoster, *Row);
		FriendRowPool.Add(Row);
	}
	return FriendRowPool[SlotIndex];
}

UAcUiListRow* UAcSocialWidget::AcquireSquelchRow(int32 SlotIndex)
{
	using namespace AcSocialWidgetParts;
	while (SquelchRowPool.Num() <= SlotIndex)
	{
		UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
			FName(*FString::Printf(TEXT("SocialSquelchRow%d"), SquelchRowPool.Num())));
		Row->SetColumns(SquelchColumns());
		Row->SetCellTone(SquelchKindColumn, EAcUiTone::Muted);
		Row->OnPayloadClicked().AddUObject(this, &UAcSocialWidget::HandleSquelchRowClicked);
		AcSocialWidgetRosters::AddToList(*SquelchRoster, *Row);
		SquelchRowPool.Add(Row);
	}
	return SquelchRowPool[SlotIndex];
}

void UAcSocialWidget::HandleFellowRowClicked(UAcUiListRow&, const FAcUiPayload& Payload)
{
	ActivateFellow(static_cast<uint32>(Payload.Id));
}

void UAcSocialWidget::HandleVassalRowClicked(UAcUiListRow&, const FAcUiPayload& Payload)
{
	ActivateVassal(static_cast<uint32>(Payload.Id));
}

void UAcSocialWidget::HandleFriendRowClicked(UAcUiListRow&, const FAcUiPayload& Payload)
{
	ActivateFriend(static_cast<uint32>(Payload.Id));
}

void UAcSocialWidget::HandleSquelchRowClicked(UAcUiListRow&, const FAcUiPayload& Payload)
{
	ActivateSquelch(Payload.Text);
}

static FText FormatAllegianceMemberName(const FAcAllegianceMemberValue& Member)
{
	const FText Name = FText::FromString(Member.Name);
	if (!Member.Title.IsEmpty())
	{
		return FText::Format(NSLOCTEXT("MattekarSocial", "TitledMember", "{0} {1}"),
			FText::FromString(Member.Title), Name);
	}
	if (Member.Rank > 0)
	{
		return FText::Format(NSLOCTEXT("MattekarSocial", "RankedMember", "{0} (rank {1})"),
			Name, FText::AsNumber(Member.Rank));
	}
	return Name;
}

void UAcSocialWidget::RebuildAllegianceRoster()
{
	using namespace AcSocialWidgetParts;
	if (AllegianceRoster == nullptr || Model == nullptr) return;
	const bool bPresent = Model->IsAllegianceValid() && Model->IsInAllegiance();
	const int64 PlayerIid = Model->GetPlayerObjectId();
	const int64 MonarchIid = Model->GetMonarchObjectId();
	const int64 PatronIid = Model->GetPatronObjectId();
	// Retail's summary rows (gmAllegianceUI): none for the monarch; one Patron and monarch row when
	// the patron is the monarch; else a Monarch row and a Patron row. The patron row's XP is what
	// the player has produced for the patron.
	const bool bShowPatron = bPresent && PatronIid != 0;
	const bool bCombined = bShowPatron && PatronIid == MonarchIid;
	const bool bShowMonarch = bPresent && MonarchIid != 0 && MonarchIid != PlayerIid && !bCombined;
	const auto Show = [](UWidget* Widget, bool bShown)
	{
		if (Widget != nullptr)
		{
			Widget->SetVisibility(bShown ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		}
	};
	if (bShowMonarch && MonarchRow != nullptr)
	{
		const FAcAllegianceMemberValue Monarch = Model->GetMonarch();
		const FText Name = FormatAllegianceMemberName(Monarch);
		MonarchRow->SetCells({Name, FText::AsNumber(Model->GetMonarchFollowers())});
		MonarchRow->SetPayload(AcSocialWidgetRosters::MemberPayload(AllegianceKey, MonarchIid));
		MonarchRow->SetRowTooltip(Name);
	}
	Show(MonarchHeader, bShowMonarch);
	Show(MonarchRow, bShowMonarch);
	if (bShowPatron && PatronRow != nullptr)
	{
		const FAcAllegianceMemberValue Patron = bCombined ? Model->GetMonarch() : Model->GetPatron();
		const FText Name = FormatAllegianceMemberName(Patron);
		PatronRow->SetCells({Name, FText::AsNumber(Model->GetPlayerXpProduced())});
		PatronRow->SetPayload(AcSocialWidgetRosters::MemberPayload(AllegianceKey, PatronIid));
		PatronRow->SetRowTooltip(bCombined ? FText::Format(NSLOCTEXT("MattekarSocial", "MonarchTooltip",
			"{0}, {1} {1}|plural(one=follower,other=followers)"), Name,
			FText::AsNumber(Model->GetMonarchFollowers())) : Name);
		if (PatronHeader != nullptr)
		{
			PatronHeader->SetCellText(VassalNameColumn, bCombined
				? NSLOCTEXT("MattekarSocial", "PatronMonarchColumn", "Patron and monarch")
				: NSLOCTEXT("MattekarSocial", "PatronColumn", "Patron"));
		}
	}
	Show(PatronHeader, bShowPatron);
	Show(PatronRow, bShowPatron);
	const TArray<FAcAllegianceMemberValue> Vassals = bPresent ? Model->GetVassals() : TArray<FAcAllegianceMemberValue>();
	if (!Vassals.ContainsByPredicate([this](const FAcAllegianceMemberValue& Member)
		{ return static_cast<uint32>(Member.ObjectId) == SelectedVassalIid; }))
	{
		SelectedVassalIid = 0u;
	}
	for (int32 Index = 0; Index < Vassals.Num(); ++Index)
	{
		const FAcAllegianceMemberValue& Member = Vassals[Index];
		UAcUiListRow* Row = AcquireVassalRow(Index);
		const FText Name = FormatAllegianceMemberName(Member);
		Row->SetCells({Name, FText::AsNumber(Member.XpProduced)});
		Row->SetRowTooltip(FText::Format(NSLOCTEXT("MattekarSocial", "VassalLevel", "{0}, level {1}"),
			Name, FText::AsNumber(Member.Level)));
		Row->SetPayload(AcSocialWidgetRosters::MemberPayload(VassalKey, Member.ObjectId));
		Row->SetSelected(SelectedVassalIid != 0u && static_cast<uint32>(Member.ObjectId) == SelectedVassalIid);
		Row->SetVisibility(ESlateVisibility::Visible);
	}
	AcSocialWidgetRosters::HideRowsFrom(VassalRowPool, Vassals.Num());
}

void UAcSocialWidget::RebuildRoster()
{
	using namespace AcSocialWidgetParts;
	if (Roster == nullptr || Model == nullptr) return;
	const TArray<FAcFellowshipMemberValue> Members = Model->GetFellowshipMembers();
	if (!Members.ContainsByPredicate([this](const FAcFellowshipMemberValue& Member)
		{ return static_cast<uint32>(Member.ObjectId) == SelectedFellowIid; }))
	{
		SelectedFellowIid = 0u;
	}
	for (int32 Index = 0; Index < Members.Num(); ++Index)
	{
		const FAcFellowshipMemberValue& Member = Members[Index];
		UAcUiListRow* Row = AcquireFellowRow(Index);
		// Retail's Fellow and LVL/XP% columns: the leader marked, the level, the share of experience.
		const FText Name = Member.bLeader
			? FText::Format(NSLOCTEXT("MattekarSocial", "LeaderName", "{0} (leader)"), FText::FromString(Member.Name))
			: FText::FromString(Member.Name);
		int32 SharePercent = Member.XpSharePercent;
		if (Member.XpShareTotalWeight)
		{
			const double Percent = 100.0 * Member.XpShareWeight / Member.XpShareTotalWeight;
			SharePercent = FMath::RoundToInt32(FMath::Min(Percent, 100.0));
		}
		const FText Share = SharePercent >= 0
			? FText::AsPercent(static_cast<double>(SharePercent) / 100.0) : FText::GetEmpty();
		Row->SetCells({Name, FText::AsNumber(Member.Level), Share});
		// The meters under the row carry no numbers; the tooltip does.
		Row->SetRowTooltip(FText::Format(NSLOCTEXT("MattekarSocial", "FellowTooltip",
			"{0}\nHealth {1} of {2}\nStamina {3} of {4}\nMana {5} of {6}"), Name,
			FText::AsNumber(Member.CurrentHealth), FText::AsNumber(Member.MaxHealth),
			FText::AsNumber(Member.CurrentStamina), FText::AsNumber(Member.MaxStamina),
			FText::AsNumber(Member.CurrentMana), FText::AsNumber(Member.MaxMana)));
		Row->SetPayload(AcSocialWidgetRosters::MemberPayload(FellowKey, Member.ObjectId));
		Row->SetSelected(SelectedFellowIid != 0u && static_cast<uint32>(Member.ObjectId) == SelectedFellowIid);
		FellowHealthPool[Index]->SetValues(Member.CurrentHealth, Member.MaxHealth);
		FellowStaminaPool[Index]->SetValues(Member.CurrentStamina, Member.MaxStamina);
		FellowManaPool[Index]->SetValues(Member.CurrentMana, Member.MaxMana);
		FellowSlotPool[Index]->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	}
	for (int32 SlotIndex = Members.Num(); SlotIndex < FellowSlotPool.Num(); ++SlotIndex)
	{
		FellowRowPool[SlotIndex]->SetSelected(false);
		FellowSlotPool[SlotIndex]->SetVisibility(ESlateVisibility::Collapsed);
	}
}

void UAcSocialWidget::RebuildFriendsRoster()
{
	using namespace AcSocialWidgetParts;
	if (FriendsRoster == nullptr || Model == nullptr) return;
	const TArray<FAcFriendValue> Friends = Model->GetFriends();
	if (!Friends.ContainsByPredicate([this](const FAcFriendValue& Friend)
		{ return static_cast<uint32>(Friend.ObjectId) == SelectedFriendIid; }))
	{
		SelectedFriendIid = 0u;
	}
	for (int32 Index = 0; Index < Friends.Num(); ++Index)
	{
		const FAcFriendValue& Friend = Friends[Index];
		UAcUiListRow* Row = AcquireFriendRow(Index);
		const FText Status = Friend.bOnline ? NSLOCTEXT("MattekarSocial", "Online", "Online")
			: NSLOCTEXT("MattekarSocial", "Offline", "Offline");
		Row->SetCells({FText::FromString(Friend.Name), Status});
		Row->SetCellTone(FriendStatusColumn, Friend.bOnline ? EAcUiTone::Positive : EAcUiTone::Muted);
		Row->SetRowTooltip(FText::Format(NSLOCTEXT("MattekarSocial", "FriendTooltip", "{0}, {1}"),
			FText::FromString(Friend.Name), Status));
		Row->SetPayload(AcSocialWidgetRosters::MemberPayload(FriendKey, Friend.ObjectId));
		Row->SetSelected(SelectedFriendIid != 0u && static_cast<uint32>(Friend.ObjectId) == SelectedFriendIid);
		Row->SetVisibility(ESlateVisibility::Visible);
	}
	AcSocialWidgetRosters::HideRowsFrom(FriendRowPool, Friends.Num());
}

void UAcSocialWidget::RebuildSquelchRoster()
{
	using namespace AcSocialWidgetParts;
	if (SquelchRoster == nullptr || Model == nullptr) return;
	const TArray<FAcSquelchValue> Entries = Model->GetSquelches();
	if (!Entries.ContainsByPredicate([this](const FAcSquelchValue& Entry)
		{ return Entry.Name.Equals(SelectedSquelchName, ESearchCase::IgnoreCase); }))
	{
		SelectedSquelchName.Reset();
	}
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		const FAcSquelchValue& Entry = Entries[Index];
		UAcUiListRow* Row = AcquireSquelchRow(Index);
		// Retail's Type column: a character's squelch, or a whole account's.
		const FText Type = Entry.bAccount ? NSLOCTEXT("MattekarSocial", "AccountType", "Account")
			: NSLOCTEXT("MattekarSocial", "CharacterType", "Character");
		Row->SetCells({FText::FromString(Entry.Name), Type});
		Row->SetRowTooltip(FText::Format(NSLOCTEXT("MattekarSocial", "SquelchTooltip", "{0}, {1}"),
			FText::FromString(Entry.Name), Type));
		FAcUiPayload Payload;
		Payload.Key = SquelchKey;
		Payload.Text = Entry.Name;
		Row->SetPayload(Payload);
		Row->SetSelected(!SelectedSquelchName.IsEmpty() &&
			Entry.Name.Equals(SelectedSquelchName, ESearchCase::IgnoreCase));
		Row->SetVisibility(ESlateVisibility::Visible);
	}
	AcSocialWidgetRosters::HideRowsFrom(SquelchRowPool, Entries.Num());
}
