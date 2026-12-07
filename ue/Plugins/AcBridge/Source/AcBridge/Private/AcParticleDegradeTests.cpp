#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Util/AcParticleDegradeMath.h"
#include "AcEffectsDomain.h"
#include "AcFrameContext.h"
#include "ac_bridge_protocol.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGeyserDistanceFadeTest,
	"Mattekar.Particles.Degrade.GeyserDistanceFade", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcGeyserDistanceFadeTest::RunTest(const FString&)
{
	TestEqual(TEXT("former cutoff stays fully visible"), AcUtil::GeyserDistanceOpacity(30, 120), 1.0f);
	TestEqual(TEXT("fade starts at 60 m"), AcUtil::GeyserDistanceOpacity(60, 120), 1.0f);
	TestEqual(TEXT("mid fade"), AcUtil::GeyserDistanceOpacity(90, 120), 0.5f);
	TestEqual(TEXT("zero before emitter suspension"), AcUtil::GeyserDistanceOpacity(120, 120), 0.0f);
	TestEqual(TEXT("beyond range"), AcUtil::GeyserDistanceOpacity(150, 120), 0.0f);
	TestEqual(TEXT("lower diagnostic cap still fades"), AcUtil::GeyserDistanceOpacity(22.5f, 30), 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleDegradeSelectionTest,
	"Mattekar.Particles.Degrade.Selection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticleDegradeSelectionTest::RunTest(const FString&)
{
	FAcParticleDrawPolicy Policy;
	Policy.DegradeLevels = { { 0x010005f3, 1, 4, 6, 8 }, { 0x010005ee, 5, 12, 15, 30 }, { 0, 1, 100, 100, 100 } };
	FAcParticleViewSettings Settings{ true, false, -1, 50, 0, 625 };
	auto Select = [&](float Distance, float Scale = 1.0f) { return AcUtil::ParticleDegradeLevel(Policy, Distance, Scale, Settings); };
	TestEqual(TEXT("distance offset subtracts, not merely a near seam"), Select(55), 0);
	TestEqual(TEXT("exact ideal threshold advances"), Select(56), 1);
	TestEqual(TEXT("selected alternate carries axial mode"), Policy.DegradeLevels[Select(56)].FacingMode, 5u);
	TestEqual(TEXT("null terminal is selected, not replaced by root"), Policy.DegradeLevels[Select(65)].GfxId, 0u);
	Settings.Bias = 1;
	TestEqual(TEXT("positive bias reaches max"), Select(57), 0);
	TestEqual(TEXT("max equality advances"), Select(58), 1);
	Settings.Bias = -1;
	TestEqual(TEXT("negative bias reaches min"), Select(53), 0);
	TestEqual(TEXT("min equality advances"), Select(54), 1);
	Settings.Bias = 0;
	TestEqual(TEXT("divide by scale before subtracting offset"), Select(110, 2), 0);
	TestEqual(TEXT("negative scale uses absolute divided distance"), Select(110, -2), 0);
	TestEqual(TEXT("zero scale selects final row"), Select(0, 0), 2);
	Settings.FixedLevel = 99;
	TestEqual(TEXT("fixed row clamps"), Select(0), 2);
	Settings.bForceHighest = true;
	TestEqual(TEXT("force-highest precedes fixed row"), Select(10000), 0);
	TestEqual(TEXT("emitter cap uses penultimate max, independent of bias/offset"), AcUtil::ParticleMaxDegradeDistance(Policy), 30.0f);
	Policy.DegradeLevels.SetNum(1);
	TestEqual(TEXT("one-row cap uses its max"), AcUtil::ParticleMaxDegradeDistance(Policy), 8.0f);
	Policy.DegradeLevels.Reset();
	TestEqual(TEXT("no table has no authored row"), Select(10000), INDEX_NONE);
	TestEqual(TEXT("no table default emitter cap"), AcUtil::ParticleMaxDegradeDistance(Policy), 100.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleDegradeViewerTest,
	"Mattekar.Particles.Degrade.ViewerCenter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticleDegradeViewerTest::RunTest(const FString&)
{
	FAcParticleViewSettings Settings{ true, false, -1, 50, 1, 625 };
	const FTransform Unfaced(FQuat::Identity, FVector(100, 200, 300), FVector(2, 3, 4));
	const FVector Child(500, 0, 0), Sort(1, 2, 3);
	const FVector Expected = Unfaced.TransformPosition(FVector(100, -200, 300));
	TestTrue(TEXT("near uses scaled unfaced root sort center"),
		AcUtil::ParticleViewerCenter(Unfaced, Sort, Child, Child + FVector(2499, 0, 0), Settings).Equals(Expected));
	TestTrue(TEXT("horizontal threshold equality selects shared child center"),
		AcUtil::ParticleViewerCenter(Unfaced, Sort, Child, Child + FVector(2500, 0, 900), Settings).Equals(Child));
	TestTrue(TEXT("vertical separation alone never selects shared-far"),
		AcUtil::ParticleViewerCenter(Unfaced, Sort, Child, Child + FVector(0, 0, 9000), Settings).Equals(Expected));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleDegradeFrameConsumerTest,
	"Mattekar.Particles.Degrade.FrameConsumer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticleDegradeFrameConsumerTest::RunTest(const FString&)
{
	TStrongObjectPtr<UAcEffectsDomain> Effects(NewObject<UAcEffectsDomain>());
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	Frame->particles.render_policy = { AC_PARTICLE_RENDER_POLICY_VALID, -1, 50, 1, 625 };
	FAcFrameContextV2 Context;
	Context.Frame = Frame.Get();
	Context.bInWorld = true;
	// Exercise the actual frame-consumer entry point, not the provider prefix (which
	// receives no Frame). The uninitialized domain returns after policy intake.
	Effects->TickDomain(Context, 0);
	const FAcParticleViewSettings& Settings = Effects->GetParticleViewSettings();
	TestTrue(TEXT("Effects consumes the native view policy"), Settings.bValid);
	FAcParticleDrawPolicy Policy;
	Policy.DegradeLevels = { { 0x01001043, 1, 10, 20, 30 }, { 0x01001042, 2, 64, 64, 64 } };
	TestEqual(TEXT("real scale/distance selects alternate through consumed settings"),
		AcUtil::ParticleDegradeLevel(Policy, 35, 0.4f, Settings), 1);
	Frame->particles.render_policy.flags = 0;
	Effects->TickDomain(Context, 0);
	TestFalse(TEXT("invalid policy clears the last sample"), Settings.bValid);
	Frame->particles.render_policy.flags = AC_PARTICLE_RENDER_POLICY_VALID;
	Context.bInWorld = false;
	Effects->TickDomain(Context, 0);
	TestFalse(TEXT("pre-world cannot retain an in-world policy"), Settings.bValid);
	return true;
}

#endif
