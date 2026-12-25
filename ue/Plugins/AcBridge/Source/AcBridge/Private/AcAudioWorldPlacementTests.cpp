#include "AcAudioWorldPlacement.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioPublishedEmitterTest,
	"Mattekar.Audio.WorldPlacement.ActorPending",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioPublishedEmitterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcCoherentPresentationFrameV1 Frame;
	Frame.bCoherent = true;
	Frame.bInWorld = true;
	Frame.bObjectTableComplete = true;
	FAcAnimatedObjectPresentationFrameV1& Published = Frame.Objects.AddDefaulted_GetRef();
	Published.Object.object_id = 42u;
	Published.Object.cell_id = 0x12340100u;
	Published.Object.origin = { 3.0f, 4.0f, 5.0f };
	Frame.ObjectIndexById.Add(42u, 0);
	const FIntVector WorldOrigin(345000, -998000, 100);

	// Reproduce the streaming race: the object exists in the publication but the
	// mirror has spent its spawn budget, so no actor can supply a location yet.
	const FAcWorldSoundPlacement Pending = ResolveAcWorldSoundPlacement(
		42u, 0u, nullptr, Frame, WorldOrigin);
	TestEqual(TEXT("actor pending uses the published emitter"), Pending.Kind, EAcWorldSoundPlacement::Published);
	TestEqual(TEXT("landblock, handedness, units and rebase match the mirror"),
		Pending.Location, FVector(900.0, -800.0, 400.0));

	const FVector RenderedPose(10.0, 20.0, 30.0);
	const FAcWorldSoundPlacement Mirrored = ResolveAcWorldSoundPlacement(
		42u, 0u, &RenderedPose, Frame, WorldOrigin);
	TestEqual(TEXT("resident mirror remains preferred"), Mirrored.Kind, EAcWorldSoundPlacement::Mirrored);
	TestEqual(TEXT("interpolated or attachment-overridden pose is retained"), Mirrored.Location, RenderedPose);
	TestEqual(TEXT("explicit center wins over either positional source"),
		ResolveAcWorldSoundPlacement(42u, AC_SOUND_FROM_CENTER, &RenderedPose, Frame, WorldOrigin).Kind,
		EAcWorldSoundPlacement::Center);
	TestEqual(TEXT("no emitter id keeps client pan and gain"),
		ResolveAcWorldSoundPlacement(0u, 0u, nullptr, Frame, WorldOrigin).Kind,
		EAcWorldSoundPlacement::ClientResolved);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioUnavailableEmitterTest,
	"Mattekar.Audio.WorldPlacement.UnavailablePosition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioUnavailableEmitterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcCoherentPresentationFrameV1 Frame;
	Frame.bCoherent = true;
	Frame.bInWorld = true;
	Frame.bObjectTableComplete = true;
	FAcAnimatedObjectPresentationFrameV1& Published = Frame.Objects.AddDefaulted_GetRef();
	Published.Object.object_id = 42u;
	Published.Object.cell_id = 0x12340001u;
	Frame.ObjectIndexById.Add(42u, 0);
	auto Placement = [&Frame](uint32 ObjectId = 42u)
	{
		return ResolveAcWorldSoundPlacement(ObjectId, 0u, nullptr, Frame, FIntVector::ZeroValue).Kind;
	};
	TestEqual(TEXT("absent emitter is still a loss"), Placement(43u), EAcWorldSoundPlacement::Missing);
	Published.Object.cell_id = 0u;
	TestEqual(TEXT("contained object is not a world position"), Placement(), EAcWorldSoundPlacement::Missing);
	Published.Object.cell_id = 0x12340001u;
	Frame.bCoherent = false;
	TestEqual(TEXT("incoherent publication cannot supply a stale pose"), Placement(), EAcWorldSoundPlacement::Missing);
	Frame.bCoherent = true;
	Frame.bObjectTableComplete = false;
	TestEqual(TEXT("partial object table cannot supply a pose"), Placement(), EAcWorldSoundPlacement::Missing);
	Frame.bObjectTableComplete = true;
	Frame.bInWorld = false;
	TestEqual(TEXT("out-of-world publication cannot supply a pose"), Placement(), EAcWorldSoundPlacement::Missing);
	Frame.bInWorld = true;
	TestEqual(TEXT("new coherent publication becomes usable immediately"), Placement(), EAcWorldSoundPlacement::Published);

	// #9457: the native worker can publish a new object's sound after this frame's copy was taken.
	Frame.bNativeSource = true;
	Frame.SourceFrameIndex = 10u;
	TestTrue(TEXT("a sound first held by the next frame waits for it"), IsAcSoundNewerThanFrame(11u, Frame));
	TestFalse(TEXT("a sound this frame holds does not wait"), IsAcSoundNewerThanFrame(10u, Frame));
	TestFalse(TEXT("nor does an older one"), IsAcSoundNewerThanFrame(9u, Frame));
	Frame.bNativeSource = false;
	TestFalse(TEXT("the retail bridge's sounds never wait"), IsAcSoundNewerThanFrame(11u, Frame));

	Frame.Objects.Reset();
	Frame.ObjectIndexById.Reset();
	TestEqual(TEXT("object removal does not reuse an earlier position"), Placement(), EAcWorldSoundPlacement::Missing);
	return true;
}

#endif
