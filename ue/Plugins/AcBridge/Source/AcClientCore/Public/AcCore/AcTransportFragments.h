#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace AcCore
{
	constexpr size_t TransportFragmentHeaderSize = 16;
	constexpr size_t TransportFragmentPayloadSize = 448;
	constexpr size_t TransportFlowBodySize = TransportFragmentHeaderSize + TransportFragmentPayloadSize;

	struct FTransportFragment
	{
		uint64_t BlobId = 0;
		uint16_t Count = 0;
		uint16_t Index = 0;
		uint16_t QueueId = 0;
		std::vector<uint8_t> Bytes;
	};

	struct FTransportMessage
	{
		uint16_t QueueId = 0;
		std::vector<uint8_t> Bytes;
	};

	// Consume one fragment, leaving any following fragments untouched.
	bool DecodeTransportFragment(const uint8_t* Data, size_t Size, FTransportFragment& OutFragment,
		size_t& OutConsumed);
	bool AppendTransportFragment(const FTransportFragment& Fragment, std::vector<uint8_t>& OutBytes);
	bool SplitTransportMessage(uint64_t BlobId, const FTransportMessage& Message,
		std::vector<FTransportFragment>& OutFragments);

	// One receiver. The packet layer filters duplicate packet sequences before this boundary.
	class FTransportReassembly final
	{
	public:
		std::optional<FTransportMessage> Accept(const FTransportFragment& Fragment, double Now);
		void Expire(double Now);
		std::optional<double> NextExpiry() const;

	private:
		struct FPending
		{
			uint64_t BlobId = 0;
			uint16_t QueueId = 0;
			uint16_t Remaining = 0;
			size_t FinalSize = 0;
			std::optional<double> Expiry;
			std::vector<bool> Arrived;
			std::vector<uint8_t> Bytes;
		};

		struct FEphemeralReceipt
		{
			uint64_t BlobId = 0;
			double Expiry = 0;
		};

		void ForgetCompleted(std::map<uint64_t, FEphemeralReceipt>::iterator Receipt);

		// Ordinary and ephemeral identities can have the same numeric sequence key.
		std::map<uint64_t, FPending> Pending;
		// Completed ephemeral stamps suppress obsolete fragments without taking an incomplete slot.
		std::map<uint64_t, FEphemeralReceipt> Completed;
		std::set<std::pair<double, uint64_t>> CompletedExpiries;
		size_t BufferedBytes = 0;
	};
}
