#include "AcBridgeReader.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// The sound ring's drain (#5819): the bridge's shared ring starts a new epoch at its current sequence and keeps a slot
// clear of the writer; the native session's atomic copy reads a new session from its start and uses every slot.

struct FAcSoundRingReadTestAccess
{
	static uint32 Read(const AcSoundEvents& Ring, uint32& InOutLastSeq, uint32& InOutEpoch, TArray<AcSoundEvent>& Out,
		FAcSoundRingStats& OutStats, bool bAtomicCopy)
	{
		return FAcBridgeReader::ReadSoundRing(Ring, InOutLastSeq, InOutEpoch, Out, OutStats, bAtomicCopy);
	}

	/** Native frames 10 to 13, whose copies held the session's sounds below 2, 5, 5 and 9: the frame of the sound
	 *  with Ordinal (bTruncated: older frames' copies were dropped from the history). */
	static uint64 FrameOf(uint32 Ordinal, bool bTruncated = false)
	{
		const TArray<FAcBridgeReader::FNativeFrameCopy> Copies{{10, 2}, {11, 5}, {12, 5}, {13, 9}};
		return FAcBridgeReader::FindNativeFrameAt(Copies, bTruncated, Ordinal);
	}

	static uint64 FrameWithNoHistory()
	{
		return FAcBridgeReader::FindNativeFrameAt({}, false, 3);
	}
};

static void WriteSounds(AcSoundEvents& Ring, uint32 Count)
{
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		Ring.events[Ring.seq % AC_BRIDGE_MAX_SOUND_EVENTS].sound_id = 0x0A000000u + Ring.seq;
		++Ring.seq;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSoundRingReadTest, "Mattekar.Audio.SoundRingRead",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSoundRingReadTest::RunTest(const FString& Parameters)
{
	using Access = FAcSoundRingReadTestAccess;
	TUniquePtr<AcSoundEvents> Ring = MakeUnique<AcSoundEvents>();
	Ring->epoch = 7;
	WriteSounds(*Ring, 3);
	TArray<AcSoundEvent> Out;
	FAcSoundRingStats Stats;

	// A new session's copy: the first read takes the epoch from the ring's start, and the next delivers what it held.
	uint32 LastSeq = ~0u;
	uint32 Epoch = 0;
	TestEqual(TEXT("a new epoch delivers nothing on its first read"), Access::Read(*Ring, LastSeq, Epoch, Out, Stats, true),
		0u);
	TestEqual(TEXT("and takes the session's epoch"), Epoch, 7u);
	TestEqual(TEXT("an atomic copy is read from its start"), Access::Read(*Ring, LastSeq, Epoch, Out, Stats, true), 3u);
	TestEqual(TEXT("its first sound included"), Out[0].sound_id, 0x0A000000u);

	// Lapped by one: every slot of the copy is readable, so only the overwritten sound is lost.
	Out.Reset();
	WriteSounds(*Ring, AC_BRIDGE_MAX_SOUND_EVENTS + 1);
	TestEqual(TEXT("a lapped copy delivers the whole ring"), Access::Read(*Ring, LastSeq, Epoch, Out, Stats, true),
		static_cast<uint32>(AC_BRIDGE_MAX_SOUND_EVENTS));
	TestEqual(TEXT("losing only the sound it overwrote"), Stats.ReaderDropped, 1u);
	TestEqual(TEXT("oldest first"), Out[0].sound_id, 0x0A000000u + Ring->seq - AC_BRIDGE_MAX_SOUND_EVENTS);

	// The bridge's shared ring: a new epoch starts at the current sequence, and a lap keeps a slot clear of the writer.
	LastSeq = ~0u;
	Epoch = 0;
	Out.Reset();
	TestEqual(TEXT("a new bridge epoch delivers nothing"), Access::Read(*Ring, LastSeq, Epoch, Out, Stats, false), 0u);
	TestEqual(TEXT("and does not replay the ring"), LastSeq, Ring->seq);
	WriteSounds(*Ring, AC_BRIDGE_MAX_SOUND_EVENTS);
	TestEqual(TEXT("a shared ring lapped to its size leaves the writer's slot"),
		Access::Read(*Ring, LastSeq, Epoch, Out, Stats, false), static_cast<uint32>(AC_BRIDGE_MAX_SOUND_EVENTS - 1));

	// A native sound belongs to the first frame whose copy of the session held it, not the frame that drains it.
	TestEqual(TEXT("held by the session's first copy: its frame"), Access::FrameOf(0), 10ull);
	TestEqual(TEXT("observed between two copies: the later frame"), Access::FrameOf(2), 11ull);
	TestEqual(TEXT("the last sound a copy held: that frame"), Access::FrameOf(4), 11ull);
	TestEqual(TEXT("a copy that held nothing new is passed over"), Access::FrameOf(5), 13ull);
	TestEqual(TEXT("observed after the newest copy: the next frame"), Access::FrameOf(9), 14ull);
	TestEqual(TEXT("held by the oldest copy kept, with older ones dropped: older than it"), Access::FrameOf(0, true),
		9ull);
	TestEqual(TEXT("no frames yet: no frame"), Access::FrameWithNoHistory(), 0ull);
	return true;
}

#endif
