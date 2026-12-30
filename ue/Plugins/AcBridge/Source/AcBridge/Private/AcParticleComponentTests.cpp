#include "AcParticles.h"
#include "AcAssetLibrary.h"
#include "AcParticleMaterials.h"
#include "AcRuntimeStaticMesh.h"
#include "AcEffectsDomain.h"
#include "AcStaticParticles.h"
#include "AcParticleTestWorld.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SceneComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleComponentIndependentBirthTest,
	"Mattekar.Particles.Component.IndependentBirthRandomness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleComponentIndependentBirthTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.InitialParticles = 4;
	Spec.TotalParticles = 4;
	Spec.MinOffset = 1.0f;
	Spec.MaxOffset = 2.0f;
	Spec.ScaleRand = 0.25f;
	UAcParticleComponent* First = Fixture.CreateEmitter(Spec);
	UAcParticleComponent* Second = Fixture.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("First registered test emitter"), First) ||
		!TestNotNull(TEXT("Second registered test emitter"), Second))
	{
		return false;
	}
	TestEqual(TEXT("Local component names intentionally match"), First->GetFName(), Second->GetFName());
	TestTrue(TEXT("Emitters belong to different outers"), First->GetOuter() != Second->GetOuter());
	TestEqual(TEXT("First burst has four live slots"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*First), 4);
	TestEqual(TEXT("Second burst has four live slots"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*Second), 4);
	bool bDifferentBirths = false;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FTransform FirstBirth = FTransform::Identity;
		FTransform SecondBirth = FTransform::Identity;
		TestTrue(TEXT("Read first birth"), First->GetParticleTransform(Index, FirstBirth));
		TestTrue(TEXT("Read second birth"), Second->GetParticleTransform(Index, SecondBirth));
		bDifferentBirths |= !FirstBirth.GetLocation().Equals(SecondBirth.GetLocation(), 0.001) ||
			!FirstBirth.GetScale3D().Equals(SecondBirth.GetScale3D(), 0.0001);
	}
	TestTrue(TEXT("Same local name under different owners does not restart the same random stream"),
		bDifferentBirths);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleComponentParentLocalBirthTest,
	"Mattekar.Particles.Component.ParentLocalBirthVectors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleComponentParentLocalBirthTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.bParentLocal = true;
	Spec.ParticleType = static_cast<int32>(EAcParticleType::LocalVelocity);
	Spec.A = FVector(1.0, 0.0, 0.0);
	UAcParticleComponent* Emitter = Fixture.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("Registered parent-local emitter"), Emitter))
	{
		return false;
	}
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.25f);
	FTransform Instance = FTransform::Identity;
	TestTrue(TEXT("Read particle before parent turn"), Emitter->GetParticleTransform(0, Instance));
	TestTrue(TEXT("Initial local velocity travels along birth +X"),
		Instance.GetLocation().Equals(FVector(25.0, 0.0, 0.0), 0.01));
	Emitter->GetOwner()->SetActorLocationAndRotation(FVector(200.0, 100.0, 50.0), FRotator(0.0, 90.0, 0.0));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.25f);
	TestTrue(TEXT("Read particle after parent turn"), Emitter->GetParticleTransform(0, Instance));
	TestTrue(TEXT("Parent translation follows but already-born velocity does not swivel"),
		Instance.GetLocation().Equals(FVector(250.0, 100.0, 50.0), 0.01));
	TestTrue(TEXT("Fixed-facing nonrotating particle does not inherit the parent's later turn"),
		Instance.GetRotation().Equals(FQuat::Identity, 0.0001));
	Emitter->GetOwner()->SetActorLocation(FVector(400.0, 100.0, 50.0));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.25f);
	TestTrue(TEXT("Read continuing particle"), Emitter->GetParticleTransform(0, Instance));
	TestTrue(TEXT("Birth velocity remains frozen on later frames"),
		Instance.GetLocation().Equals(FVector(475.0, 100.0, 50.0), 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleComponentWorldOffsetTest,
	"Mattekar.Particles.Component.WorldOffsetAndTravelGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleComponentWorldOffsetTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.EmitterType = 2;
	Spec.Birthrate = 1.0;
	Spec.TotalParticles = 0;
	const FVector BirthLocation(25.0, -40.0, 10.0);
	UAcParticleComponent* Emitter = Fixture.CreateEmitter(Spec, FTransform(BirthLocation));
	if (!TestNotNull(TEXT("Registered world-frozen PerMeter emitter"), Emitter))
	{
		return false;
	}
	AActor* Owner = Emitter->GetOwner();
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	Owner->AddActorWorldOffset(FVector(60.0, 0.0, 0.0));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	TestEqual(TEXT("Sub-threshold travel does not emit"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*Emitter), 1);
	const FVector RebaseOffset(-100000.0, 200000.0, -30000.0);
	// Actor propagation invokes ApplyWorldOffset once on the root and attached emitter, as
	// a real rebase does, without moving or rebasing the editor's current world.
	Owner->ApplyWorldOffset(RebaseOffset, true);
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	FTransform Instance = FTransform::Identity;
	TestTrue(TEXT("Read rebased world-frozen particle"), Emitter->GetParticleTransform(0, Instance));
	TestTrue(TEXT("Alive particle preserves camera-relative position across rebase"),
		Instance.GetLocation().Equals(BirthLocation + RebaseOffset, 0.02));
	TestEqual(TEXT("Rebase itself is not PerMeter travel"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*Emitter), 1);
	Owner->AddActorWorldOffset(FVector(50.0, 0.0, 0.0));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	TestEqual(TEXT("Pre-rebase travel remains accumulated: 60cm plus 50cm emits once"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*Emitter), 2);
	TestTrue(TEXT("Read first post-rebase birth"), Emitter->GetParticleTransform(1, Instance));
	TestTrue(TEXT("New particle starts at the rebased current parent"),
		Instance.GetLocation().Equals(BirthLocation + RebaseOffset + FVector(110.0, 0.0, 0.0), 0.02));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	TestEqual(TEXT("Stationary post-rebase emitter does not add a spurious burst"),
		AcParticleComponentTestPrivate::CountVisibleParticleSlots(*Emitter), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleComponentScaleAndHookTest,
	"Mattekar.Particles.Component.OwnerScaleAndRawHook",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleComponentScaleAndHookTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.bParentLocal = true;
	Spec.AcOffset = FVector(0.5, 0.25, 0.75);
	Spec.StartScale = 1.25f;
	Spec.FinalScale = 1.25f;
	const FTransform ParentTransform(FRotator(0.0, 90.0, 0.0), FVector(20.0, 30.0, 40.0), FVector(2.0));
	const FTransform PartPlacement(FVector(100.0, 0.0, 0.0));
	UAcParticleComponent* Emitter = Fixture.CreateEmitter(Spec, ParentTransform, PartPlacement);
	if (!TestNotNull(TEXT("Registered scaled-parent emitter"), Emitter))
	{
		return false;
	}
	TestTrue(TEXT("Absolute component scale is refreshed immediately, before any parent update"),
		Emitter->GetComponentScale().Equals(FVector::OneVector, 0.0001));
	FTransform Instance = FTransform::Identity;
	TestTrue(TEXT("Read scaled-parent birth"), Emitter->GetParticleTransform(0, Instance));
	// Part placement: (20,30,40) + yaw90 * (200,0,0). Raw hook: yaw90 *
	// AC-to-UE (50,-25,75), without multiplying by the owner's scale.
	TestTrue(TEXT("Owner scales part placement but not raw hook translation"),
		Instance.GetLocation().Equals(FVector(45.0, 280.0, 115.0), 0.01));
	TestTrue(TEXT("Particle geometry uses only authored particle scale"),
		Instance.GetScale3D().Equals(FVector(1.25), 0.0001));
	TestTrue(TEXT("Fixed Still particle starts at world identity under a rotated parent"),
		Instance.GetRotation().Equals(FQuat::Identity, 0.0001));
	Emitter->GetOwner()->SetActorScale3D(FVector(3.0));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.1f);
	TestTrue(TEXT("Read particle after owner rescale"), Emitter->GetParticleTransform(0, Instance));
	TestTrue(TEXT("Updated part origin follows owner scale without inflating the birth offset"),
		Instance.GetLocation().Equals(FVector(45.0, 380.0, 115.0), 0.01));
	TestTrue(TEXT("Owner rescale does not inflate live particle geometry"),
		Instance.GetScale3D().Equals(FVector(1.25), 0.0001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticlePrimitivePoolTest,
	"Mattekar.Particles.Component.PrimitivePoolAndTeardown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticlePrimitivePoolTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	FAcEmitterSpec Spec = AcParticleComponentTestPrivate::MakeSingleParticleSpec();
	Spec.MaxParticles = 2;
	Spec.TotalParticles = 0;
	Spec.Lifespan = 0.2;
	Spec.Birthrate = 0.1;
	UAcParticleComponent* Emitter = Fixture.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("Emitter"), Emitter)) { return false; }
	const UAcParticlePrimitive* First = Emitter->GetParticlePrimitive(0);
	TestNull(TEXT("Unoccupied slots do not allocate primitives"), Emitter->GetParticlePrimitive(1));
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.25f);
	TestTrue(TEXT("Dead slot reuses its primitive on a new birth"), Emitter->GetParticlePrimitive(0) == First);
	Emitter->Stop();
	AcParticleComponentTestPrivate::AdvanceParticle(*Emitter, 0.3f);
	TestFalse(TEXT("Dead pooled geometry is hidden"), First->IsVisible());
	TWeakObjectPtr<const UAcParticlePrimitive> WeakFirst(First);
	Emitter->DestroyComponent();
	TestFalse(TEXT("Emitter teardown destroys owned presentation primitives"), WeakFirst.IsValid());
	return true;
}

// #10333: a pose is written straight to the component. It has to be the one the engine would work out again from the
// relative values, on a mount that moves and scales, with the bounds around the new place.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticlePoseWriteTest,
	"Mattekar.Particles.Component.PoseWrite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticlePoseWriteTest::RunTest(const FString&)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld Fixture;
	UAcParticleComponent* Emitter = Fixture.CreateEmitter(AcParticleComponentTestPrivate::MakeSingleParticleSpec());
	const UAcParticlePrimitive* Born = Emitter ? Emitter->GetParticlePrimitive(0) : nullptr;
	if (!TestNotNull(TEXT("Particle"), Born)) { return false; }
	UAcParticlePrimitive* Particle = const_cast<UAcParticlePrimitive*>(Born);
	for (int32 Step = 1; Step <= 3; ++Step)
	{
		const FTransform Pose(FRotator(20.0 * Step, -75.0 * Step, 130.0).Quaternion(), FVector(400.0 * Step, -90.0, 35.0),
			FVector(0.5 * Step));
		Particle->Present(Pose, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 0.5f);
		TestTrue(TEXT("The pose is drawn as given"), Particle->GetComponentTransform().Equals(Pose, 0.0001));
		TestTrue(TEXT("The bounds stand at the new place"), Particle->Bounds.Origin.Equals(Pose.GetLocation(), 0.0001));
		const FBoxSphereBounds Bounds = Particle->Bounds;
		Emitter->GetAttachParent()->SetWorldTransform(FTransform(FRotator(0.0, 33.0 * Step, 0.0), FVector(-70.0 * Step), FVector(2.0)));
		Particle->UpdateComponentToWorld();
		TestTrue(TEXT("The engine works out the same pose, whatever its mount does"),
			Particle->GetComponentTransform().Equals(Pose, 0.0001));
		TestTrue(TEXT("and the same bounds"), Particle->Bounds.Origin.Equals(Bounds.Origin, 0.0001) &&
			Particle->Bounds.BoxExtent.Equals(Bounds.BoxExtent, 0.0001));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStaticParticleRetryTest,
	"Mattekar.Particles.Component.StaticAttachmentRetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcStaticParticleRetryTest::RunTest(const FString&)
{
	using namespace AcParticleComponentTestPrivate;
	FScopedParticleWorld TestWorld;
	UAcParticleComponent* Partial = TestWorld.CreateEmitter(MakeSingleParticleSpec());
	if (!TestNotNull(TEXT("partial attachment"), Partial)) { return false; }
	UAcEffectsDomain::FPendingStaticParticles Retry{0x02001681, 0};
	TArray<TWeakObjectPtr<UAcParticleComponent>> Components{Partial};
	TestFalse(TEXT("pending mesh is retryable, not permanent absence"),
		UAcEffectsDomain::FinishStaticParticleAttempt(Retry, Components, true));
	TestFalse(TEXT("partial components removed before retry, preventing duplicates"), Partial->IsRegistered());
	TestTrue(TEXT("retry is scheduled, not a same-tick spin"), Retry.NextAttempt > FPlatformTime::Seconds());

	UAcParticleComponent* Complete = TestWorld.CreateEmitter(MakeSingleParticleSpec());
	if (!TestNotNull(TEXT("complete attachment"), Complete)) { return false; }
	Components = {Complete};
	TestTrue(TEXT("completed attachment finishes retry"),
		UAcEffectsDomain::FinishStaticParticleAttempt(Retry, Components, false));
	TestTrue(TEXT("successful components remain registered"), Complete->IsRegistered());

	TStrongObjectPtr<UAcEffectsDomain> Effects(NewObject<UAcEffectsDomain>());
	AActor* Owner = Complete->GetOwner();
	Retry.NextAttempt = FPlatformTime::Seconds() + 100;
	Effects->PendingStaticParticles.Add(Owner, Retry);
	Effects->TickPendingStaticParticles();
	TestEqual(TEXT("pending job survives until its retry time"), Effects->PendingStaticParticles.Num(), 1);
	Effects->PendingStaticParticles.FindChecked(Owner).NextAttempt = 0;
	// No initialized content in this isolated domain: terminal unavailability finishes
	// the attempt. The real async mesh completion is covered by cold-start live pillars.
	Effects->TickPendingStaticParticles();
	TestTrue(TEXT("terminal attempt dequeues instead of retrying forever"), Effects->PendingStaticParticles.IsEmpty());
	Effects->PendingStaticParticles.Add(Owner, Retry);
	Owner->Destroy();
	Effects->TickPendingStaticParticles();
	TestTrue(TEXT("streamed-out actor pruned even before retry is due"), Effects->PendingStaticParticles.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleVisibilityLifecycleTest,
	"Mattekar.Particles.Component.HiddenLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticleVisibilityLifecycleTest::RunTest(const FString&)
{
	using namespace AcParticleComponentTestPrivate;
	FScopedParticleWorld TestWorld;
	FAcEmitterSpec Spec = MakeSingleParticleSpec();
	Spec.ParticleType = static_cast<int32>(EAcParticleType::GlobalVelocity);
	Spec.A = FVector(1, 0, 0);
	Spec.MaxParticles = Spec.InitialParticles = 1;
	Spec.TotalParticles = 0;
	Spec.Lifespan = 2;
	Spec.FinalTrans = 1;
	UAcParticleComponent* Persistent = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("persistent emitter"), Persistent)) { return false; }
	Persistent->AdvanceParticles(0.25f, true);
	FTransform Before;
	Persistent->GetParticleTransform(0, Before);
	const double Age = Persistent->Clock - Persistent->Particles[0].Birth;
	Persistent->bManagedByProgram = true;
	Persistent->AdvanceManaged(10, false, false);
	TestFalse(TEXT("distance rejection hides already-visible geometry"), Persistent->GetParticlePrimitive(0)->IsVisible());
	TestEqual(TEXT("persistent age is suspended, not expired"), Persistent->Clock - Persistent->Particles[0].Birth, Age);
	TestEqual(TEXT("hidden persistent emitter admits no new particles"), Persistent->TotalEmitted, 1);
	Persistent->AdvanceManaged(0, true, false);
	FTransform After;
	Persistent->GetParticleTransform(0, After);
	TestTrue(TEXT("return restores the same trajectory age"), Before.Equals(After));
	TestTrue(TEXT("return unhides the surviving particle"), Persistent->GetParticlePrimitive(0)->IsVisible());
	Persistent->Stop();
	Persistent->AdvanceParticles(5, false);
	TestEqual(TEXT("stopped persistent tail also suspends while hidden"), Persistent->NumAlive, 1);
	Persistent->AdvanceParticles(2, true);
	TestFalse(TEXT("returned stopped tail expires normally"), Persistent->IsComponentTickEnabled());

	Spec.TotalParticles = 1;
	UAcParticleComponent* Finite = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("finite emitter"), Finite)) { return false; }
	Finite->bDestroyWhenDone = true;
	Finite->Stop();
	TWeakObjectPtr<UAcParticleComponent> FiniteWeak(Finite);
	Finite->AdvanceParticles(3, false);
	TestFalse(TEXT("hidden finite tail ages and tears down without returning to view"), FiniteWeak.IsValid());

	Spec.InitialParticles = 0;
	Spec.MaxParticles = 3;
	Spec.TotalParticles = 2;
	Spec.Birthrate = 0.1;
	UAcParticleComponent* Admission = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("finite hidden admission"), Admission)) { return false; }
	const int32 Seed = Admission->Rand.GetCurrentSeed();
	Admission->AdvanceParticles(0.2f, false);
	Admission->AdvanceParticles(0.2f, false);
	TestEqual(TEXT("finite hidden admissions count toward the limit"), Admission->TotalEmitted, 2);
	TestEqual(TEXT("native admission is distinct from occupancy"), Admission->NumAlive, 0);
	TestTrue(TEXT("finite hidden emitter stops at its authored limit"), Admission->bStopped);
	TestEqual(TEXT("hidden admissions consume no birth randomness"), Admission->Rand.GetCurrentSeed(), Seed);
	Admission->AdvanceParticles(1, true);
	TestNull(TEXT("return cannot replay invisible admissions as geometry"), Admission->GetParticlePrimitive(0));
	TestFalse(TEXT("stopped admission-only presentation stops ticking"), Admission->IsComponentTickEnabled());
	TestEqual(TEXT("cleanup does not rewrite the admission counter"), Admission->NumAdmitted, 2);

	UAcParticleComponent* HiddenEvent = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("hidden event emitter"), HiddenEvent)) { return false; }
	HiddenEvent->bDestroyWhenDone = true;
	TWeakObjectPtr<UAcParticleComponent> HiddenEventWeak(HiddenEvent);
	HiddenEvent->AdvanceParticles(0.2f, false);
	HiddenEvent->AdvanceParticles(0.2f, false);
	HiddenEvent->AdvanceParticles(0.2f, false);
	TestFalse(TEXT("admission-only event releases its component without returning"), HiddenEventWeak.IsValid());

	Spec.TotalParticles = 0;
	UAcParticleComponent* EmptyPersistent = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("empty persistent emitter"), EmptyPersistent)) { return false; }
	EmptyPersistent->Stop();
	EmptyPersistent->AdvanceParticles(0.2f, false);
	TestFalse(TEXT("stopped empty persistent emitter also stops ticking while hidden"), EmptyPersistent->IsComponentTickEnabled());

	Spec.TotalParticles = 0;
	Spec.TotalSeconds = 0.1;
	UAcParticleComponent* Duration = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("duration-limited emitter"), Duration)) { return false; }
	Duration->AdvanceParticles(0.2f, true);
	TestEqual(TEXT("retail checks duration after its single admission"), Duration->TotalEmitted, 1);
	TestTrue(TEXT("duration stops further admission"), Duration->bStopped);

	Spec.TotalSeconds = 0;
	Spec.TotalParticles = 2;
	Spec.EmitterType = 3;
	Spec.Birthrate = 0;
	UAcParticleComponent* AdmissionBits = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("combined admission bits"), AdmissionBits)) { return false; }
	AdmissionBits->AdvanceParticles(0, false);
	TestEqual(TEXT("time admission uses a strict threshold"), AdmissionBits->TotalEmitted, 0);
	AdmissionBits->AdvanceParticles(0.1f, false);
	TestEqual(TEXT("time bit has priority and zero birthrate is valid"), AdmissionBits->TotalEmitted, 1);
	AdmissionBits->Spec.EmitterType = 0;
	AdmissionBits->AdvanceParticles(1, false);
	TestEqual(TEXT("neither bit admits nothing beyond the initial burst"), AdmissionBits->TotalEmitted, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleDegradeComponentTest,
	"Mattekar.Particles.Degrade.ComponentNullLevel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticleDegradeComponentTest::RunTest(const FString&)
{
	using namespace AcParticleComponentTestPrivate;
	FScopedParticleWorld TestWorld;
	FAcEmitterSpec Spec = MakeSingleParticleSpec();
	Spec.GfxId = 0x01000001;
	Spec.Lifespan = 10;
	UAcParticleComponent* Emitter = TestWorld.CreateEmitter(Spec);
	if (!TestNotNull(TEXT("degrade emitter"), Emitter)) { return false; }
	// The engine cube stands in for the card, so the root level reaches far enough that the camera
	// stands clear of the cube's near-camera fade (#8270).
	Emitter->DrawPolicy.DegradeLevels = { { Spec.GfxId, 2, 1, 10, 100 }, { 0, 1, 1000, 1000, 1000 } };
	Emitter->ViewSettings = { true, false, -1, 0, 0, 625 };
	Emitter->bCamValid = true;
	Emitter->CamPos = FVector(500, 0, 0);
	Emitter->AdvanceParticles(0, true);
	if (!TestNotNull(TEXT("root-level primitive"), Emitter->GetParticlePrimitive(0))) { return false; }
	TestTrue(TEXT("root level is visible"), Emitter->GetParticlePrimitive(0)->IsVisible());
	Emitter->CamPos = FVector(1500, 0, 0);
	Emitter->AdvanceParticles(0.25f, true);
	TestFalse(TEXT("authored null level hides the retained slot"), Emitter->GetParticlePrimitive(0)->IsVisible());
	TestEqual(TEXT("null mesh does not alter occupancy"), Emitter->NumAlive, 1);
	TestEqual(TEXT("null mesh selection does not suspend simulation age"), Emitter->Clock - Emitter->Particles[0].Birth, 0.25);
	Emitter->CamPos = FVector(500, 0, 0);
	Emitter->AdvanceParticles(0, true);
	TestTrue(TEXT("return shows the same occupied particle"), Emitter->GetParticlePrimitive(0)->IsVisible());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticlePrivateViewerTest,
	"Mattekar.Particles.Component.PrivateViewer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcParticlePrivateViewerTest::RunTest(const FString&)
{
	// A character preview stage stands a kilometre below the world: its figure's emitters are seen only
	// through the stage's capture, so they must cull against it, not the world's camera (#2911).
	using namespace AcParticleComponentTestPrivate;
	FScopedParticleWorld TestWorld;
	FAcEmitterSpec Spec = MakeSingleParticleSpec();
	Spec.GfxId = 0x01000001;
	UAcParticleComponent* Emitter = TestWorld.CreateEmitter(Spec);
	AActor* ViewerOwner = TestWorld.GetWorld() ? TestWorld.GetWorld()->SpawnActor<AActor>() : nullptr;
	if (!TestNotNull(TEXT("emitter"), Emitter) || !TestNotNull(TEXT("viewer owner"), ViewerOwner))
	{
		return false;
	}
	USceneComponent* Viewer = NewObject<USceneComponent>(ViewerOwner);
	ViewerOwner->SetRootComponent(Viewer);
	Viewer->RegisterComponent();
	FAcParticleDrawPolicy Policy;
	// Drawn out to 100 m (the last real level's far edge), nothing beyond.
	Policy.DegradeLevels = { { Spec.GfxId, 2, 1, 2, 100 }, { 0, 1, 1000, 1000, 1000 } };
	Emitter->SetDrawPolicy(Policy);
	Emitter->SetPrivateViewer(Viewer);

	Viewer->SetWorldLocation(FVector(100000.0, 0.0, 0.0));
	AdvanceParticle(*Emitter, 0.1f);
	if (!TestNotNull(TEXT("the particle has geometry"), Emitter->GetParticlePrimitive(0))) { return false; }
	TestFalse(TEXT("a private viewer a kilometre away culls the emitter"), Emitter->GetParticlePrimitive(0)->IsVisible());
	// 5 m away: past the root level's ideal distance, so only the private view's full detail keeps it drawn.
	Viewer->SetWorldLocation(FVector(500.0, 0.0, 0.0));
	AdvanceParticle(*Emitter, 0.1f);
	TestTrue(TEXT("a near private viewer draws it at full detail"), Emitter->GetParticlePrimitive(0)->IsVisible());
	TestEqual(TEXT("one particle drawn"), CountVisibleParticleSlots(*Emitter), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStaticParticleProgramTest,
	"Mattekar.Particles.Programs.StaticOwnerLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcStaticParticleProgramTest::RunTest(const FString&)
{
	using namespace AcParticleComponentTestPrivate;
	FScopedParticleWorld TestWorld;
	UAcParticleComponent* Seed = TestWorld.CreateEmitter(MakeSingleParticleSpec());
	if (!TestNotNull(TEXT("isolated static owner"), Seed)) { return false; }
	AActor* Owner = Seed->GetOwner();
	const FAcParticleVisual ReadyVisual = Seed->Visual;
	Seed->DestroyComponent();
	TSharedPtr<FAcParticleProgramLibrary> Library = MakeShared<FAcParticleProgramLibrary>();
	FAcEmitterSpec Spec = MakeSingleParticleSpec();
	Spec.GfxId = 0x01000001;
	Spec.TotalParticles = 0;
	Spec.Lifespan = 2;
	Library->EmitterInfos.Add(1, Spec);
	Spec.TotalParticles = 1;
	Spec.Lifespan = 0.1;
	Library->EmitterInfos.Add(2, Spec);
	FAcParticleSetupProgram Setup;
	Setup.DefaultScript = 1;
	Setup.PartCount = 1;
	Setup.bFramesPresent = true;
	Setup.PartFramesUe.Add(FTransform(FQuat::Identity, FVector(10, 20, 30)));
	Library->Setups.Add(1, Setup);
	auto Op = [](EAcParticleOperation Kind, double Time, uint32 Id, uint32 Info = 1)
	{
		FAcParticleOperation Result;
		Result.Kind = Kind;
		Result.StartTime = Time;
		Result.EmitterId = Id;
		Result.EmitterInfo = Info;
		Result.PartIndex = 0;
		Result.Offset = FVector(0, 0, 1);
		return Result;
	};
	Library->Scripts.Add(1, {2.0, {
		Op(EAcParticleOperation::Create, 0.0, 17),
		Op(EAcParticleOperation::CreateBlocking, 0.25, 17),
		Op(EAcParticleOperation::Create, 0.5, 17),
		Op(EAcParticleOperation::Stop, 0.75, 17),
		Op(EAcParticleOperation::Destroy, 1.0, 17),
		Op(EAcParticleOperation::Create, 1.25, 0),
		Op(EAcParticleOperation::Create, 1.25, 0),
		Op(EAcParticleOperation::Create, 1.5, 17),
		Op(EAcParticleOperation::Create, 1.75, 17, 999),
		Op(EAcParticleOperation::Create, 2.0, 18, 2)}});
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Owner);
	Program->RegisterComponent();
	TStrongObjectPtr<UAcEffectsDomain> Effects(NewObject<UAcEffectsDomain>());
	TUniquePtr<AcParticleCellFrame> Cells = MakeUnique<AcParticleCellFrame>();
	Cells->epoch = 1;
	Cells->flags = AC_PARTICLE_CELLS_READY | AC_PARTICLE_CELLS_COMPLETE;
	Cells->count = 1;
	Cells->cells[0] = {0xA9B40001, AC_PARTICLE_CELL_ELIGIBLE};
	Effects->ParticleCells.Consume(*Cells, 1, 1, 1);
	TestTrue(TEXT("Canonical owner starts"), Program->InitializeProgram(Library, 1, nullptr, Effects.Get(), 0xA9B40001));
	UAcParticleComponent* First = Program->Emitters.FindChecked(17).Component;
	TestEqual(TEXT("Initial burst simulates before mesh readiness"), First->NumAlive, 1);
	TestNull(TEXT("Missing mesh does not create a renderer primitive"), First->GetParticlePrimitive(0));
	TestFalse(TEXT("Managed emitter does not also self-tick"), First->IsComponentTickEnabled());
	TestTrue(TEXT("Part frame and raw hook remain separate"), First->GetEmitterOriginUe().Equals(FVector(10, 20, 130)));
	// Two instanced scenery placements share an actor, but never a transform or ID table.
	UAcStaticParticleComponent* OtherPlacement = NewObject<UAcStaticParticleComponent>(Owner);
	OtherPlacement->SetupAttachment(Owner->GetRootComponent());
	OtherPlacement->SetRelativeLocation(FVector(500, -200, 40));
	OtherPlacement->RegisterComponent();
	TestTrue(TEXT("Second scenery placement starts independently"),
		OtherPlacement->InitializeProgram(Library, 1, nullptr, Effects.Get(), 0xA9B40001));
	UAcParticleComponent* OtherEmitter = OtherPlacement->Emitters.FindChecked(17).Component;
	TestTrue(TEXT("Scenery emitter uses placement rather than shared actor origin"),
		OtherEmitter->GetEmitterOriginUe().Equals(FVector(510, -180, 170)));
	TestTrue(TEXT("Matching authored emitter IDs remain independent"), OtherEmitter != First);
	OtherPlacement->DestroyComponent();
	TestFalse(TEXT("Placement teardown removes its emitter"), IsValid(OtherEmitter));
	TestTrue(TEXT("Placement teardown preserves its neighbour"), IsValid(First));
	Program->AdvanceProgram(0.25f);
	TestTrue(TEXT("Blocking create retains the exact instance"), Program->Emitters[17].Component == First);
	Program->AdvanceProgram(0.25f);
	UAcParticleComponent* Replacement = Program->Emitters[17].Component;
	TestFalse(TEXT("Normal replacement destroys, not drains, predecessor"), IsValid(First));
	TestEqual(TEXT("Newborn is not advanced by the previous frame"), Replacement->Clock, 0.0);
	AdvanceParticle(*Replacement, 10.0f);
	TestEqual(TEXT("Accidental regular tick cannot double-advance a managed emitter"), Replacement->Clock, 0.0);
	Program->AdvanceProgram(0.25f);
	TestTrue(TEXT("Stop retains occupied tail"), IsValid(Replacement) && Replacement->bStopped && Replacement->NumAlive == 1);
	TestFalse(TEXT("Stop cannot enable a second tick owner"), Replacement->IsComponentTickEnabled());
	Program->AdvanceProgram(0.25f);
	TestFalse(TEXT("Destroy removes tail immediately"), IsValid(Replacement));
	TestFalse(TEXT("Destroyed ID is released"), Program->Emitters.Contains(17));
	Program->AdvanceProgram(0.25f);
	TestTrue(TEXT("Anonymous creates allocate distinct retail-range IDs"),
		Program->Emitters.Contains(0xFFFF0000) && Program->Emitters.Contains(0xFFFF0001));
	UAcParticleComponent* Pending = Program->Emitters[0xFFFF0000].Component;
	Program->AdvanceProgram(0.25f);
	UAcParticleComponent* FailedReplacement = Program->Emitters[17].Component;
	Program->AdvanceProgram(0.25f);
	TestFalse(TEXT("Invalid replacement still destroys its predecessor"), IsValid(FailedReplacement));
	TestFalse(TEXT("Failed create does not claim an ID"), Program->Emitters.Contains(17));
	TestEqual(TEXT("Pending mesh does not suspend particle age"), Pending->Clock, 0.5);
	Pending->Visual = ReadyVisual; // Simulate asynchronous accepted visual completion.
	Program->AdvanceProgram(0.0f);
	TestEqual(TEXT("Visual readiness does not replay initial burst"), Pending->TotalEmitted, 1);
	TestEqual(TEXT("Visual readiness keeps current particle age"), Pending->Clock - Pending->Particles[0].Birth, 0.5);
	TestNotNull(TEXT("Only still-live slot gains geometry"), Pending->GetParticlePrimitive(0));
	Cells->cells[0].flags = 0;
	Effects->ParticleCells.Consume(*Cells, 1, 1, 1);
	Program->AdvanceProgram(0.0f);
	TestFalse(TEXT("Program forwards native parent cell rejection to its hook child"), Pending->GetParticlePrimitive(0)->IsVisible());
	Cells->cells[0].flags = AC_PARTICLE_CELL_ELIGIBLE;
	Effects->ParticleCells.Consume(*Cells, 1, 1, 1);
	Program->AdvanceProgram(0.0f);
	TestTrue(TEXT("The same parent cell restores its child without replay"), Pending->GetParticlePrimitive(0)->IsVisible());
	TestEqual(TEXT("Cell visibility does not recreate the emitter"), Pending->TotalEmitted, 1);
	Program->AdvanceProgram(0.25f);
	UAcParticleComponent* Short = Program->Emitters[18].Component;
	Program->AdvanceProgram(0.2f);
	TestFalse(TEXT("Finite unseen effect expires rather than replaying on mesh arrival"), IsValid(Short));
	TestFalse(TEXT("Natural expiry frees its owner table entry"), Program->Emitters.Contains(18));
	TWeakObjectPtr<UAcParticleComponent> Retained(Pending);
	Program->DestroyComponent();
	TestFalse(TEXT("Program teardown destroys remaining anonymous emitters"), Retained.IsValid());
	TestTrue(TEXT("Program teardown cancels all future source work"), Program->Queue.IsIdle());

	Spec.TotalParticles = 0;
	Spec.Lifespan = 2.0;
	Spec.StartTrans = 0.25f;
	Spec.FinalTrans = 0.75f;
	Library->EmitterInfos.Add(3, Spec);
	Spec.GfxId = 0;
	Library->EmitterInfos.Add(4, Spec);
	Setup.DefaultScript = 2;
	Library->Setups.Add(2, Setup);
	Library->Scripts.Add(2, {0.0, {Op(EAcParticleOperation::Create, 0.0, 20, 3),
		Op(EAcParticleOperation::Create, 0.0, 21, 4)}});
	UAcStaticParticleComponent* Placed = NewObject<UAcStaticParticleComponent>(Owner);
	Placed->RegisterComponent();
	Placed->SetPlacedState(0xA9B40001, true, false, false);
	TestTrue(TEXT("Placed owner starts the same interpreter"),
		Placed->InitializeProgram(Library, 2, nullptr, Effects.Get(), 0xA9B40001, false, false, true));
	TestEqual(TEXT("A slot source without a hardware GfxObj cannot create"), Placed->Emitters.Num(), 1);
	Placed->AdvanceProgram(0.25f);
	TArray<FAcParticleCard> Cards;
	const auto SaveCard = [&Cards](const FAcParticleCard& Card) { Cards.Add(Card); };
	Placed->VisitPlacedCards(FVector::ZeroVector, SaveCard);
	if (TestEqual(TEXT("Original View receives a slot while UE primitives are disabled"), Cards.Num(), 1))
	{
		TestEqual(TEXT("The slot carries interpolated opacity"), Cards[0].Opacity, 0.6875f);
		TestTrue(TEXT("The slot carries the resolved static part plus raw hook"),
			Cards[0].EmitterOrigin.Equals(FVector(10, 20, 130)));
	}
	Cards.Reset();
	Placed->SetPlacedState(0xA9B40002, true, false, false);
	Placed->VisitPlacedCards(FVector::ZeroVector, SaveCard);
	TestEqual(TEXT("Moving to an unadmitted cell hides the occupied slot"), Cards.Num(), 0);
	Placed->SetPlacedState(0xA9B40001, true, true, false);
	Placed->VisitPlacedCards(FVector::ZeroVector, SaveCard);
	TestEqual(TEXT("The same emitter returns across cells and view changes"), Cards.Num(), 1);
	TestEqual(TEXT("View and cell transitions do not recreate the emitter"), Placed->Creates, uint64(1));
	// Past its view distance the emitter draws nothing, but a reader that asks for any distance (the
	// world portal's hue) still sees its live particle, so the portal does not vanish far off (#8329).
	const FVector FarCamera(1.0e6, 0.0, 0.0);
	Cards.Reset();
	Placed->VisitPlacedCards(FarCamera, SaveCard);
	TestEqual(TEXT("A far camera sees no drawable card"), Cards.Num(), 0);
	Placed->VisitPlacedCards(FarCamera, SaveCard, true);
	TestEqual(TEXT("Any distance still reads the live particle"), Cards.Num(), 1);
	// A persistent swirl first seen from past its view distance never emits; its particle mesh still names the hue.
	UAcParticleComponent* Swirl = Placed->Emitters.FindChecked(20).Component;
	for (int32 Index = 0; Index < Swirl->Particles.Num(); ++Index) { Swirl->Particles[Index].bAlive = false; }
	Swirl->NumAlive = 0;
	Cards.Reset();
	Placed->VisitPlacedCards(FarCamera, SaveCard, true);
	if (TestEqual(TEXT("An emitting swirl with no particle yet gives its mesh"), Cards.Num(), 1))
	{
		TestEqual(TEXT("The card names the emitter's particle mesh"), Cards[0].GfxId, 0x01000001u);
		TestTrue(TEXT("Any live card outweighs it"), Cards[0].Opacity > 0.0f && Cards[0].Opacity < 0.01f);
	}
	Cards.Reset();
	Placed->VisitPlacedCards(FarCamera, SaveCard);
	TestEqual(TEXT("Drawing never sees the mesh stand-in"), Cards.Num(), 0);
	Swirl->bStopped = true;
	Placed->VisitPlacedCards(FarCamera, SaveCard, true);
	TestEqual(TEXT("A stopped, empty swirl names no hue"), Cards.Num(), 0);
	Placed->DestroyComponent();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
