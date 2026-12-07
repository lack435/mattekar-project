#include "AcBridgeReader.h"

#include "AcCore/AcShadowState.h"
#include "AcDomainSources.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeProgression.h"
#include "AcNativeTitles.h"
#include "Containers/Set.h"

void FAcBridgeReader::ClearCoreTitles()
{
	TitlesBridgeEpoch = 0;
	CoreTitles.bValid = false;
}

void FAcBridgeReader::SampleRetailTitles(uint32 BridgeEpoch)
{
	if (TitlesBridgeEpoch != BridgeEpoch)
	{
		ClearCoreTitles();
		TitlesBridgeEpoch = BridgeEpoch;
		RetailTitlesSequence = 0;
		RetailTitles = {};
	}
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Titles) ||
		ReadBridgeTitles(RetailTitlesSequence, RetailTitles))
	{
		CoreTitles.bValid = false;
	}
}

bool FAcBridgeReader::HasCoreTitles() const
{
	return CoreTitles.bValid && (NativeLobby ||
		(Shared && Shared->title_extension.snapshot.seq == RetailTitlesSequence));
}

template <typename ContainerType>
static bool AreTitleIdsCoherent(const ContainerType& Titles, uint32 DisplayTitleId)
{
	TSet<uint32> Seen;
	for (const uint32 TitleId : Titles)
	{
		if (!TitleId || Seen.Contains(TitleId))
		{
			return false;
		}
		Seen.Add(TitleId);
	}
	return !DisplayTitleId || Seen.Contains(DisplayTitleId);
}

void FAcBridgeReader::RefreshNativeTitles()
{
	FAcNativeTitleSnapshot Snapshot;
	uint32 Revision = NativeTitleRevision;
	if (!AcLobbyNativeProgression::CopyTitles(*NativeLobby, Revision, Snapshot) || Snapshot.PlayerId != NativeFrame->header.player_object_id)
	{
		return;
	}
	NativeTitleRevision = Revision;
	if (!AreTitleIdsCoherent(Snapshot.TitleIds, Snapshot.DisplayTitleId))
	{
		ClearCoreTitles();
		return;
	}
	CoreTitles = {};
	CoreTitles.bValid = CoreTitles.bComplete = true;
	CoreTitles.Flags = AC_TITLE_SNAPSHOT_VALID | AC_TITLE_SNAPSHOT_COMPLETE;
	CoreTitles.BridgeEpoch = CoreTitles.PlayerEpoch = NativeEpoch;
	CoreTitles.PlayerIid = Snapshot.PlayerId;
	CoreTitles.Generation = Revision;
	CoreTitles.ObservedFrame = NativeFrame->header.frame_index;
	CoreTitles.DisplayTitleId = Snapshot.DisplayTitleId;
	CoreTitles.TitleIds = MoveTemp(Snapshot.TitleIds);
	if (++NativeTitleSequence == 0)
	{
		++NativeTitleSequence;
	}
}

void FAcBridgeReader::PublishCoreTitles(const AcCore::FShadowState& State)
{
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Titles) || CoreTitles.bValid ||
		!TitlesBridgeEpoch || !RetailTitles.bValid || !RetailTitles.bComplete ||
		RetailTitles.BridgeEpoch != TitlesBridgeEpoch || RetailTitles.PlayerIid != State.GetPlayerId())
	{
		return;
	}
	const std::optional<AcCore::FCharacterTitleTable>& Table = State.GetTitles();
	// A newer add or selection can reach the ring before the retail mailbox
	// generation changes. Wait for that generation before offering the action.
	if (!Table || Table->DisplayTitleId != RetailTitles.DisplayTitleId ||
		Table->TitleIds.size() != static_cast<size_t>(RetailTitles.TitleIds.Num()))
	{
		return;
	}
	if (!AreTitleIdsCoherent(Table->TitleIds, Table->DisplayTitleId))
	{
		return;
	}
	CoreTitles = RetailTitles;
	CoreTitles.TitleIds.Reset(RetailTitles.TitleIds.Num());
	CoreTitles.TitleIds.Append(Table->TitleIds.data(), RetailTitles.TitleIds.Num());
	CoreTitles.DisplayTitleId = Table->DisplayTitleId;
}
