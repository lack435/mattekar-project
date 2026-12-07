#include "AcBridgeReader.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"

#include <limits>

namespace AcParticleReaderTestPrivate
{
	struct FFixture
	{
		// Both protocol aggregates are too large for the automation thread's stack.
		TUniquePtr<AcParticleFrame> Frame = MakeUnique<AcParticleFrame>();
		TUniquePtr<AcParticleEvents> Ring = MakeUnique<AcParticleEvents>();
		FAcParticleEventCursor Cursor;
		FAcParticleEventBatch Batch;

		FFixture()
		{
			FMemory::Memzero(Frame.Get(), sizeof(AcParticleFrame));
			FMemory::Memzero(Ring.Get(), sizeof(AcParticleEvents));
			Frame->epoch = Ring->epoch = 7;
			Frame->flags = AC_PARTICLE_FRAME_READY | AC_PARTICLE_FRAME_CLOCK_VALID;
			Ring->flags = AC_PARTICLE_EVENTS_READY;
			Ring->dropped = 1;
			Ring->faults = 2;
			Ring->registry_overflow = 3;
			Ring->thread_mismatch = 4;
			PairCaptureCounters();
		}

		void PairCaptureCounters()
		{
			Frame->dropped = Ring->dropped;
			Frame->faults = Ring->faults;
			Frame->registry_overflow = Ring->registry_overflow;
			Frame->thread_mismatch = Ring->thread_mismatch;
		}

		bool Decode()
		{
			return FAcBridgeReader::DecodeParticleEvents(*Ring, *Frame, Cursor, Batch);
		}

		bool Baseline(uint32 Sequence)
		{
			Frame->event_sequence = Ring->next_sequence = Sequence;
			return Decode();
		}

		AcParticleEvent& Put(uint32 Sequence, uint32 Operation = AC_PARTICLE_CREATE)
		{
			AcParticleEvent& Event = Ring->events[Sequence % AC_BRIDGE_MAX_PARTICLE_EVENTS];
			Event = AcParticleEvent();
			Event.sequence = Sequence;
			Event.operation = Operation;
			Event.owner_serial = 17;
			Event.instance_serial = 23;
			Event.emitter_id = 31;
			Event.result = 31;
			Event.info_id = 0x320006F2u;
			Event.part_index = 0xFFFFFFFFu;
			Event.flags = AC_PARTICLE_EVENT_HOOK_VALID | AC_PARTICLE_EVENT_CLOCK_VALID;
			Event.timer_time = 12.5;
			Event.physics_time = 12.25;
			Event.hook_rotation.w = 1.0f;
			Event.hook_origin.z = 0.125f;
			Event.pose.flags = AC_PARTICLE_POSE_ROOT_VALID | AC_PARTICLE_POSE_PART_VALID;
			Event.pose.object_id = 0x50000001u;
			Event.pose.setup_id = 0x02000E1Au;
			Event.pose.cell_id = 0xA9B40001u;
			Event.pose.rotation.w = Event.pose.part_rotation.w = 1.0f;
			Event.pose.scale = 1.0f;
			return Event;
		}
	};

	static bool SameCursor(const FAcParticleEventCursor& A, const FAcParticleEventCursor& B)
	{
		return A.Epoch == B.Epoch && A.NextSequence == B.NextSequence &&
			A.Dropped == B.Dropped && A.Faults == B.Faults &&
			A.RegistryOverflow == B.RegistryOverflow && A.ThreadMismatch == B.ThreadMismatch &&
			A.bInitialized == B.bInitialized;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleReaderBaselineAndOrderTest,
	"Mattekar.Particles.Reader.BaselineAndOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleReaderBaselineAndOrderTest::RunTest(const FString&)
{
	AcParticleReaderTestPrivate::FFixture F;
	F.Frame->event_sequence = 20;
	F.Ring->next_sequence = 24;
	F.Put(19).operation = 0; // Historical bytes must not be validated or replayed.
	F.Put(20).emitter_id = 0;
	F.Ring->events[20].result = 0x1234u;
	F.Put(21, AC_PARTICLE_CREATE_BLOCKING);
	F.Put(22, AC_PARTICLE_STOP);
	F.Put(23, AC_PARTICLE_DESTROY);
	TestTrue(TEXT("First coherent read establishes a baseline"), F.Decode());
	TestTrue(TEXT("Baseline is ready and requests census reconciliation"), F.Batch.bReady && F.Batch.bReset);
	TestEqual(TEXT("Baseline emits no historical operations"), F.Batch.Events.Num(), 0);
	TestEqual(TEXT("Baseline does not count history as reader loss"), F.Batch.ReaderDropped, 0u);
	TestEqual(TEXT("Baseline uses paired cutoff, not newer ring position"), F.Cursor.NextSequence, 20u);

	F.Frame->event_sequence = 24;
	TestTrue(TEXT("Next frame admits the ordered operation range"), F.Decode());
	TestFalse(TEXT("Normal progress does not reset ownership"), F.Batch.bReset);
	TestEqual(TEXT("All four operations are retained"), F.Batch.Events.Num(), 4);
	if (F.Batch.Events.Num() == 4)
	{
		for (int32 Index = 0; Index < 4; ++Index)
		{
			TestEqual(TEXT("Operations retain sequence order"), F.Batch.Events[Index].sequence,
				20u + static_cast<uint32>(Index));
		}
		TestEqual(TEXT("Requested zero emitter id is preserved"), F.Batch.Events[0].emitter_id, 0u);
		TestEqual(TEXT("Native allocated result is preserved"), F.Batch.Events[0].result, 0x1234u);
		TestEqual(TEXT("Blocking Create remains distinct"), F.Batch.Events[1].operation,
			static_cast<uint32>(AC_PARTICLE_CREATE_BLOCKING));
		TestEqual(TEXT("Stop remains distinct from Destroy"), F.Batch.Events[2].operation,
			static_cast<uint32>(AC_PARTICLE_STOP));
		TestEqual(TEXT("Destroy is retained"), F.Batch.Events[3].operation,
			static_cast<uint32>(AC_PARTICLE_DESTROY));
		TestEqual(TEXT("Pose and hook data are copied"), F.Batch.Events[0].hook_origin.z, 0.125f);
		TestEqual(TEXT("Timer clock is copied without replacing physics time"), F.Batch.Events[0].timer_time, 12.5);
		TestEqual(TEXT("Physics clock remains distinct"), F.Batch.Events[0].physics_time, 12.25);
	}
	TestEqual(TEXT("Cursor advances to exclusive cutoff"), F.Cursor.NextSequence, 24u);
	TestTrue(TEXT("Repeated coherent frame succeeds"), F.Decode());
	TestEqual(TEXT("Repeated frame cannot duplicate events"), F.Batch.Events.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleReaderCutoffAndStaleTest,
	"Mattekar.Particles.Reader.CutoffAndStale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleReaderCutoffAndStaleTest::RunTest(const FString&)
{
	AcParticleReaderTestPrivate::FFixture F;
	TestTrue(TEXT("Seed cursor"), F.Baseline(10));
	for (uint32 Sequence = 10; Sequence < 14; ++Sequence)
	{
		F.Put(Sequence);
	}
	F.Ring->next_sequence = 14;
	F.Frame->event_sequence = 12;
	TestTrue(TEXT("Older paired cutoff holds future operations"), F.Decode());
	TestEqual(TEXT("Only operations before exclusive cutoff are emitted"), F.Batch.Events.Num(), 2);
	TestEqual(TEXT("Cursor does not skip held future entries"), F.Cursor.NextSequence, 12u);
	F.Frame->event_sequence = 14;
	TestTrue(TEXT("Later frame releases held operations"), F.Decode());
	TestEqual(TEXT("Exactly the two held entries are emitted"), F.Batch.Events.Num(), 2);
	if (F.Batch.Events.Num() == 2)
	{
		TestEqual(TEXT("First held sequence survives"), F.Batch.Events[0].sequence, 12u);
		TestEqual(TEXT("Second held sequence survives"), F.Batch.Events[1].sequence, 13u);
	}
	const FAcParticleEventCursor Before = F.Cursor;
	F.Frame->event_sequence = 13;
	TestFalse(TEXT("Frame behind retained cursor is stale"), F.Decode());
	TestTrue(TEXT("Stale frame leaves every cursor field untouched"),
		AcParticleReaderTestPrivate::SameCursor(F.Cursor, Before));
	TestEqual(TEXT("A stale read does not leak the previous batch"), F.Batch.Events.Num(), 0);
	++F.Ring->faults;
	F.PairCaptureCounters();
	TestFalse(TEXT("A changed loss counter cannot make a stale frame usable"), F.Decode());
	TestTrue(TEXT("Stale frame with new counters cannot rebaseline or rewind ownership"),
		AcParticleReaderTestPrivate::SameCursor(F.Cursor, Before));
	F.Frame->event_sequence = 15;
	TestFalse(TEXT("Ring older than the supplied frame must be retried"), F.Decode());
	TestTrue(TEXT("Older ring leaves every cursor field untouched"),
		AcParticleReaderTestPrivate::SameCursor(F.Cursor, Before));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleReaderResetTest,
	"Mattekar.Particles.Reader.Resets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleReaderResetTest::RunTest(const FString&)
{
	// Each cumulative capture-loss source independently invalidates retained history.
	for (int32 Counter = 0; Counter < 4; ++Counter)
	{
		AcParticleReaderTestPrivate::FFixture F;
		TestTrue(TEXT("Seed counter baseline"), F.Baseline(5));
		F.Put(5);
		F.Frame->event_sequence = F.Ring->next_sequence = 6;
		switch (Counter)
		{
		case 0: ++F.Ring->dropped; break;
		case 1: ++F.Ring->faults; break;
		case 2: ++F.Ring->registry_overflow; break;
		case 3: ++F.Ring->thread_mismatch; break;
		}
		F.PairCaptureCounters();
		TestTrue(TEXT("Capture counter change is a coherent reset"), F.Decode());
		TestTrue(TEXT("Counter reset requires ready census reconciliation"), F.Batch.bReady && F.Batch.bReset);
		TestEqual(TEXT("Counter reset does not replay uncertain operations"), F.Batch.Events.Num(), 0);
		TestEqual(TEXT("Counter reset baselines at frame cutoff"), F.Cursor.NextSequence, 6u);
		TestEqual(TEXT("Dropped counter retained"), F.Cursor.Dropped, F.Ring->dropped);
		TestEqual(TEXT("Fault counter retained"), F.Cursor.Faults, F.Ring->faults);
		TestEqual(TEXT("Overflow counter retained"), F.Cursor.RegistryOverflow, F.Ring->registry_overflow);
		TestEqual(TEXT("Thread mismatch counter retained"), F.Cursor.ThreadMismatch, F.Ring->thread_mismatch);
		F.Put(6);
		F.Frame->event_sequence = F.Ring->next_sequence = 7;
		TestTrue(TEXT("Fresh operations resume after counter baseline"), F.Decode());
		TestFalse(TEXT("Unchanged counters do not repeatedly reset"), F.Batch.bReset);
		TestEqual(TEXT("Only post-baseline operation resumes"), F.Batch.Events.Num(), 1);
	}
	{
		AcParticleReaderTestPrivate::FFixture F;
		TestTrue(TEXT("Seed old epoch"), F.Baseline(100));
		F.Ring->epoch = F.Frame->epoch = 8;
		F.Ring->next_sequence = F.Frame->event_sequence = 1;
		F.Put(0);
		TestTrue(TEXT("New epoch may restart sequence numbering"), F.Decode());
		TestTrue(TEXT("New epoch requires reconciliation"), F.Batch.bReady && F.Batch.bReset);
		TestEqual(TEXT("Old epoch history is never replayed"), F.Batch.Events.Num(), 0);
		TestEqual(TEXT("Cursor takes new epoch"), F.Cursor.Epoch, 8u);
		TestEqual(TEXT("Cursor takes new epoch cutoff"), F.Cursor.NextSequence, 1u);
	}
	for (int32 Unavailable = 0; Unavailable < 4; ++Unavailable)
	{
		AcParticleReaderTestPrivate::FFixture F;
		TestTrue(TEXT("Seed availability baseline"), F.Baseline(5));
		switch (Unavailable)
		{
		case 0: F.Ring->flags = 0; break;
		case 1: F.Frame->flags = 0; break;
		case 2: F.Ring->epoch = 0; break;
		case 3: F.Frame->epoch = 8; break;
		}
		TestTrue(TEXT("Stable unavailable or mismatched channel revokes ownership"), F.Decode());
		TestTrue(TEXT("Unavailable channel is reset and not ready"), F.Batch.bReset && !F.Batch.bReady);
		TestTrue(TEXT("Unavailable channel clears the whole retained cursor"),
			AcParticleReaderTestPrivate::SameCursor(F.Cursor, FAcParticleEventCursor()));
		TestEqual(TEXT("Unavailable channel emits no operations"), F.Batch.Events.Num(), 0);
		F.Ring->epoch = F.Frame->epoch = 7;
		F.Ring->flags = AC_PARTICLE_EVENTS_READY;
		F.Frame->flags = AC_PARTICLE_FRAME_READY;
		TestTrue(TEXT("Restored channel establishes a fresh baseline"), F.Decode());
		TestTrue(TEXT("Restored channel cannot replay unavailable history"), F.Batch.bReset);
		TestEqual(TEXT("Fresh baseline has no events"), F.Batch.Events.Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleReaderPairedCountersTest,
	"Mattekar.Particles.Reader.PairedCounters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleReaderPairedCountersTest::RunTest(const FString&)
{
	AcParticleReaderTestPrivate::FFixture F;
	F.Ring->dropped = 0;
	F.PairCaptureCounters();
	TestTrue(TEXT("Seed paired loss counters"), F.Baseline(10));
	const uint32 BeforeDropped = F.Cursor.Dropped;
	// A lost Destroy may advance the capture-loss counter without publishing an event.
	++F.Ring->dropped;
	TestTrue(TEXT("Older coherent census remains decodable beside newer ring counters"), F.Decode());
	TestFalse(TEXT("Unpaired ring loss is not acknowledged using an older census"), F.Batch.bReset);
	TestEqual(TEXT("Batch reports the census-paired loss count"), F.Batch.Dropped, BeforeDropped);
	TestEqual(TEXT("Cursor does not consume unpaired capture loss"), F.Cursor.Dropped, BeforeDropped);
	F.PairCaptureCounters();
	TestTrue(TEXT("New census acknowledges capture loss even with unchanged event cutoff"), F.Decode());
	TestTrue(TEXT("Paired loss forces fresh ownership reconciliation"), F.Batch.bReady && F.Batch.bReset);
	TestEqual(TEXT("No events are invented for the lost Destroy"), F.Batch.Events.Num(), 0);
	TestEqual(TEXT("Paired cumulative loss reaches cursor"), F.Cursor.Dropped, BeforeDropped + 1u);
	TestEqual(TEXT("Counter-only progress keeps the event cursor"), F.Cursor.NextSequence, 10u);
	const FAcParticleEventCursor BeforeStale = F.Cursor;
	F.Frame->dropped = BeforeDropped;
	TestFalse(TEXT("Older census counter at the same event cutoff is stale"), F.Decode());
	TestTrue(TEXT("Replayed older counter cannot undo acknowledged loss"),
		AcParticleReaderTestPrivate::SameCursor(F.Cursor, BeforeStale));
	F.PairCaptureCounters();
	TestTrue(TEXT("Repeated paired loss state is stable"), F.Decode());
	TestFalse(TEXT("Acknowledged paired loss does not reset every frame"), F.Batch.bReset);
	// Cumulative uint32 counters wrap independently of the event sequence.
	AcParticleReaderTestPrivate::FFixture Wrap;
	Wrap.Ring->dropped = 0xFFFFFFFFu;
	Wrap.PairCaptureCounters();
	TestTrue(TEXT("Seed loss counter just before wrap"), Wrap.Baseline(10));
	Wrap.Ring->dropped = 0;
	Wrap.PairCaptureCounters();
	TestTrue(TEXT("Wrapped loss counter is forward progress"), Wrap.Decode());
	TestTrue(TEXT("Wrapped loss still requests reconciliation"), Wrap.Batch.bReset);
	TestEqual(TEXT("Cursor accepts wrapped counter zero"), Wrap.Cursor.Dropped, 0u);
	const FAcParticleEventCursor BeforeWrappedStale = Wrap.Cursor;
	Wrap.Frame->dropped = 0xFFFFFFFFu;
	TestFalse(TEXT("Pre-wrap counter is stale after wrapped progress"), Wrap.Decode());
	TestTrue(TEXT("Stale pre-wrap counter cannot rewind cursor"),
		AcParticleReaderTestPrivate::SameCursor(Wrap.Cursor, BeforeWrappedStale));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleReaderMalformedTest,
	"Mattekar.Particles.Reader.Malformed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleReaderMalformedTest::RunTest(const FString&)
{
	struct FCase
	{
		const TCHAR* Name;
		void (*Corrupt)(AcParticleEvent&);
	};
	const FCase Cases[] = {
		{TEXT("Overwritten sequence"), [](AcParticleEvent& E) { ++E.sequence; }},
		{TEXT("Unknown operation"), [](AcParticleEvent& E) { E.operation = 99; }},
		{TEXT("Missing owner serial"), [](AcParticleEvent& E) { E.owner_serial = 0; }},
		{TEXT("Missing object identity"), [](AcParticleEvent& E) { E.pose.object_id = 0; }},
		{TEXT("Invalid clock"), [](AcParticleEvent& E) { E.timer_time = std::numeric_limits<double>::quiet_NaN(); }},
		{TEXT("Invalid hook frame"), [](AcParticleEvent& E) { E.hook_origin.z = std::numeric_limits<float>::quiet_NaN(); }},
		{TEXT("Invalid root scale"), [](AcParticleEvent& E) { E.pose.scale = 0.0f; }},
		{TEXT("Invalid part frame"), [](AcParticleEvent& E) { E.pose.part_rotation.w = std::numeric_limits<float>::quiet_NaN(); }},
	};
	for (const FCase& Case : Cases)
	{
		AcParticleReaderTestPrivate::FFixture F;
		TestTrue(TEXT("Seed malformed batch baseline"), F.Baseline(5));
		F.Put(5);
		Case.Corrupt(F.Put(6));
		F.Put(7);
		F.Frame->event_sequence = F.Ring->next_sequence = 8;
		TestTrue(Case.Name, F.Decode());
		TestTrue(TEXT("Malformed batch requests reconciliation"), F.Batch.bReady && F.Batch.bReset);
		TestEqual(TEXT("Bad middle slot discards the already-decoded prefix too"), F.Batch.Events.Num(), 0);
		TestEqual(TEXT("Whole pending range is reported lost"), F.Batch.ReaderDropped, 3u);
		TestEqual(TEXT("Malformed batch baselines past the whole range"), F.Cursor.NextSequence, 8u);
		TestTrue(TEXT("Repeated frame does not retry malformed history"), F.Decode());
		TestFalse(TEXT("Malformed reset is not repeated after baselining"), F.Batch.bReset);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleReaderCapacityTest,
	"Mattekar.Particles.Reader.Capacity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleReaderCapacityTest::RunTest(const FString&)
{
	for (uint32 Count : {AC_BRIDGE_MAX_PARTICLE_EVENTS, AC_BRIDGE_MAX_PARTICLE_EVENTS + 1u})
	{
		AcParticleReaderTestPrivate::FFixture F;
		TestTrue(TEXT("Seed capacity baseline"), F.Baseline(100));
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			F.Put(100 + Index);
		}
		F.Frame->event_sequence = F.Ring->next_sequence = 100 + Count;
		TestTrue(TEXT("Capacity boundary yields a coherent batch"), F.Decode());
		const bool bLapped = Count > AC_BRIDGE_MAX_PARTICLE_EVENTS;
		TestEqual(TEXT("Exact capacity is safe; one beyond resets"), F.Batch.bReset, bLapped);
		TestEqual(TEXT("Capacity result is all-or-nothing"), F.Batch.Events.Num(),
			bLapped ? 0 : static_cast<int32>(Count));
		TestEqual(TEXT("Lap reports pending range, not a silently clamped suffix"),
			F.Batch.ReaderDropped, bLapped ? Count : 0u);
		TestEqual(TEXT("Cursor reaches frame cutoff after delivery or reset"), F.Cursor.NextSequence, 100 + Count);
		if (F.Batch.Events.Num() == static_cast<int32>(AC_BRIDGE_MAX_PARTICLE_EVENTS))
		{
			TestEqual(TEXT("Exact-capacity first slot survives"), F.Batch.Events[0].sequence, 100u);
			TestEqual(TEXT("Exact-capacity last slot survives"), F.Batch.Events.Last().sequence, 611u);
		}
	}
	// A newer ring can overwrite a needed slot even when the old frame asks for only two.
	for (uint32 PublishedCount : {512u, 513u})
	{
		AcParticleReaderTestPrivate::FFixture F;
		TestTrue(TEXT("Seed old-frame capacity baseline"), F.Baseline(100));
		for (uint32 Index = 0; Index < PublishedCount; ++Index)
		{
			F.Put(100 + Index);
		}
		F.Frame->event_sequence = 102;
		F.Ring->next_sequence = 100 + PublishedCount;
		TestTrue(TEXT("Decode old frame against newer ring"), F.Decode());
		const bool bOverwritten = PublishedCount > AC_BRIDGE_MAX_PARTICLE_EVENTS;
		TestEqual(TEXT("Newest ring position determines whether required slots survive"), F.Batch.bReset, bOverwritten);
		TestEqual(TEXT("No partial history survives an overwrite"), F.Batch.Events.Num(), bOverwritten ? 0 : 2);
		TestEqual(TEXT("Only the frame's pending events count as reader loss"), F.Batch.ReaderDropped, bOverwritten ? 2u : 0u);
		TestEqual(TEXT("Reset holds future events by using old frame cutoff"), F.Cursor.NextSequence, 102u);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleReaderWrapTest,
	"Mattekar.Particles.Reader.Wrap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleReaderWrapTest::RunTest(const FString&)
{
	AcParticleReaderTestPrivate::FFixture F;
	constexpr uint32 Start = 0xFFFFFFFEu;
	TestTrue(TEXT("Seed cursor just before uint32 wrap"), F.Baseline(Start));
	for (uint32 Index = 0; Index < 4; ++Index)
	{
		F.Put(Start + Index);
	}
	F.Frame->event_sequence = F.Ring->next_sequence = 2;
	TestTrue(TEXT("Four-event range crosses wrap"), F.Decode());
	TestFalse(TEXT("Wrap is not an epoch reset or lap"), F.Batch.bReset);
	TestEqual(TEXT("Both sides of wrap are delivered"), F.Batch.Events.Num(), 4);
	if (F.Batch.Events.Num() == 4)
	{
		const uint32 Expected[] = {0xFFFFFFFEu, 0xFFFFFFFFu, 0u, 1u};
		for (int32 Index = 0; Index < 4; ++Index)
		{
			TestEqual(TEXT("Sequence zero is a valid operation, not a sentinel"),
				F.Batch.Events[Index].sequence, Expected[Index]);
		}
	}
	TestEqual(TEXT("Wrapped cursor keeps exclusive cutoff"), F.Cursor.NextSequence, 2u);
	TestEqual(TEXT("Wrap causes no reader loss"), F.Batch.ReaderDropped, 0u);
	const FAcParticleEventCursor Before = F.Cursor;
	F.Frame->event_sequence = 0xFFFFFFFFu;
	TestFalse(TEXT("Pre-wrap frame is stale after post-wrap progress"), F.Decode());
	TestTrue(TEXT("Stale wrapped frame does not rewind the cursor"),
		AcParticleReaderTestPrivate::SameCursor(F.Cursor, Before));
	return true;
}

#endif
