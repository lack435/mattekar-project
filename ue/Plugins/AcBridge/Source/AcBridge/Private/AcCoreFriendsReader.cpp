#include "AcBridgeReader.h"

#include "AcBookCodePage.h"
#include "AcCore/AcShadowState.h"
#include "AcDomainSources.h"
#include "Containers/Set.h"
#include "Containers/StringConv.h"

void FAcBridgeReader::ClearCoreFriends()
{
	FriendsBridgeEpoch = 0;
	CoreFriends.bValid = false;
}

void FAcBridgeReader::SampleRetailFriends(uint32 BridgeEpoch)
{
	if (FriendsBridgeEpoch != BridgeEpoch)
	{
		ClearCoreFriends();
		FriendsBridgeEpoch = BridgeEpoch;
		RetailFriendsSequence = 0;
		RetailFriends = {};
	}
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Friends) ||
		ReadBridgeFriends(RetailFriendsSequence, RetailFriends))
	{
		CoreFriends.bValid = false;
	}
}

bool FAcBridgeReader::HasCoreFriends() const
{
	return Shared && CoreFriends.bValid &&
		Shared->social_extension.friends.seq == RetailFriendsSequence;
}

void FAcBridgeReader::PublishCoreFriends(const AcCore::FShadowState& State)
{
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Friends) || CoreFriends.bValid ||
		!FriendsBridgeEpoch || !RetailFriends.bValid || !RetailFriends.bComplete ||
		RetailFriends.BridgeEpoch != FriendsBridgeEpoch || RetailFriends.PlayerIid != State.GetPlayerId())
	{
		return;
	}
	const auto& Friends = State.GetFriends();
	if (!Friends || Friends->size() != static_cast<size_t>(RetailFriends.Friends.Num()))
	{
		return;
	}
	FAcFriendsSnapshotState Projected = RetailFriends;
	TSet<FString> SeenNames;
	for (FAcFriendState& Row : Projected.Friends)
	{
		// Pair the wire membership with the retail action generation.
		const auto Found = Friends->find(Row.ObjectId);
		if (Found == Friends->end())
		{
			return;
		}
		Row.Name = AcBookCodePage::Decode(Found->second.Name);
		const FString FoldedName = Row.Name.ToLower();
		if (Row.Name.IsEmpty() || SeenNames.Contains(FoldedName))
		{
			return;
		}
		SeenNames.Add(FoldedName);
	}
	CoreFriends = MoveTemp(Projected);
}
