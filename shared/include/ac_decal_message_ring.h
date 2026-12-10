#pragma once

#include "ac_decal_action_channel.h"
#include "ac_message_ring.h"

#include <cstring>

namespace AcDecal
{
	// The native session's message ring is larger than the retail bridge's (#5578). A sidecar that
	// attaches mid-session replays the ring to rebuild its state, which works only while the login
	// records are still in it. Measured native rates: about 50 B/s idle in town, about 0.55 KB/s in
	// steady combat, about 30 KB per landblock load; 64 MiB holds many hours of a busy session.
	// The section is pagefile-backed: its pages become resident only as records fill them.
	inline constexpr uint32_t NativeMessageDataBytes = 64u * 1024u * 1024u;

	// The late-attach replay log (#5578, re/wire/native-decal-actions.md "Late attach: the replay log"): the
	// records that define the session's current state, which a sidecar reading a wrapped ring asks for and
	// replays before it resumes at Cursor. Pagefile-backed like the ring: only a written log is resident.
	inline constexpr uint32_t NativeReplayLogBytes = 16u * 1024u * 1024u;

	enum : uint32_t
	{
		ReplayLogNone = 0,
		ReplayLogComplete = 1,
		ReplayLogOverflow = 2,
	};

	struct FNativeReplayLog
	{
		volatile uint32_t RequestId; // the sidecar's request, nonzero
		volatile uint32_t Sequence;  // odd while the transport writes the response
		volatile uint32_t ResponseId; // the request this response answers
		uint32_t Epoch;              // the ring epoch the log covers
		uint32_t Cursor;             // the ring commit cursor the log covers
		uint32_t Status;             // ReplayLogComplete or ReplayLogOverflow
		uint32_t RecordCount;
		uint32_t Bytes;              // the framed records' length in Data
		uint8_t Data[NativeReplayLogBytes]; // records framed and padded as ring records
	};

	struct FPlayerPose
	{
		uint32_t ObjectId = 0;
		uint32_t CellId = 0;
		float Origin[3]{};
		float Rotation[4]{1.0f, 0.0f, 0.0f, 0.0f}; // W, X, Y, Z
	};

	struct FPlayerPoseSnapshot
	{
		volatile uint32_t Sequence; // odd while the transport writes; zero-filled at attach
		FPlayerPose Pose;
	};

	// Native-only mapping. Selection, the clock, the busy state and the player pose are live snapshots.
	struct FNativeMessageSection
	{
		AcMessageRingHeader Header;
		uint8_t Data[NativeMessageDataBytes];
		volatile uint32_t SelectedObjectId;
		uint32_t Reserved;
		FNativeReplayLog ReplayLog;
		alignas(8) volatile long long GameClockBits; // synchronized double seconds, zero before sync
		// Decal's BusyState (high half) and BusyStateID (low half): the item move awaiting the server
		// (re/wire/decal-busy-state.md), zero when idle.
		alignas(8) volatile long long BusyStateBits;
		FPlayerPoseSnapshot PlayerPose;
	};

	static_assert((NativeMessageDataBytes & (NativeMessageDataBytes - 1u)) == 0u, "a power of two");
	static_assert(AC_MESSAGE_RING_MAX_PAYLOAD + sizeof(AcMessageRecord) + 8u < NativeMessageDataBytes / 4u,
		"a maximal record must leave the ring room for several more");
	static_assert(offsetof(FNativeMessageSection, Data) == sizeof(AcMessageRingHeader));
	static_assert(offsetof(FNativeMessageSection, SelectedObjectId) == sizeof(AcMessageRingHeader) + NativeMessageDataBytes);
	static_assert(offsetof(FNativeMessageSection, ReplayLog) == sizeof(AcMessageRingHeader) + NativeMessageDataBytes + 8u);
	static_assert(offsetof(FNativeMessageSection, ReplayLog) % 8u == 0u, "the replay log is 8-byte aligned");
	static_assert(offsetof(FNativeReplayLog, Data) == 32u);
	static_assert(offsetof(FNativeMessageSection, GameClockBits) == offsetof(FNativeMessageSection, ReplayLog) +
		32u + NativeReplayLogBytes);
	static_assert(offsetof(FNativeMessageSection, BusyStateBits) == offsetof(FNativeMessageSection, GameClockBits) + 8u);
	static_assert(sizeof(FPlayerPose) == 36u);
	static_assert(sizeof(FPlayerPoseSnapshot) == 40u);
	static_assert(offsetof(FNativeMessageSection, PlayerPose) == offsetof(FNativeMessageSection, BusyStateBits) + 8u);
	static_assert(sizeof(FNativeMessageSection) == offsetof(FNativeMessageSection, PlayerPose) + 40u);
	static_assert(sizeof(double) == 8u);

	inline void WritePlayerPose(FPlayerPoseSnapshot& Snapshot, const FPlayerPose& Pose)
	{
		const uint32_t Start = (Snapshot.Sequence + 1u) | 1u;
		Snapshot.Sequence = Start;
		_ReadWriteBarrier();
		Snapshot.Pose = Pose;
		_ReadWriteBarrier();
		Snapshot.Sequence = Start + 1u;
	}

	inline bool ReadPlayerPose(const FPlayerPoseSnapshot& Snapshot, FPlayerPose& OutPose)
	{
		const uint32_t Before = Snapshot.Sequence;
		_ReadWriteBarrier();
		if (Before & 1u)
		{
			return false;
		}
		const FPlayerPose Pose = Snapshot.Pose;
		_ReadWriteBarrier();
		if (Snapshot.Sequence != Before)
		{
			return false;
		}
		OutPose = Pose;
		return true;
	}

	inline void WriteGameClock(volatile long long& Slot, double Seconds)
	{
		long long Bits = 0;
		std::memcpy(&Bits, &Seconds, sizeof(Bits));
		// Compare-exchange is available to both the x86 and x64 builds.
		long long Previous = _InterlockedCompareExchange64(&Slot, 0, 0);
		for (;;)
		{
			const long long Observed = _InterlockedCompareExchange64(&Slot, Bits, Previous);
			if (Observed == Previous)
			{
				break;
			}
			Previous = Observed;
		}
	}

	struct FBusyState
	{
		EBusyState State = EBusyState::Idle;
		uint32_t ItemId = 0;
	};

	inline void WriteBusyState(volatile long long& Slot, const FBusyState& Busy)
	{
		const long long Bits = static_cast<long long>((static_cast<uint64_t>(Busy.State) << 32) | Busy.ItemId);
		long long Previous = _InterlockedCompareExchange64(&Slot, 0, 0);
		while (Previous != Bits)
		{
			const long long Observed = _InterlockedCompareExchange64(&Slot, Bits, Previous);
			if (Observed == Previous)
			{
				break;
			}
			Previous = Observed;
		}
	}

	inline FBusyState ReadBusyState(const FNativeMessageSection& Section)
	{
		const uint64_t Bits = static_cast<uint64_t>(
			_InterlockedCompareExchange64(const_cast<volatile long long*>(&Section.BusyStateBits), 0, 0));
		return {static_cast<EBusyState>(Bits >> 32), static_cast<uint32_t>(Bits)};
	}

	inline double ReadGameClock(const FNativeMessageSection& Section)
	{
		// The native section is mapped read/write. The aligned read also works in the x86 sidecar.
		const long long Bits = _InterlockedCompareExchange64(const_cast<volatile long long*>(&Section.GameClockBits), 0, 0);
		double Seconds = 0.0;
		std::memcpy(&Seconds, &Bits, sizeof(Seconds));
		return Seconds;
	}

	// The transport's side, between messages: frames each record as the ring does and publishes the response
	// under the sequence word. Each record is (sequence, direction, queue, bytes, size). False on overflow (the
	// transport's own, bOverflowed, or records that do not fit), which publishes ReplayLogOverflow with no records.
	template<typename RecordRangeType, typename RecordAccessorType>
	inline bool WriteReplayLog(FNativeReplayLog& Log, uint32_t RequestId, uint32_t Epoch, uint32_t Cursor,
		const RecordRangeType& Records, RecordAccessorType Accessor, bool bOverflowed = false)
	{
		const uint32_t Start = (Log.Sequence + 1u) | 1u;
		Log.Sequence = Start;
		_ReadWriteBarrier();
		uint32_t Offset = 0;
		uint32_t Count = 0;
		bool bComplete = !bOverflowed;
		for (const auto& Record : Records)
		{
			if (!bComplete)
			{
				break;
			}
			uint32_t Sequence = 0;
			uint8_t Direction = 0;
			uint16_t Queue = 0;
			const uint8_t* Bytes = nullptr;
			uint32_t Size = 0;
			Accessor(Record, Sequence, Direction, Queue, Bytes, Size);
			const uint32_t Framed = AcMessageRing_RecordBytes(Size);
			if (Size > AC_MESSAGE_RING_MAX_PAYLOAD || Framed > NativeReplayLogBytes - Offset)
			{
				bComplete = false;
				break;
			}
			AcMessageRecord Header{};
			Header.record_bytes = Framed;
			Header.payload_bytes = Size;
			Header.sequence = Sequence;
			Header.direction = Direction;
			Header.queue_id = Queue;
			std::memcpy(Log.Data + Offset, &Header, sizeof(Header));
			std::memcpy(Log.Data + Offset + sizeof(Header), Bytes, Size);
			std::memset(Log.Data + Offset + sizeof(Header) + Size, 0, Framed - sizeof(Header) - Size);
			Offset += Framed;
			++Count;
		}
		Log.Epoch = Epoch;
		Log.Cursor = Cursor;
		Log.Status = bComplete ? ReplayLogComplete : ReplayLogOverflow;
		Log.RecordCount = bComplete ? Count : 0u;
		Log.Bytes = bComplete ? Offset : 0u;
		Log.ResponseId = RequestId;
		_ReadWriteBarrier();
		Log.Sequence = Start + 1u;
		return bComplete;
	}

	// The sidecar's side: a stable copy of the response to RequestId, or false while it is absent or being
	// written. OutData receives the framed records.
	template<typename ByteVectorType>
	inline bool ReadReplayLog(const FNativeReplayLog& Log, uint32_t RequestId, uint32_t& OutEpoch, uint32_t& OutCursor,
		uint32_t& OutStatus, uint32_t& OutRecordCount, ByteVectorType& OutData)
	{
		const uint32_t Before = Log.Sequence;
		_ReadWriteBarrier();
		if ((Before & 1u) || Log.ResponseId != RequestId)
		{
			return false;
		}
		OutEpoch = Log.Epoch;
		OutCursor = Log.Cursor;
		OutStatus = Log.Status;
		OutRecordCount = Log.RecordCount;
		const uint32_t Bytes = Log.Bytes <= NativeReplayLogBytes ? Log.Bytes : 0u;
		OutData.assign(Log.Data, Log.Data + Bytes);
		_ReadWriteBarrier();
		return Log.Sequence == Before && Log.ResponseId == RequestId;
	}
}
