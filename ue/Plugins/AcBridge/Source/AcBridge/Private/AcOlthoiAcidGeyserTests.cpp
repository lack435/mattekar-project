#include "AcOlthoiAcidGeyserMotion.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcParticles.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/AutomationTest.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiAcidGeyserSequenceTest, "Mattekar.Rendering.OlthoiAcidGeyser.LinkedImpact",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiAcidGeyserSequenceTest::RunTest(const FString& Parameters)
{
	using FMotion = UAcOlthoiAcidGeyserMotion;
	const FVector Down(0, 0, -1);
	// First bead releases at 1.8 s and reaches the authored plane at 2.284676355 s.
	const double Contact = 2.284676355086706;
	const FMotion::FSample Before = FMotion::Evaluate(Contact - .001, Down, 1.f);
	const FMotion::FSample After = FMotion::Evaluate(Contact + .18, Down, 1.f);
	TestEqual(TEXT("Falling bead remains until contact"), Before.Drops[0].Opacity, 1.f);
	TestEqual(TEXT("No early surface impulse"), Before.Impacts[0].A, 0.f);
	TestEqual(TEXT("Falling bead retires on contact"), After.Drops[0].Opacity, 0.f);
	TestEqual(TEXT("Landing starts surface response"), After.Impacts[0].A, 1.f);
	TestTrue(TEXT("Surface age comes from the same flight"), FMath::IsNearlyEqual(After.Impacts[0].B, .18f, .0001f));
	int32 VisibleSplash = 0;
	for (int32 Index = 1; Index <= 8; ++Index)
	{
		TestEqual(TEXT("No early upward droplets"), Before.Drops[Index].Opacity, 0.f);
		VisibleSplash += After.Drops[Index].Opacity > 0.f ? 1 : 0;
		TestTrue(TEXT("Impact hops rise above the pool"), After.Drops[Index].Pose.GetTranslation().Z >= -75.);
	}
	TestTrue(TEXT("Impact produces a visible splash"), VisibleSplash > 0);
	const FMotion::FSample Quiet = FMotion::Evaluate(4., Down, 1.f);
	TestEqual(TEXT("First impact has a calm gap"), Quiet.Impacts[0].A, 0.f);
	for (int32 Index = 0; Index <= 8; ++Index) { TestEqual(TEXT("Calm gap contains no first-stream particles"), Quiet.Drops[Index].Opacity, 0.f); }
	const FMotion::FSample Off = FMotion::Evaluate(Contact + .18, Down, 0.f);
	for (const FMotion::FBlob& Blob : Off.Drops) { TestEqual(TEXT("Emission gate hides all drops"), Blob.Opacity, 0.f); }
	for (const FMotion::FBlob& Blob : Off.Necks) { TestEqual(TEXT("Emission gate hides all necks"), Blob.Opacity, 0.f); }
	for (int32 Step = 0; Step < 800; ++Step)
	{
		const FMotion::FSample Sample = FMotion::Evaluate(Step * .025, Down, 1.f);
		for (const FMotion::FBlob& Blob : Sample.Drops)
		{
			TestTrue(TEXT("Drops stay finite and bounded through release and quiet gaps"),
				Blob.Pose.IsValid() && Blob.Pose.GetTranslation().Size() < 200. && Blob.Pose.GetScale3D().GetMin() > 0.);
		}
	}
	return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FAcOlthoiAcidGeyserTest, "Mattekar.Rendering.OlthoiAcidGeyser.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The geyser's own setup and the crossings' green wall ooze, the same retail model, draw the same remaster
// (#4270).
void FAcOlthoiAcidGeyserTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutBeautifiedNames.Add(TEXT("AcidGeyser")); OutTestCommands.Add(TEXT("02000AB4"));
	OutBeautifiedNames.Add(TEXT("CrossingOoze")); OutTestCommands.Add(TEXT("0200028F"));
}

bool FAcOlthoiAcidGeyserTest::RunTest(const FString& Parameters)
{
	const uint32 SetupId = FParse::HexNumber(*Parameters);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* NativeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(NativeMesh);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Source, SetupId);
	UAcAuthoredPropComponent::Attach(*Source, SetupId);
	TestEqual(TEXT("One owner per fixture"), TInlineComponentArray<UAcAuthoredPropComponent*>(Actor).Num(), 1);
	UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Geyser owner"), Overlay)) { return false; }
	Overlay->PrepareAssets(); FlushAsyncLoading();
	Overlay->Present(.1f, true, true);
	if (!TestEqual(TEXT("Complete static bundle"), Overlay->Parts.Num(), 6)) { return false; }
	UAcOlthoiAcidGeyserMotion* Motion = Overlay->GeyserMotion;
	if (!TestNotNull(TEXT("Saved liquid motion"), Motion)) { return false; }
	for (UStaticMeshComponent* Part : Overlay->Parts)
	{
		TestEqual(TEXT("Four authored tiers"), Part->GetStaticMesh()->GetNumLODs(), 4);
		TestEqual(TEXT("New parts have no gameplay collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	}
	TestEqual(TEXT("Reused bead mesh instances"), Motion->Drops->GetInstanceCount(), 36);
	TestEqual(TEXT("Reused neck mesh instances"), Motion->Necks->GetInstanceCount(), 24);
	TestFalse(TEXT("No native activation means no drips"), Motion->Drops->IsVisible());
	UAcParticleComponent* Emitter = NewObject<UAcParticleComponent>(Actor);
	Actor->AddInstanceComponent(Emitter); Emitter->SetupAttachment(Source); Emitter->RegisterComponent();
	Overlay->Present(.1f, true, true);
	TestTrue(TEXT("Native activation enables the authored liquid"), Motion->Drops->IsVisible());
	TestEqual(TEXT("Steam replacement is scoped to this owner"), Motion->Emitters.Num(), 1);
	UAcParticleComponent* LateEmitter = NewObject<UAcParticleComponent>(Actor);
	Actor->AddInstanceComponent(LateEmitter); LateEmitter->SetupAttachment(Source); LateEmitter->RegisterComponent();
	Overlay->Present(.1f, true, true);
	TestEqual(TEXT("Late native programs are also replaced"), Motion->Emitters.Num(), 2);
	UMaterialParameterCollection* Weather = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"));
	if (!TestNotNull(TEXT("Reduced motion collection"), Weather)) { return false; }
	UKismetMaterialLibrary::SetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion"), 1.f);
	const double Before = Motion->MotionSeconds;
	Overlay->Present(1.f, true, true);
	TestEqual(TEXT("Reduced motion freezes every linked part"), Motion->MotionSeconds, Before);
	Overlay->Present(.1f, true, false);
	TestTrue(TEXT("Effects Classic keeps the accepted shell"), Overlay->Parts[0]->IsVisible());
	TestFalse(TEXT("Effects Classic hides new drips"), Motion->Drops->IsVisible());
	TestTrue(TEXT("Effects Classic releases native steam"), Motion->Emitters.IsEmpty());
	Overlay->Present(.1f, false, true);
	TestTrue(TEXT("World Art Classic restores native body"), Source->IsVisible());
	for (UStaticMeshComponent* Part : Overlay->Parts) { TestFalse(TEXT("Classic hides the complete kit"), Part->IsVisible()); }
	TestEqual(TEXT("Native collision is retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	TestTrue(TEXT("Native mesh is retained"), Source->GetStaticMesh() == NativeMesh);
	UAcOlthoiAcidGeyserMotion* Incomplete = NewObject<UAcOlthoiAcidGeyserMotion>(Actor);
	TestFalse(TEXT("A pool without the saved landing inputs cannot claim steam"), Incomplete->Initialize(*Source, *Source));
	UInstancedStaticMeshComponent* Drops = Motion->Drops;
	Overlay->Present(.1f, true, true);
	Overlay->DestroyComponent();
	TestFalse(TEXT("Teardown unregisters liquid instances"), Drops->IsRegistered());
	TestTrue(TEXT("Teardown restores source visibility"), Source->IsVisible());
	TestTrue(TEXT("Teardown releases native steam"), Motion->Emitters.IsEmpty());
	return true;
}
#endif
