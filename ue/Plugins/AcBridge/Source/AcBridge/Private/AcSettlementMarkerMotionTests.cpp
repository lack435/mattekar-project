#include "AcSettlementMarkerMotionComponent.h"

#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettlementMarkerMotionTest,
	"Mattekar.WorldStream.SettlementMarkerMotion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettlementMarkerMotionTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UAcSettlementMarkerMotionComponent> Motion(
		NewObject<UAcSettlementMarkerMotionComponent>());
	Motion->MotionFrames.Add(FTransform(FQuat::Identity, FVector(0.0, 0.0, 24.0)));
	Motion->MotionFrames.Add(FTransform(FQuat(FVector::UpVector, 2.0 * PI / 3.0), FVector(0.0, 0.0, 95.0)));
	AcObject Object{};
	Object.setup_id = 0x02000BA5;
	Object.playback_anim_id = 0x030008D0;
	Object.playback_flags = AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC;
	Object.playback_frame = 0.5f;
	FTransform Sample = FTransform::Identity;
	TestTrue(TEXT("source fractional cursor samples"), Motion->SampleMotion(Object, Sample));
	TestTrue(TEXT("float interpolates source keys"),
		Sample.GetLocation().Equals(FVector(0.0, 0.0, 59.5), 0.001));
	TestTrue(TEXT("spin uses the same cursor"),
		Sample.TransformVector(FVector::ForwardVector).Equals(FVector(0.5, FMath::Sqrt(0.75), 0.0), 0.001));
	Object.playback_frame = 1.75f;
	TestTrue(TEXT("last source interval holds"), Motion->SampleMotion(Object, Sample));
	TestTrue(TEXT("terminal pose is held"), Sample.Equals(Motion->MotionFrames.Last()));
	Object.playback_frame = 0.5f;
	Object.playback_flags = 0;
	TestFalse(TEXT("unavailable source never advances"), Motion->SampleMotion(Object, Sample));
	Object.playback_flags = AC_PLAYBACK_VALID;
	Object.playback_anim_id = 0x03000001;
	TestFalse(TEXT("another clip cannot drive the figure"), Motion->SampleMotion(Object, Sample));
	Object.playback_anim_id = 0x030008D0;
	Object.setup_id = 0x02000001;
	TestFalse(TEXT("another setup cannot drive the figure"), Motion->SampleMotion(Object, Sample));
	Object.setup_id = 0x02000BA5;
	Object.playback_frame = -1.0f;
	TestFalse(TEXT("negative cursor is rejected"), Motion->SampleMotion(Object, Sample));
	Object.playback_frame = 2.0f;
	TestFalse(TEXT("cursor outside source keys is rejected"), Motion->SampleMotion(Object, Sample));
	Object.object_id = 100;
	Object.cell_id = 0x01010001;
	Object.origin = {1.f, 2.f, 3.f};
	Object.playback_frame = .5f;
	FAcCoherentPresentationFrameV1 Frame;
	Frame.SourceEpoch = {1, 1, 1};
	Frame.bCoherent = Frame.bInWorld = true;
	Frame.Objects.Add({Object, 1});
	Frame.ObjectIndexById.Add(100, 0);
	const FVector Location(19300, -19400, 300);
	const FIntVector Origin = FIntVector::ZeroValue;
	TestNotNull(TEXT("initial native placement binds"), Motion->ResolveSource(Frame, Location, Origin));
	Frame.SourceEpoch = {2, 2, 2};
	Frame.bCoherent = false;
	TestNull(TEXT("teleport gap holds without adopting incoherent state"), Motion->ResolveSource(Frame, Location, Origin));
	Frame.bCoherent = true;
	TestNotNull(TEXT("coherent teleport/reconnect epoch rebinds"), Motion->ResolveSource(Frame, Location, Origin));
	TestTrue(TEXT("new source epoch is adopted"), Motion->SourceEpoch == Frame.SourceEpoch);
	Frame.Objects[0].ObjectEpoch = 2;
	TestNotNull(TEXT("same-source object lifetime rebinds"), Motion->ResolveSource(Frame, Location, Origin));
	TestEqual(TEXT("new object epoch is adopted"), Motion->ObjectEpoch, uint64(2));
	Frame.Objects.Reset();
	Frame.ObjectIndexById.Reset();
	TestNull(TEXT("missing object holds"), Motion->ResolveSource(Frame, Location, Origin));
	Object.object_id = 101;
	Frame.Objects.Add({Object, 3});
	Frame.ObjectIndexById.Add(101, 0);
	TestNotNull(TEXT("reappearing marker at the native placement rebinds"), Motion->ResolveSource(Frame, Location, Origin));
	TestEqual(TEXT("replacement object id is adopted"), Motion->ObjectId, uint32(101));
	TestTrue(TEXT("rebound figure resumes native cursor sampling"), Motion->SampleMotion(Frame.Objects[0].Object, Sample));
	return true;
}
#endif
