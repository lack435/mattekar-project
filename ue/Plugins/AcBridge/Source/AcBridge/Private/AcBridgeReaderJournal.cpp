#include "AcBridgeReader.h"
#include "AcBridgeReaderHelpers.h"
#include "AcBridgeReaderScratch.h"
#include "HAL/PlatformMisc.h"

#include <cstring>

bool FAcBridgeReader::ReadBridgeJournal(
	uint32& InOutLastSeq, FAcJournalSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr) *OutRejected = false;
	if (Shared == nullptr) return false;
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) *OutRejected = true;
		return false;
	}
	const AcJournalSnapshot& Source = Shared->journal_extension.snapshot;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq) return false;
		FPlatformMisc::MemoryBarrier();
		AcJournalSnapshot* Copy = GetScratch().GetJournal();
		FMemory::Memcpy(Copy, &Source, sizeof(AcJournalSnapshot));
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0 || Copy->seq != Seq0) continue;

		constexpr uint32 KnownFlags = AC_JOURNAL_VALID |
			AC_JOURNAL_COMPLETE | AC_JOURNAL_OVERFLOW;
		if (Copy->schema != AC_JOURNAL_SCHEMA ||
			Copy->byte_size != sizeof(AcJournalSnapshot) ||
			(Copy->flags & ~KnownFlags) != 0u ||
			Copy->_reserved[0] != 0u || Copy->_reserved[1] != 0u ||
			Copy->contract_count > AC_JOURNAL_MAX_CONTRACTS ||
			Copy->contract_count > Copy->source_count ||
			Copy->overflow_count != Copy->source_count - Copy->contract_count ||
			((Copy->flags & AC_JOURNAL_OVERFLOW) != 0u) != (Copy->overflow_count != 0u) ||
			!FMath::IsFinite(Copy->client_time))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}

		FAcJournalSnapshotState Tmp;
		Tmp.bValid = (Copy->flags & AC_JOURNAL_VALID) != 0u;
		Tmp.bComplete = (Copy->flags & AC_JOURNAL_COMPLETE) != 0u;
		Tmp.bOverflow = (Copy->flags & AC_JOURNAL_OVERFLOW) != 0u;
		Tmp.Flags = Copy->flags;
		Tmp.PlayerIid = Copy->player_iid;
		bool bActionCoherent = false;
		AcContractActionState Action{};
		for (int32 ActionAttempt = 0; ActionAttempt < 8; ++ActionAttempt)
		{
			const AcContractActionState& SourceAction =
				Shared->contract_action_extension.state;
			const uint32 ActionSeq0 = SourceAction.seq;
			if (ActionSeq0 == 0u || (ActionSeq0 & 1u) != 0u) continue;
			FPlatformMisc::MemoryBarrier();
			Action = SourceAction;
			FPlatformMisc::MemoryBarrier();
			if (SourceAction.seq == ActionSeq0 && Action.seq == ActionSeq0)
			{
				bActionCoherent = true;
				break;
			}
		}
		if (!bActionCoherent || Action.schema != AC_CONTRACT_ACTION_STATE_SCHEMA ||
			Action.byte_size != sizeof(AcContractActionState) ||
			Action.bridge_epoch == 0u || Action.player_epoch == 0u ||
			Action._reserved[0] != 0u || Action._reserved[1] != 0u ||
			Action.player_iid != Tmp.PlayerIid)
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}
		Tmp.ActionBridgeEpoch = Action.bridge_epoch;
		Tmp.ActionPlayerEpoch = Action.player_epoch;
		Tmp.Generation = (static_cast<uint64>(Copy->generation_hi) << 32) |
			Copy->generation_lo;
		Tmp.ObservedFrame = (static_cast<uint64>(Copy->observed_frame_hi) << 32) |
			Copy->observed_frame_lo;
		Tmp.SourceCount = Copy->source_count;
		Tmp.OverflowCount = Copy->overflow_count;
		Tmp.ClientTime = Copy->client_time;
		if ((Tmp.bValid && (!Tmp.bComplete || Tmp.PlayerIid == 0u || Tmp.Generation == 0u)) ||
			(!Tmp.bValid && (Tmp.bComplete || Tmp.bOverflow || Tmp.PlayerIid != 0u ||
				Copy->source_count != 0u || Copy->contract_count != 0u ||
				Copy->overflow_count != 0u || Copy->client_time != 0.0)))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}

		constexpr uint32 KnownContractFlags = AC_JOURNAL_CONTRACT_METADATA_VALID |
			AC_JOURNAL_CONTRACT_NAME_TRUNCATED |
			AC_JOURNAL_CONTRACT_DESCRIPTION_TRUNCATED |
			AC_JOURNAL_CONTRACT_PROGRESS_TRUNCATED |
			AC_JOURNAL_CONTACT_START_TRUNCATED |
			AC_JOURNAL_CONTACT_END_TRUNCATED |
			AC_JOURNAL_CONTRACT_TIMER_DEFINED |
			AC_JOURNAL_CONTRACT_REPEATABLE;
		TSet<uint32> SeenIds;
		Tmp.Contracts.Reserve(static_cast<int32>(Copy->contract_count));
		for (uint32 Index = 0u; Index < Copy->contract_count; ++Index)
		{
			const AcJournalContract& SourceContract = Copy->contracts[Index];
			const bool bMetadata =
				(SourceContract.flags & AC_JOURNAL_CONTRACT_METADATA_VALID) != 0u;
			if (SourceContract.contract_id == 0u || SeenIds.Contains(SourceContract.contract_id) ||
				(SourceContract.flags & ~KnownContractFlags) != 0u ||
				SourceContract._reserved[0] != 0u || SourceContract._reserved[1] != 0u ||
				!FMath::IsFinite(SourceContract.time_when_done) ||
				!FMath::IsFinite(SourceContract.time_when_repeats) ||
				!FMath::IsFinite(SourceContract.time_of_server_update) ||
				std::memchr(SourceContract.name, 0, AC_JOURNAL_CONTRACT_NAME_MAX) == nullptr ||
				std::memchr(SourceContract.description, 0, AC_JOURNAL_CONTRACT_DESC_MAX) == nullptr ||
				std::memchr(SourceContract.description_progress, 0,
					AC_JOURNAL_CONTRACT_DESC_MAX) == nullptr ||
				std::memchr(SourceContract.contact_start_name, 0,
					AC_JOURNAL_CONTACT_NAME_MAX) == nullptr ||
				std::memchr(SourceContract.contact_end_name, 0,
					AC_JOURNAL_CONTACT_NAME_MAX) == nullptr ||
				(!bMetadata && (SourceContract.flags != 0u || SourceContract.name[0] != 0 ||
					SourceContract.description[0] != 0 ||
					SourceContract.description_progress[0] != 0 ||
					SourceContract.contact_start_name[0] != 0 ||
					SourceContract.contact_end_name[0] != 0 ||
					SourceContract.contact_start_cell_id != 0u ||
					SourceContract.contact_end_cell_id != 0u ||
					SourceContract.quest_cell_id != 0u)))
			{
				if (OutRejected != nullptr) *OutRejected = true;
				return false;
			}
			SeenIds.Add(SourceContract.contract_id);
			FAcJournalContractState Contract;
			Contract.ContractId = SourceContract.contract_id;
			Contract.Stage = SourceContract.stage;
			Contract.Flags = SourceContract.flags;
			Contract.ContactStartCellId = SourceContract.contact_start_cell_id;
			Contract.ContactEndCellId = SourceContract.contact_end_cell_id;
			Contract.QuestCellId = SourceContract.quest_cell_id;
			Contract.TimeWhenDone = SourceContract.time_when_done;
			Contract.TimeWhenRepeats = SourceContract.time_when_repeats;
			Contract.TimeOfServerUpdate = SourceContract.time_of_server_update;
			Contract.Name = AcCopyInlineName(SourceContract.name, AC_JOURNAL_CONTRACT_NAME_MAX);
			Contract.Description = AcCopyInlineName(
				SourceContract.description, AC_JOURNAL_CONTRACT_DESC_MAX);
			Contract.DescriptionProgress = AcCopyInlineName(
				SourceContract.description_progress, AC_JOURNAL_CONTRACT_DESC_MAX);
			Contract.ContactStartName = AcCopyInlineName(
				SourceContract.contact_start_name, AC_JOURNAL_CONTACT_NAME_MAX);
			Contract.ContactEndName = AcCopyInlineName(
				SourceContract.contact_end_name, AC_JOURNAL_CONTACT_NAME_MAX);
			Tmp.Contracts.Add(MoveTemp(Contract));
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}
