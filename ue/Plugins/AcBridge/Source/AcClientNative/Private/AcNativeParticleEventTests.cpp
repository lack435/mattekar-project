#include "AcNativeParticleEvents.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeParticleEventStreamTest,
	"Mattekar.NativeCore.Gameplay.ParticleEventStream", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeParticleEventStreamTest::RunTest(const FString&)
{
	FAcNativeParticleEvents Stream;
	FAcNativeParticleEvent Event;
	Event.WorldEntrySequence = 1;
	Event.ObjectId = 17;
	Event.Instance = 3;
	Event.ScriptId = 0x33000001;
	Stream.Append(Event);
	Event.ScriptId = 0;
	Event.Hook.Type = AcCore::EAnimationHookType::StopParticle;
	Stream.Append(Event);
	uint64 Cursor = 0;
	uint32 Dropped = 0;
	TArray<FAcNativeParticleEvent> Read;
	Stream.Read(1, 1, Cursor, Read, Dropped);
	TestEqual(TEXT("paired cutoff holds later hooks"), Read.Num(), 1);
	TestEqual(TEXT("resolved script is retained"), Read[0].ScriptId, 0x33000001u);
	Stream.Read(1, 2, Cursor, Read, Dropped);
	TestEqual(TEXT("next frame receives the held hook once"), Read.Num(), 1);
	TestEqual(TEXT("instance is retained"), Read[0].Instance, uint16{3});
	TestEqual(TEXT("hook remains ordered behind script"), Read[0].Hook.Type, AcCore::EAnimationHookType::StopParticle);
	Stream.Read(1, 2, Cursor, Read, Dropped);
	TestTrue(TEXT("repeated read never replays"), Read.IsEmpty());
	for (int32 Index = 0; Index < 600; ++Index)
	{
		Stream.Append(Event);
	}
	Stream.Read(1, Stream.GetSequence(), Cursor, Read, Dropped);
	TestEqual(TEXT("bounded retained tail"), Read.Num(), 512);
	TestEqual(TEXT("overflow loss reported"), Dropped, 88u);
	Cursor = 0;
	Stream.Read(2, Stream.GetSequence(), Cursor, Read, Dropped);
	TestTrue(TEXT("new world entry never replays old hooks"), Read.IsEmpty());
	Stream.Reset();
	TestEqual(TEXT("teardown empties the stream"), Stream.GetSequence(), uint64{0});
	return true;
}

#endif
