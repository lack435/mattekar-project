#pragma once

#include "AcCore/AcGameEnvelopes.h"

#include <cstddef>
#include <cstdint>
#include <map>

namespace AcCore
{
	inline constexpr uint32_t ContractTrackerTableEventType = 0x0314;
	inline constexpr uint32_t ContractTrackerUpdateEventType = 0x0315;

	struct FContractTracker
	{
		uint32_t Version = 0;
		uint32_t ContractId = 0;
		uint32_t Stage = 0;
		double TimeWhenDone = 0.0;
		double TimeWhenRepeats = 0.0;
	};

	struct FContractTrackerTable
	{
		FGameEventEnvelope Envelope;
		uint16_t BucketCount = 0;
		std::map<uint32_t, FContractTracker> Trackers;
	};

	struct FContractTrackerUpdate
	{
		FGameEventEnvelope Envelope;
		FContractTracker Tracker;
		uint32_t RemoveFlag = 0;
		uint32_t DisplayFlag = 0;
	};

	bool DecodeContractTrackerTable(const uint8_t* Message, size_t Size, FContractTrackerTable& OutTable);
	bool DecodeContractTrackerUpdate(const uint8_t* Message, size_t Size, FContractTrackerUpdate& OutUpdate);

	class FContractTrackerState final
	{
	public:
		void Apply(const FContractTrackerTable& Table);
		void Apply(const FContractTrackerUpdate& Update);

		bool HasTable() const { return bHasTable; }
		size_t GetTrackerCount() const { return Trackers.size(); }
		uint64_t GetRevision() const { return Revision; }
		const std::map<uint32_t, FContractTracker>& GetTrackers() const { return Trackers; }
		const FContractTracker* FindTracker(uint32_t ContractId) const;

	private:
		std::map<uint32_t, FContractTracker> Trackers;
		uint64_t Revision = 0;
		bool bHasTable = false;
	};
}
