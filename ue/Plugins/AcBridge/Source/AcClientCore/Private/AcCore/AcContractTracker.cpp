#include "AcCore/AcContractTracker.h"
#include "AcCore/AcByteReader.h"

#include <utility>

namespace AcCore
{
	static constexpr size_t PayloadOffset = 16;
	static constexpr size_t TrackerTableEntrySize = 32;

	static bool ReadContractTracker(FByteReader& Reader, FContractTracker& OutTracker)
	{
		return Reader.ReadU32(OutTracker.Version)
			&& Reader.ReadU32(OutTracker.ContractId)
			&& OutTracker.ContractId != 0
			&& Reader.ReadU32(OutTracker.Stage)
			&& Reader.ReadF64(OutTracker.TimeWhenDone)
			&& Reader.ReadF64(OutTracker.TimeWhenRepeats);
	}

	bool DecodeContractTrackerTable(const uint8_t* Message, size_t Size, FContractTrackerTable& OutTable)
	{
		OutTable = {};
		FContractTrackerTable Table;
		if (!DecodeGameEventEnvelope(Message, Size, Table.Envelope)
			|| Table.Envelope.EventType != ContractTrackerTableEventType)
		{
			return false;
		}

		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		uint16_t Count = 0;
		if (!Reader.ReadU16(Count) || !Reader.ReadU16(Table.BucketCount)
			|| (Count != 0 && Table.BucketCount == 0)
			|| Count > Reader.GetRemaining() / TrackerTableEntrySize)
		{
			return false;
		}

		for (uint16_t Index = 0; Index < Count; ++Index)
		{
			uint32_t Key = 0;
			FContractTracker Tracker;
			if (!Reader.ReadU32(Key) || !ReadContractTracker(Reader, Tracker)
				|| Key != Tracker.ContractId || !Table.Trackers.try_emplace(Key, Tracker).second)
			{
				return false;
			}
		}
		OutTable = std::move(Table);
		return true;
	}

	bool DecodeContractTrackerUpdate(const uint8_t* Message, size_t Size, FContractTrackerUpdate& OutUpdate)
	{
		OutUpdate = {};
		FContractTrackerUpdate Update;
		if (!DecodeGameEventEnvelope(Message, Size, Update.Envelope)
			|| Update.Envelope.EventType != ContractTrackerUpdateEventType)
		{
			return false;
		}

		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		if (!ReadContractTracker(Reader, Update.Tracker)
			|| !Reader.ReadU32(Update.RemoveFlag)
			|| !Reader.ReadU32(Update.DisplayFlag))
		{
			return false;
		}
		OutUpdate = Update;
		return true;
	}

	void FContractTrackerState::Apply(const FContractTrackerTable& Table)
	{
		Trackers = Table.Trackers;
		bHasTable = true;
		++Revision;
	}

	void FContractTrackerState::Apply(const FContractTrackerUpdate& Update)
	{
		++Revision;
		const FContractTracker& Tracker = Update.Tracker;
		const auto [Position, bInserted] = Trackers.try_emplace(Tracker.ContractId, Tracker);
		if (bInserted)
		{
			return;
		}
		if (Update.RemoveFlag != 0)
		{
			Trackers.erase(Position);
			return;
		}
		Position->second.Stage = Tracker.Stage;
		Position->second.TimeWhenDone = Tracker.TimeWhenDone;
		Position->second.TimeWhenRepeats = Tracker.TimeWhenRepeats;
	}

	const FContractTracker* FContractTrackerState::FindTracker(uint32_t ContractId) const
	{
		const std::map<uint32_t, FContractTracker>::const_iterator Position = Trackers.find(ContractId);
		return Position != Trackers.end() ? &Position->second : nullptr;
	}
}
