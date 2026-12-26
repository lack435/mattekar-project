#include "AcBridgeReader.h"

#include "AcBookCodePage.h"
#include "AcCore/AcShadowState.h"
#include "AcCoreFellowshipProjection.h"
#include "AcDomainSources.h"
#include "Containers/StringConv.h"

#include <algorithm>

uint32 AcProjectFellowshipFlags(const AcCore::FFellowshipFullUpdate& Profile)
{
	return (Profile.ShareExperience ? AC_FELLOWSHIP_SHARE_XP : 0u) |
		(Profile.EvenExperienceSplit ? AC_FELLOWSHIP_EVEN_XP_SPLIT : 0u) |
		(Profile.Open ? AC_FELLOWSHIP_OPEN : 0u) |
		(Profile.Locked ? AC_FELLOWSHIP_LOCKED : 0u);
}

void AcProjectFellowshipMember(const AcCore::FFellowshipMember& Member, FAcFellowshipMemberState& Out)
{
	Out.ObjectId = Member.CharacterId;
	Out.Name = AcBookCodePage::Decode(Member.Name);
	Out.Level = Member.Level;
	Out.CachedCp = Member.CachedExperience;
	Out.CachedLuminance = Member.CachedLuminance;
	Out.ShareLootFlags = static_cast<uint32>(Member.ShareLoot);
	Out.MaxHealth = Member.MaximumHealth;
	Out.MaxStamina = Member.MaximumStamina;
	Out.MaxMana = Member.MaximumMana;
	Out.CurrentHealth = Member.CurrentHealth;
	Out.CurrentStamina = Member.CurrentStamina;
	Out.CurrentMana = Member.CurrentMana;
}

void FAcBridgeReader::ClearCoreFellowship()
{
	FellowshipBridgeEpoch = 0;
	CoreFellowship.bValid = false;
}

void FAcBridgeReader::SampleRetailFellowship(uint32 BridgeEpoch)
{
	if (FellowshipBridgeEpoch != BridgeEpoch)
	{
		ClearCoreFellowship();
		FellowshipBridgeEpoch = BridgeEpoch;
		RetailFellowshipSequence = 0;
		RetailFellowship = {};
	}
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Fellowship) ||
		ReadBridgeSocial(RetailFellowshipSequence, RetailFellowship))
	{
		CoreFellowship.bValid = false;
	}
}

bool FAcBridgeReader::HasCoreFellowship() const
{
	return Shared && CoreFellowship.bValid &&
		Shared->social_extension.snapshot.seq == RetailFellowshipSequence;
}

void FAcBridgeReader::PublishCoreFellowship(const AcCore::FShadowState& State)
{
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Fellowship) || CoreFellowship.bValid ||
		!FellowshipBridgeEpoch || !RetailFellowship.bValid || !RetailFellowship.bComplete ||
		RetailFellowship.BridgeEpoch != FellowshipBridgeEpoch || RetailFellowship.PlayerIid != State.GetPlayerId())
	{
		return;
	}
	const std::optional<AcCore::FFellowshipFullUpdate>& Profile = State.GetFellowship().Profile;
	if (Profile.has_value() != RetailFellowship.bFellowshipPresent)
	{
		return;
	}
	FAcSocialSnapshotState Projected = RetailFellowship;
	Projected.bFellowshipPresent = Profile.has_value();
	if (Profile)
	{
		if (Profile->Members.size() != static_cast<size_t>(Projected.Members.Num()))
		{
			return;
		}
		// The bridge supplies the local row order and the calculated XP share.
		// Require the same member IDs before applying those presentation fields.
		for (FAcFellowshipMemberState& Row : Projected.Members)
		{
			const uint32 ObjectId = Row.ObjectId;
			const auto Found = std::find_if(
				Profile->Members.begin(), Profile->Members.end(),
				[ObjectId](const AcCore::FFellowshipMember& Entry) { return Entry.CharacterId == ObjectId; });
			if (Found == Profile->Members.end())
			{
				return;
			}
			AcProjectFellowshipMember(*Found, Row);
		}
		Projected.FellowshipName = AcBookCodePage::Decode(Profile->Name);
		Projected.LeaderIid = Profile->LeaderId;
		Projected.FellowshipFlags = AcProjectFellowshipFlags(*Profile);
	}
	CoreFellowship = MoveTemp(Projected);
}
