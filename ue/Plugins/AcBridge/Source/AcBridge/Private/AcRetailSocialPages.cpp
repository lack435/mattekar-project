#include "AcRetailSocialDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcCore/AcUiStrings.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcSettingsModel.h"
#include "AcSocialDomain.h"
#include "AcSocialRetailLayout.h"
#include "AcUiModel.h"
#include "Internationalization/Text.h"
#include "ac_bridge_protocol.h"

static constexpr uint32 SocialStrings = 0x10000001u;

static bool ReadOption(const UAcSocialDomain& Social, uint32 Button, const TCHAR* Key, bool& bOutValue)
{
	if (Button == AcSocialRetail::Fellowship::ShareExperience && Social.UsesNativeSocial())
	{
		bOutValue = Social.GetNativeShareExperience();
		return true;
	}
	const UAcSettingsModel* Settings = Social.GetSettingsModel();
	return Settings && Settings->GetGameplayCommittedValue(Key, bOutValue);
}

static void SyncOptions(IAcOriginalViewRetailWindow& Window, const UAcSocialDomain& Social,
	TConstArrayView<AcSocialRetail::FOption> Options)
{
	for (const AcSocialRetail::FOption& Option : Options)
	{
		bool bValue = false;
		const bool bKnown = ReadOption(Social, Option.Button, Option.Key, bValue);
		Window.SetHighlighted(Option.Button, bKnown && bValue != Option.bInverted);
		Window.SetGhosted(Option.Button, !bKnown);
	}
}

static FString SocialLabel(const IAcOriginalViewUiAppearance& Appearance, const char* Label,
	const TMap<uint32, FString>& Values = {})
{
	return Appearance.FormatRetailText(SocialStrings, Label, Values);
}

static uint32 Argument(const char* Name)
{
	return AcCore::HashUiStringToken(Name);
}

static FString AllegianceFullName(const FAcAllegianceMemberValue& Member)
{
	return Member.Title.IsEmpty() ? Member.Name : Member.Title + TEXT(" ") + Member.Name;
}

static FString TitheLabel(const IAcOriginalViewUiAppearance& Appearance, int32 Experience)
{
	return SocialLabel(Appearance, "ID_Allegiance_VassalExperiencePassedUp",
		{{Argument("VALUE"), FText::AsNumber(static_cast<uint32>(Experience)).ToString()}});
}

static FString VitalLabel(const IAcOriginalViewUiAppearance& Appearance, const char* Label, int32 Current, int32 Maximum)
{
	return SocialLabel(Appearance, Label,
		{{Argument("CUR"), FText::AsNumber(Current).ToString()}, {Argument("MAX"), FText::AsNumber(Maximum).ToString()}});
}

static FAcRetailListField RowText(uint32 ElementId, const FString& Text)
{
	FAcRetailListField Field;
	Field.ElementId = ElementId;
	Field.Text = Text;
	return Field;
}

static FAcRetailListField RowState(uint32 ElementId, uint32 State)
{
	FAcRetailListField Field;
	Field.ElementId = ElementId;
	Field.DefaultState = State;
	return Field;
}

static FAcRetailListField RowMeter(uint32 ElementId, int32 Current, int32 Maximum)
{
	FAcRetailListField Field;
	Field.ElementId = ElementId;
	Field.MeterValue = Maximum > 0 ? static_cast<float>(Current) / static_cast<float>(Maximum) : 0.0f;
	return Field;
}

static int32 StockShare(const FAcFellowshipMemberValue& Member)
{
	if (Member.XpShareTotalWeight == 0u)
	{
		return Member.XpSharePercent;
	}
	const float Fraction = static_cast<float>(Member.XpShareWeight) / static_cast<float>(Member.XpShareTotalWeight);
	return FMath::TruncToInt(Fraction * 100.0f);
}

void UAcRetailSocialDomain::SyncAllegiance(const UAcSocialDomain& Social, const UAcSocialModel& Model,
	const IAcOriginalViewUiAppearance& Appearance)
{
	namespace Retail = AcSocialRetail::Allegiance;
	const bool bMember = Model.IsAllegianceValid() && Model.IsInAllegiance();
	const FAcAllegianceMemberValue Monarch = Model.GetMonarch();
	const FAcAllegianceMemberValue Patron = Model.GetPatron();
	const bool bPatronIsMonarch = Patron.ObjectId != 0 && Patron.ObjectId == Monarch.ObjectId;
	const FString Tithe = TitheLabel(Appearance, Model.GetPlayerXpProduced());
	const auto Followers = [&Appearance](int32 Count)
	{
		return SocialLabel(Appearance, "ID_Allegiance_Followers", {{Argument("FOLLOWERS"), FString::FromInt(Count)}});
	};
	Window->SetText(Retail::Name, SocialLabel(Appearance, "ID_Allegiance_CharacterName",
		{{Argument("NAME"), bMember ? Model.GetAllegianceName() : FString()}}));
	Window->SetText(Retail::Followers, Followers(bMember ? Model.GetTotalFollowers() : 0));
	Window->SetText(Retail::Rank, SocialLabel(Appearance, "ID_Allegiance_Rank",
		{{Argument("TITLE"), bMember ? Model.GetAllegianceTitle() : FString()},
			{Argument("RANK"), FString::FromInt(bMember ? Model.GetAllegianceRank() : 0)}}));
	Window->SetVisible(Retail::MonarchGroup, bMember && Monarch.ObjectId != 0 &&
		Monarch.ObjectId != Model.GetPlayerObjectId());
	Window->SetVisible(Retail::PatronGroup, bMember && Patron.ObjectId != 0 && !bPatronIsMonarch);
	Window->SetState(Retail::MonarchGroup, Monarch.bOnline ? 1u : 0xDu);
	Window->SetState(Retail::PatronGroup, Patron.bOnline ? 1u : 0xDu);
	Window->SetText(Retail::MonarchLabel, SocialLabel(Appearance, bPatronIsMonarch ?
		"ID_Allegiance_PatronSlashMonarchLabel" : "ID_Allegiance_MonarchLabel"));
	Window->SetText(Retail::MonarchName, SocialLabel(Appearance, "ID_Allegiance_CharacterName",
		{{Argument("NAME"), AllegianceFullName(Monarch)}}));
	Window->SetText(Retail::MonarchFollowers, Followers(Model.GetMonarchFollowers()));
	Window->SetText(Retail::PatronName, SocialLabel(Appearance, "ID_Allegiance_CharacterName",
		{{Argument("NAME"), AllegianceFullName(Patron)}}));
	Window->SetChildText(Retail::MonarchGroup, Retail::ExperienceLabel,
		bPatronIsMonarch ? Window->ResolveTableText(0x23000001u, 0x0B1AF37Cu) : FString());
	Window->SetChildText(Retail::MonarchGroup, Retail::Experience, bPatronIsMonarch ? Tithe : FString());
	Window->SetChildText(Retail::PatronGroup, Retail::Experience, Tithe);

	TArray<FAcRetailListRow> Entries;
	Rows.Reset();
	if (bMember)
	{
		for (const FAcAllegianceMemberValue& Vassal : Model.GetVassals())
		{
			Rows.Add(Vassal.ObjectId);
			Entries.Add({Retail::VassalRow, {RowText(Retail::VassalName, AllegianceFullName(Vassal)),
				RowText(Retail::VassalExperience, TitheLabel(Appearance, Vassal.XpProduced)),
				RowText(Retail::VassalOffline, Vassal.bOnline ? FString() :
					Window->ResolveTableText(0x23000001u, 0x04424505u))}, {}});
		}
	}
	const int32 Selected = Rows.IndexOfByKey(SelectedVassal);
	if (Selected == INDEX_NONE)
	{
		SelectedVassal = 0;
	}
	Window->SetLayoutList(Retail::VassalList, Retail::Layout, Entries, Selected);
	Window->SetGhosted(Retail::Swear, !Model.CanSwearAllegianceTo(SelectedPlayerTarget));
	Window->SetGhosted(Retail::Break, !Model.CanBreakAllegiance());
	Window->SetGhosted(Retail::Kick, !Model.CanKickVassal(SelectedVassal));
	SyncOptions(*Window, Social, MakeArrayView(AcSocialRetail::Options, 1));
}

void UAcRetailSocialDomain::SyncFellowship(const UAcSocialDomain& Social, const UAcSocialModel& Model,
	const IAcOriginalViewUiAppearance& Appearance)
{
	namespace Retail = AcSocialRetail::Fellowship;
	const bool bMember = Model.IsInFellowship();
	Window->SetVisible(Retail::Creation, !bMember);
	Window->SetVisible(Retail::Roster, bMember);
	Rows.Reset();
	if (!bMember)
	{
		if (NameField == ENameField::Fellowship && !Model.CanCreateFellowship())
		{
			FinishNameEdit(false);
		}
		const FString& Name = NameField == ENameField::Fellowship ? NameDraft : FellowshipName;
		Window->SetText(Retail::NameInput, Name);
		Window->SetTextCaret(Retail::NameInput, NameField == ENameField::Fellowship ? TOptional<int32>(Name.Len()) : TOptional<int32>());
		Window->SetGhosted(Retail::Create, !Model.CanCreateFellowship() || Name.TrimStartAndEnd().IsEmpty());
		SyncOptions(*Window, Social, MakeArrayView(AcSocialRetail::Options + 1, 4));
		return;
	}
	FinishNameEdit(false);
	Window->SetText(Retail::Name, Model.GetFellowshipName());
	TArray<FAcRetailListRow> Entries;
	for (const FAcFellowshipMemberValue& Member : Model.GetFellowshipMembers())
	{
		Rows.Add(Member.ObjectId);
		Entries.Add({Retail::Row, {
			RowText(Retail::MemberName, SocialLabel(Appearance, "ID_Fellowship_FellowName",
				{{Argument("NAME"), Member.Name}})),
			RowText(Retail::MemberLevelShare, SocialLabel(Appearance, "ID_Fellowship_FellowStats",
				{{Argument("LEVEL"), FString::FromInt(Member.Level)},
					{Argument("EXPERIENCE"), FString::FromInt(Model.IsSharingExperience() ? StockShare(Member) : 0)}})),
			RowMeter(Retail::Health, Member.CurrentHealth, Member.MaxHealth),
			RowText(Retail::HealthLabel, VitalLabel(Appearance, "ID_Fellowship_FellowHealthStatus",
				Member.CurrentHealth, Member.MaxHealth)),
			RowMeter(Retail::Stamina, Member.CurrentStamina, Member.MaxStamina),
			RowText(Retail::StaminaLabel, VitalLabel(Appearance, "ID_Fellowship_FellowStaminaStatus",
				Member.CurrentStamina, Member.MaxStamina)),
			RowMeter(Retail::Mana, Member.CurrentMana, Member.MaxMana),
			RowText(Retail::ManaLabel, VitalLabel(Appearance, "ID_Fellowship_FellowManaStatus",
				Member.CurrentMana, Member.MaxMana)),
		}, {}});
	}
	const int32 Selected = Rows.IndexOfByKey(SelectedFellow);
	if (Selected == INDEX_NONE)
	{
		SelectedFellow = 0;
	}
	Window->SetLayoutList(Retail::List, Retail::Layout, Entries, Selected);
	Window->SetGhosted(Retail::Leader, !Model.CanAssignLeader(SelectedFellow));
	Window->SetGhosted(Retail::Quit, !Model.CanQuit());
	Window->SetGhosted(Retail::Openness, !Model.CanChangeOpenness());
	Window->SetText(Retail::Openness, SocialLabel(Appearance, Model.IsFellowshipOpen() ?
		"ID_Fellowship_CloseFellowshipButtonText" : "ID_Fellowship_OpenFellowshipButtonText"));
	Window->SetGhosted(Retail::Recruit, !Model.CanRecruit() || !SelectedPlayerTarget || Rows.Contains(SelectedPlayerTarget));
	Window->SetGhosted(Retail::Dismiss, !Model.CanDismissFellow(SelectedFellow));
	Window->SetGhosted(Retail::Disband, !Model.CanDisband());
}

void UAcRetailSocialDomain::SyncFriends(const UAcSocialDomain& Social, const UAcSocialModel& Model)
{
	namespace Retail = AcSocialRetail::Friends;
	TArray<FAcRetailListRow> Entries;
	Rows.Reset();
	for (const FAcFriendValue& Friend : Model.GetFriends())
	{
		const uint32 State = Friend.bOnline ? 0x10000054u : 0x10000055u;
		FAcRetailListField Name = RowText(Retail::MemberName, Friend.Name);
		Name.DefaultState = State;
		Rows.Add(Friend.ObjectId);
		Entries.Add({Retail::Row, {MoveTemp(Name), RowState(Retail::MemberStatus, State)}, {}});
	}
	const int32 Selected = Rows.IndexOfByKey(SelectedFriend);
	if (Selected == INDEX_NONE)
	{
		SelectedFriend = 0;
	}
	Window->SetLayoutList(Retail::List, Retail::Layout, Entries, Selected);
	const FString& Name = NameField == ENameField::Friend ? NameDraft : FriendName;
	Window->SetText(Retail::NameInput, Name);
	Window->SetTextCaret(Retail::NameInput, NameField == ENameField::Friend ? TOptional<int32>(Name.Len()) : TOptional<int32>());
	const bool bRosterFull = Rows.Num() >= static_cast<int32>(AC_FRIENDS_MAX_ENTRIES);
	Window->SetGhosted(Retail::Add, bRosterFull || (bFriendNameEdited && Name.IsEmpty()));
	Window->SetGhosted(Retail::Remove, !Model.CanRemoveFriend(SelectedFriend));
	Window->SetGhosted(Retail::Tell, !Model.CanSendTellToFriend(SelectedFriend));
	SyncOptions(*Window, Social, MakeArrayView(AcSocialRetail::Options + 5, 1));
}

void UAcRetailSocialDomain::SyncSquelch(const UAcSocialModel& Model)
{
	namespace Retail = AcSocialRetail::Squelch;
	// Retail rebuilds the list from the squelch table on each change and selects nothing.
	if (Model.GetSquelchGeneration() != SquelchGeneration)
	{
		SquelchGeneration = Model.GetSquelchGeneration();
		SelectedSquelch.Reset();
	}
	TArray<FAcRetailListRow> Entries;
	SquelchRows.Reset();
	for (const FAcSquelchValue& Squelch : Model.GetSquelches())
	{
		// The row's scope state shows "Character" or "Account" in its status text.
		const uint32 State = Squelch.bAccount ? Retail::IsAccount : Retail::IsCharacter;
		FAcRetailListField Name = RowText(Retail::Name, Squelch.Name);
		Name.DefaultState = State;
		SquelchRows.Add(Squelch.Name);
		Entries.Add({Retail::Row, {MoveTemp(Name), RowState(Retail::Status, State)}, {}});
	}
	const int32 Selected = SelectedSquelch.IsEmpty() ? INDEX_NONE : SquelchRows.IndexOfByKey(SelectedSquelch);
	if (Selected == INDEX_NONE)
	{
		SelectedSquelch.Reset();
	}
	Window->SetLayoutList(Retail::List, Retail::Layout, Entries, Selected);
	const FString& Name = NameField == ENameField::Squelch ? NameDraft : SquelchName;
	Window->SetText(Retail::NameInput, Name);
	Window->SetTextCaret(Retail::NameInput, NameField == ENameField::Squelch ? TOptional<int32>(Name.Len()) : TOptional<int32>());
	const bool bCanAdd = Model.CanSquelchName(Name);
	Window->SetGhosted(Retail::SquelchCharacter, !bCanAdd);
	Window->SetGhosted(Retail::SquelchAccount, !bCanAdd);
	Window->SetGhosted(Retail::Remove, SelectedSquelch.IsEmpty() || !Model.CanRemoveSquelch(SelectedSquelch));
}

void UAcRetailSocialDomain::HandleSquelchButton(uint32 ElementId, UAcSocialModel& Model)
{
	namespace Retail = AcSocialRetail::Squelch;
	switch (ElementId)
	{
	case Retail::SquelchCharacter:
		if (Model.SquelchCharacter(SquelchName))
		{
			SquelchName.Reset();
		}
		break;
	case Retail::SquelchAccount:
		if (Model.SquelchAccount(SquelchName))
		{
			SquelchName.Reset();
		}
		break;
	case Retail::Remove:
		if (!SelectedSquelch.IsEmpty())
		{
			Model.RemoveSquelch(SelectedSquelch);
		}
		break;
	}
}

void UAcRetailSocialDomain::HandleButton(uint32 ElementId)
{
	if (ElementId == AcSocialRetail::Close)
	{
		SetOpen(false);
		return;
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(AcSocialRetail::Tabs); ++Index)
	{
		if (ElementId == AcSocialRetail::Tabs[Index].Button)
		{
			ShowTab(Index);
			return;
		}
	}
	UAcSocialDomain* Social = Subsystem ? Subsystem->GetSocialDomain() : nullptr;
	UAcSocialModel* Model = Social ? Social->GetModel() : nullptr;
	if (!bOpen || !Model || Question != EQuestion::None)
	{
		return;
	}
	for (const AcSocialRetail::FOption& Option : AcSocialRetail::Options)
	{
		if (Option.Button == ElementId)
		{
			bool bValue = false;
			if (ReadOption(*Social, Option.Button, Option.Key, bValue))
			{
				Social->RequestGameplayOption(Option.Key, !bValue);
			}
			return;
		}
	}
	if (ActiveTab == 0)
	{
		HandleAllegianceButton(ElementId, *Social, *Model);
	}
	else if (ActiveTab == 1)
	{
		namespace Retail = AcSocialRetail::Fellowship;
		if (!Model->IsInFellowship())
		{
			if (ElementId == Retail::Create && !FellowshipName.TrimStartAndEnd().IsEmpty())
			{
				bool bShareExperience = false;
				ReadOption(*Social, Retail::ShareExperience, TEXT("gameplay.fellowship_share_xp"), bShareExperience);
				Model->CreateFellowship(FellowshipName, bShareExperience);
			}
			return;
		}
		switch (ElementId)
		{
		case Retail::Leader:
			Model->AssignLeader(SelectedFellow);
			break;
		case Retail::Quit:
			Model->QuitFellowship();
			break;
		case Retail::Openness:
			Model->SetFellowshipOpen(!Model->IsFellowshipOpen());
			break;
		case Retail::Recruit:
			if (SelectedPlayerTarget && SelectedPlayerTarget == Social->GetWorldSelectionIid() &&
				!Rows.Contains(SelectedPlayerTarget))
			{
				Model->RecruitFellow(SelectedPlayerTarget);
			}
			break;
		case Retail::Dismiss:
			Model->DismissFellow(SelectedFellow);
			break;
		case Retail::Disband:
			Model->DisbandFellowship();
			break;
		}
	}
	else if (ActiveTab == 2)
	{
		namespace Retail = AcSocialRetail::Friends;
		switch (ElementId)
		{
		case Retail::Add:
			if (FriendName.IsEmpty() || Model->AddFriend(FriendName))
			{
				FriendName.Reset();
				bFriendNameEdited = true;
			}
			break;
		case Retail::Remove:
			Model->RemoveFriend(SelectedFriend);
			break;
		case Retail::Tell:
			Model->SendTellToFriend(SelectedFriend);
			break;
		}
	}
	else if (ActiveTab == 3)
	{
		HandleSquelchButton(ElementId, *Model);
	}
}
