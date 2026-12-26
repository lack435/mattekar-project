#include "AcBridgeReader.h"

#include "AcBookCodePage.h"
#include "AcCore/AcShadowState.h"
#include "AcDomainSources.h"
#include "Containers/StringConv.h"

#include <algorithm>

void FAcBridgeReader::ClearCoreAllegiance()
{
	AllegianceBridgeEpoch = 0;
	CoreAllegiance.bValid = false;
}

void FAcBridgeReader::SampleRetailAllegiance(uint32 BridgeEpoch)
{
	if (AllegianceBridgeEpoch != BridgeEpoch)
	{
		ClearCoreAllegiance();
		AllegianceBridgeEpoch = BridgeEpoch;
		RetailAllegianceSequence = 0;
		RetailAllegiance = {};
	}
	bool bRejected = false;
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Allegiance) ||
		ReadBridgeAllegiance(RetailAllegianceSequence, RetailAllegiance, &bRejected) || bRejected)
	{
		CoreAllegiance.bValid = false;
	}
	if (bRejected)
	{
		RetailAllegiance = {};
	}
}

bool FAcBridgeReader::HasCoreAllegiance() const
{
	return Shared && CoreAllegiance.bValid &&
		Shared->social_extension.allegiance.seq == RetailAllegianceSequence;
}

static bool ProjectCoreAllegianceMember(const AcCore::FAllegianceNode& Node, FAcAllegianceMemberState& Row)
{
	// The retail rank title is selected by this tuple.
	if (Node.CharacterId != Row.ObjectId || Node.Rank != Row.Rank ||
		Node.Gender != Row.Gender || Node.Heritage != Row.Heritage || Node.Name.empty())
	{
		return false;
	}
	Row.Name = AcBookCodePage::Decode(Node.Name);
	Row.Rank = Node.Rank;
	Row.Level = Node.Level.value_or(Row.Level);
	Row.Gender = Node.Gender;
	Row.Heritage = Node.Heritage;
	Row.XpProduced = Node.TithedExperience;
	Row.XpCached = Node.CachedExperience;
	Row.Loyalty = Node.Loyalty;
	Row.Leadership = Node.Leadership;
	// Leave presence from the live bridge row. Allegiance login notifications can arrive without a profile update.
	return true;
}

void FAcBridgeReader::PublishCoreAllegiance(const AcCore::FShadowState& State)
{
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Allegiance) || CoreAllegiance.bValid ||
		!AllegianceBridgeEpoch || !RetailAllegiance.bValid || !RetailAllegiance.bComplete ||
		RetailAllegiance.BridgeEpoch != AllegianceBridgeEpoch || RetailAllegiance.PlayerIid != State.GetPlayerId())
	{
		return;
	}
	const auto& Profile = State.GetAllegiance();
	if (!Profile || Profile->Nodes.empty() == RetailAllegiance.bPresent ||
		Profile->TotalMembers != RetailAllegiance.TotalMembers ||
		Profile->TotalVassals != RetailAllegiance.TotalFollowers)
	{
		return;
	}
	if (Profile->Nodes.empty())
	{
		CoreAllegiance = RetailAllegiance;
		return;
	}

	const uint32 Player = State.GetPlayerId();
	const auto FindNode = [&Profile](uint32 ObjectId) -> const AcCore::FAllegianceNode*
	{
		const auto Found = std::find_if(Profile->Nodes.begin(), Profile->Nodes.end(),
			[ObjectId](const AcCore::FAllegianceNode& Node) { return Node.CharacterId == ObjectId; });
		return Found == Profile->Nodes.end() ? nullptr : &*Found;
	};
	const AcCore::FAllegianceNode* Self = FindNode(Player);
	const AcCore::FAllegianceNode& Monarch = Profile->Nodes.front();
	const auto VassalCount = std::count_if(Profile->Nodes.begin(), Profile->Nodes.end(),
		[Player](const AcCore::FAllegianceNode& Node) { return Node.ParentId == Player; });
	if (!Self || Monarch.ParentId != 0 || Monarch.CharacterId != RetailAllegiance.MonarchIid ||
		Self->ParentId != RetailAllegiance.PatronIid || Self->Rank != RetailAllegiance.Rank ||
		VassalCount != RetailAllegiance.Vassals.Num())
	{
		return;
	}
	FAcAllegianceSnapshotState Projected = RetailAllegiance;
	if (!ProjectCoreAllegianceMember(*Self, Projected.Self) ||
		!ProjectCoreAllegianceMember(Monarch, Projected.Monarch))
	{
		return;
	}
	if (Self->ParentId)
	{
		const AcCore::FAllegianceNode* Patron = FindNode(Self->ParentId);
		if (!Patron || !ProjectCoreAllegianceMember(*Patron, Projected.Patron))
		{
			return;
		}
	}
	for (FAcAllegianceMemberState& Row : Projected.Vassals)
	{
		const AcCore::FAllegianceNode* Vassal = FindNode(Row.ObjectId);
		if (!Vassal || Vassal->ParentId != Player || !ProjectCoreAllegianceMember(*Vassal, Row))
		{
			return;
		}
	}
	Projected.bPresent = true;
	Projected.Rank = Self->Rank;
	Projected.MonarchIid = Monarch.CharacterId;
	Projected.PatronIid = Self->ParentId;
	Projected.TotalMembers = Profile->TotalMembers;
	Projected.TotalFollowers = Profile->TotalVassals;
	if (Profile->Version >= 8)
	{
		Projected.AllegianceName = AcBookCodePage::Decode(Profile->Name);
	}
	CoreAllegiance = MoveTemp(Projected);
}
