#include "AcBridgeReader.h"
#include "AcCore/AcShadowState.h"
#include "AcDomainSources.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeProgression.h"
#include "AcNativeContracts.h"
#include "AcRetailContracts.h"
#include "ac_bridge_protocol.h"

#include <bit>

static bool ProjectCoreContractRows(const AcCore::FContractTrackerState& Wire, FAcJournalSnapshotState& InOutJournal)
{
	const std::map<uint32_t, AcCore::FContractTracker>& Trackers = Wire.GetTrackers();
	const size_t RowCount = Trackers.size();
	if (RowCount != InOutJournal.SourceCount || RowCount != static_cast<size_t>(InOutJournal.Contracts.Num()))
	{
		return false;
	}
	for (FAcJournalContractState& Row : InOutJournal.Contracts)
	{
		const std::map<uint32_t, AcCore::FContractTracker>::const_iterator Found = Trackers.find(Row.ContractId);
		if (Found == Trackers.end())
		{
			return false;
		}
		const AcCore::FContractTracker& Tracker = Found->second;
		if (Tracker.Stage != Row.Stage ||
			std::bit_cast<uint64>(Tracker.TimeWhenDone) != std::bit_cast<uint64>(Row.TimeWhenDone) ||
			std::bit_cast<uint64>(Tracker.TimeWhenRepeats) != std::bit_cast<uint64>(Row.TimeWhenRepeats))
		{
			return false;
		}
		Row.ContractId = Tracker.ContractId;
		Row.Stage = Tracker.Stage;
		Row.TimeWhenDone = Tracker.TimeWhenDone;
		Row.TimeWhenRepeats = Tracker.TimeWhenRepeats;
	}
	InOutJournal.SourceCount = static_cast<uint32>(RowCount);
	return true;
}

void FAcBridgeReader::ClearCoreJournal()
{
	CoreJournalSequence = 0;
	SampledJournalSequence = 0;
	SampledJournalActionSequence = 0;
	SampledJournalRevision = 0;
	JournalBridgeEpoch = 0;
}

uint32 FAcBridgeReader::GetCoreJournalSequence() const
{
	return Shared && Shared->journal_extension.snapshot.seq == CoreJournalSequence ? CoreJournalSequence : 0;
}

bool FAcBridgeReader::HasCoreJournal() const
{
	return GetCoreJournalSequence() != 0u;
}

void FAcBridgeReader::PublishCoreJournal(const AcCore::FShadowState& State, uint32 BridgeEpoch)
{
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Contracts) || !Shared || !State.HasContractObservation())
	{
		ClearCoreJournal();
		return;
	}
	if (JournalBridgeEpoch != BridgeEpoch || (CoreJournalSequence && CoreJournal.PlayerIid != State.GetPlayerId()))
	{
		ClearCoreJournal();
		JournalBridgeEpoch = BridgeEpoch;
	}
	const AcCore::FContractTrackerState& Wire = State.GetContracts();
	const uint32 LiveSequence = Shared->journal_extension.snapshot.seq;
	const uint32 ActionSequence = Shared->contract_action_extension.state.seq;
	if (!LiveSequence || !ActionSequence || ((LiveSequence | ActionSequence) & 1u) || GetCoreJournalSequence() ||
		(LiveSequence == SampledJournalSequence && ActionSequence == SampledJournalActionSequence &&
			Wire.GetRevision() == SampledJournalRevision))
	{
		return;
	}
	FAcJournalSnapshotState Retail;
	uint32 Sequence = 0;
	if (!ReadBridgeJournal(Sequence, Retail) || Shared->contract_action_extension.state.seq != ActionSequence)
	{
		return;
	}
	SampledJournalSequence = Sequence;
	SampledJournalActionSequence = ActionSequence;
	SampledJournalRevision = Wire.GetRevision();
	CoreJournalSequence = 0;
	if (Retail.bValid && Retail.bComplete && !Retail.bOverflow &&
		Retail.ActionBridgeEpoch == BridgeEpoch && Retail.PlayerIid == State.GetPlayerId() &&
		ProjectCoreContractRows(Wire, Retail))
	{
		CoreJournal = MoveTemp(Retail);
		CoreJournalSequence = Sequence;
	}
}

bool FAcBridgeReader::ReadNativeJournal(uint32& InOutSequence, FAcJournalSnapshotState& Out) const
{
	FAcNativeContracts Contracts;
	if (!NativeEpoch || !AcLobbyNativeProgression::CopyContracts(*NativeLobby, InOutSequence, Contracts))
	{
		return false;
	}
	// A journal of the session's trackers, bound to its epoch and revision; each named from the portal's contract table
	// as the client's catalog names the bridge's rows (an id it lacks stays unnamed). It is complete only once the
	// login's whole table (0x0314) has arrived: updates before it do not certify the list (contract-tracker-events.md).
	const TSharedPtr<const AcRetailContracts::FContractTable> Table = AcRetailContracts::FindTable();
	Out = {};
	Out.bValid = true;
	Out.bComplete = Contracts.bHasTable;
	Out.Flags = AC_JOURNAL_VALID | (Contracts.bHasTable ? AC_JOURNAL_COMPLETE : 0u);
	Out.PlayerIid = Contracts.PlayerId;
	Out.ActionBridgeEpoch = NativeEpoch;
	Out.ActionPlayerEpoch = NativeEpoch;
	Out.Generation = InOutSequence;
	Out.SourceCount = static_cast<uint32>(Contracts.Rows.Num());
	Out.ClientTime = Contracts.ClientTime;
	Out.Contracts.Reserve(Contracts.Rows.Num());
	for (const FAcNativeContractRow& Source : Contracts.Rows)
	{
		FAcJournalContractState& Row = Out.Contracts.AddDefaulted_GetRef();
		Row.ContractId = Source.ContractId;
		Row.Stage = Source.Stage;
		Row.TimeWhenDone = Source.TimeWhenDone;
		Row.TimeWhenRepeats = Source.TimeWhenRepeats;
		Row.TimeOfServerUpdate = Source.TimeOfServerUpdate;
		if (Table)
		{
			const AcRetailContracts::FContractTable::const_iterator Found = Table->find(Source.ContractId);
			if (Found != Table->end())
			{
				AcRetailContracts::ApplyCatalog(Found->second, Row);
			}
		}
	}
	return true;
}
