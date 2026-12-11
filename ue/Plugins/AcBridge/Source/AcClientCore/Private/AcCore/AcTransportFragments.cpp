#include "AcCore/AcTransportFragments.h"

#include "AcCore/AcByteReader.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

namespace AcCore
{
	static constexpr uint64_t EphemeralFlag = uint64_t{1} << 63;
	static constexpr uint64_t EphemeralSequenceMask = 0x00FF0000FFFFFFFFull;
	static constexpr size_t MaxBufferedBytes = 4 * 1024 * 1024;
	static constexpr size_t MaxIncompleteIdentities = 1024;
	static constexpr size_t MaxEphemeralReceipts = 4096;
	static constexpr double EphemeralLifetime = 5.0;

	static bool IsFragmentValid(const FTransportFragment& Fragment)
	{
		return Fragment.Index < Fragment.Count && !Fragment.Bytes.empty() &&
			Fragment.Bytes.size() <= TransportFragmentPayloadSize &&
			(Fragment.Index + 1 == Fragment.Count || Fragment.Bytes.size() == TransportFragmentPayloadSize);
	}

	bool DecodeTransportFragment(const uint8_t* Data, size_t Size, FTransportFragment& OutFragment,
		size_t& OutConsumed)
	{
		OutFragment = {};
		OutConsumed = 0;
		FByteReader Reader(Data, Size);
		FTransportFragment Fragment;
		uint32_t IdLow = 0;
		uint32_t IdHigh = 0;
		uint16_t WireSize = 0;
		Reader.ReadU32(IdLow);
		Reader.ReadU32(IdHigh);
		Reader.ReadU16(Fragment.Count);
		Reader.ReadU16(WireSize);
		Reader.ReadU16(Fragment.Index);
		Reader.ReadU16(Fragment.QueueId);
		if (Reader.HasFailed() || WireSize <= TransportFragmentHeaderSize || WireSize > TransportFlowBodySize)
		{
			return false;
		}

		const uint8_t* Bytes = nullptr;
		const size_t PayloadSize = WireSize - TransportFragmentHeaderSize;
		if (!Reader.ReadBytes(PayloadSize, Bytes))
		{
			return false;
		}
		Fragment.BlobId = (static_cast<uint64_t>(IdHigh) << 32) | IdLow;
		Fragment.Bytes.assign(Bytes, Bytes + PayloadSize);
		if (!IsFragmentValid(Fragment))
		{
			return false;
		}
		OutFragment = std::move(Fragment);
		OutConsumed = WireSize;
		return true;
	}

	bool AppendTransportFragment(const FTransportFragment& Fragment, std::vector<uint8_t>& OutBytes)
	{
		if (!IsFragmentValid(Fragment))
		{
			return false;
		}
		const uint16_t WireSize = static_cast<uint16_t>(TransportFragmentHeaderSize + Fragment.Bytes.size());
		const size_t Offset = OutBytes.size();
		OutBytes.resize(Offset + WireSize);
		uint8_t* Output = OutBytes.data() + Offset;
		std::memcpy(Output, &Fragment.BlobId, 8);
		std::memcpy(Output + 8, &Fragment.Count, 2);
		std::memcpy(Output + 10, &WireSize, 2);
		std::memcpy(Output + 12, &Fragment.Index, 2);
		std::memcpy(Output + 14, &Fragment.QueueId, 2);
		std::copy(Fragment.Bytes.begin(), Fragment.Bytes.end(), Output + TransportFragmentHeaderSize);
		return true;
	}

	bool SplitTransportMessage(uint64_t BlobId, const FTransportMessage& Message,
		std::vector<FTransportFragment>& OutFragments)
	{
		OutFragments.clear();
		if (Message.Bytes.empty() || Message.Bytes.size() >
			TransportFragmentPayloadSize * std::numeric_limits<uint16_t>::max())
		{
			return false;
		}

		const uint16_t Count = static_cast<uint16_t>(
			(Message.Bytes.size() + TransportFragmentPayloadSize - 1) / TransportFragmentPayloadSize);
		OutFragments.reserve(Count);
		for (uint16_t Index = 0; Index < Count; ++Index)
		{
			const size_t Offset = Index * TransportFragmentPayloadSize;
			const size_t Length = std::min(TransportFragmentPayloadSize, Message.Bytes.size() - Offset);
			const uint8_t* Start = Message.Bytes.data() + Offset;
			OutFragments.push_back({BlobId, Count, Index, Message.QueueId, {Start, Start + Length}});
		}
		return true;
	}

	static bool IsStampNewer(uint64_t CandidateId, uint64_t PreviousId)
	{
		const uint16_t Candidate = static_cast<uint16_t>(CandidateId >> 32);
		const uint16_t Previous = static_cast<uint16_t>(PreviousId >> 32);
		// Retail reverses the numeric comparison at (and beyond) half the range.
		return Candidate > Previous ? Candidate - Previous < 0x8000 : Previous - Candidate >= 0x8000;
	}

	std::optional<FTransportMessage> FTransportReassembly::Accept(const FTransportFragment& Fragment, double Now)
	{
		if (!IsFragmentValid(Fragment))
		{
			return std::nullopt;
		}
		Expire(Now);
		const bool bEphemeral = (Fragment.BlobId & EphemeralFlag) != 0;
		const uint64_t Key = bEphemeral ? EphemeralFlag | (Fragment.BlobId & EphemeralSequenceMask) : Fragment.BlobId;
		const auto Receipt = bEphemeral ? Completed.find(Key) : Completed.end();
		if (Receipt != Completed.end() && !IsStampNewer(Fragment.BlobId, Receipt->second.BlobId))
		{
			return std::nullopt;
		}
		auto Position = Pending.find(Key);
		const bool bReplace = Position != Pending.end() && Position->second.BlobId != Fragment.BlobId;
		if (bReplace && !IsStampNewer(Fragment.BlobId, Position->second.BlobId))
		{
			return std::nullopt;
		}

		const bool bLast = Fragment.Index + 1 == Fragment.Count;
		const size_t Offset = Fragment.Index * TransportFragmentPayloadSize;
		if (Position == Pending.end() || bReplace)
		{
			const size_t Capacity = bLast ? Offset + Fragment.Bytes.size() :
				Fragment.Count * TransportFragmentPayloadSize;
			const size_t ReplacedSize = bReplace ? Position->second.Bytes.size() : 0;
			if (Capacity > MaxBufferedBytes - BufferedBytes + ReplacedSize ||
				(!bReplace && Pending.size() >= MaxIncompleteIdentities))
			{
				return std::nullopt;
			}
			FPending Fresh;
			Fresh.BlobId = Fragment.BlobId;
			Fresh.QueueId = Fragment.QueueId;
			Fresh.Remaining = Fragment.Count;
			Fresh.Arrived.resize(Fragment.Count);
			Fresh.Bytes.resize(Capacity);
			if (bEphemeral)
			{
				Fresh.Expiry = Now + EphemeralLifetime;
			}
			Position = Pending.insert_or_assign(Key, std::move(Fresh)).first;
			BufferedBytes = BufferedBytes - ReplacedSize + Capacity;
			if (Receipt != Completed.end())
			{
				ForgetCompleted(Receipt);
			}
		}

		FPending& Blob = Position->second;
		if (Blob.QueueId != Fragment.QueueId || Blob.Arrived.size() != Fragment.Count ||
			Blob.Arrived[Fragment.Index])
		{
			return std::nullopt;
		}
		std::copy(Fragment.Bytes.begin(), Fragment.Bytes.end(), Blob.Bytes.data() + Offset);
		Blob.Arrived[Fragment.Index] = true;
		if (bLast)
		{
			Blob.FinalSize = Offset + Fragment.Bytes.size();
		}
		if (--Blob.Remaining != 0)
		{
			return std::nullopt;
		}

		BufferedBytes -= Blob.Bytes.size();
		Blob.Bytes.resize(Blob.FinalSize);
		FTransportMessage Message{Blob.QueueId, std::move(Blob.Bytes)};
		if (Blob.Expiry)
		{
			Completed.emplace(Key, FEphemeralReceipt{Blob.BlobId, *Blob.Expiry});
			CompletedExpiries.emplace(*Blob.Expiry, Key);
			if (Completed.size() > MaxEphemeralReceipts)
			{
				ForgetCompleted(Completed.find(CompletedExpiries.begin()->second));
			}
		}
		Pending.erase(Position);
		return Message;
	}

	void FTransportReassembly::ForgetCompleted(std::map<uint64_t, FEphemeralReceipt>::iterator Receipt)
	{
		CompletedExpiries.erase({Receipt->second.Expiry, Receipt->first});
		Completed.erase(Receipt);
	}

	void FTransportReassembly::Expire(double Now)
	{
		while (!CompletedExpiries.empty() && Now >= CompletedExpiries.begin()->first)
		{
			ForgetCompleted(Completed.find(CompletedExpiries.begin()->second));
		}
		for (auto Position = Pending.begin(); Position != Pending.end();)
		{
			if (Position->second.Expiry && Now >= *Position->second.Expiry)
			{
				BufferedBytes -= Position->second.Bytes.size();
				Position = Pending.erase(Position);
			}
			else
			{
				++Position;
			}
		}
	}

	std::optional<double> FTransportReassembly::NextExpiry() const
	{
		std::optional<double> Next;
		if (!CompletedExpiries.empty())
		{
			Next = CompletedExpiries.begin()->first;
		}
		for (const auto& Entry : Pending)
		{
			const std::optional<double>& Expiry = Entry.second.Expiry;
			if (Expiry && (!Next || *Expiry < *Next))
			{
				Next = Expiry;
			}
		}
		return Next;
	}
}
