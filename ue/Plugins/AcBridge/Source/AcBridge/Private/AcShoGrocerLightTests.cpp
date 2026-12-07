#include "AcAuthoredPropComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcShoGrocer.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoGrocerLightTest,
	"Mattekar.Rendering.ShoGrocer.RetainedLightsAndHousingRestore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoGrocerLightTest::RunTest(const FString& Parameters)
{
	for (const FSoftObjectPath& Path : AcShoGrocer::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	AActor* Building = World->SpawnActor<AActor>();
	UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Building);
	Building->SetRootComponent(Shell);
	Shell->SetStaticMesh(Native);
	Shell->SetWorldTransform(FTransform(FRotator(0, 65, 0), FVector(1500, 800, 400), FVector(1.25)));
	Shell->RegisterComponent();
	const TArray<FVector> Positions = {FVector(-387.5, -385, 747.5), FVector(162.5, 160, 747.5),
		FVector(-477.5, -472.5, 390), FVector(755, -472.5, 290), FVector(0, 0, 400),
		FVector(-387.5, -385, 747.5)};
	TArray<UAcAuthoredPropComponent*> Lamps;
	TArray<UPointLightComponent*> Lights;
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetWorldTransform(FTransform(FQuat::Identity, Positions[Index]) * Shell->GetComponentTransform());
		Source->RegisterComponent();
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
		Actor->AddInstanceComponent(Light);
		Light->SetupAttachment(Source);
		Light->SetRelativeLocation(FVector(0, 0, -28.25));
		Light->SetIntensity(100.f);
		Light->RegisterComponent();
		UAcAuthoredPropComponent::Attach(*Source, Index == 5 ? 0x02000337u : 0x02000338u);
		UAcAuthoredPropComponent* Lamp = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
		if (!TestNotNull(TEXT("Sho fixture overlay"), Lamp)) { return false; }
		Lamp->PrepareAssets();
		FlushAsyncLoading();
		if (!TestTrue(TEXT("Saved Sho lantern loads"), Lamp->LoadParts())) { return false; }
		Lamp->FitShoLantern();
		TestFalse(TEXT("Unready shell leaves native housing presentation alone"), Lamp->bHideShoLanternHousing);
		Lamp->SupportRetrySeconds = 0.f;
		Lamps.Add(Lamp);
		Lights.Add(Light);
	}
	// The real successful bundle bind refreshes lamps even after their retry has expired.
	AcShoGrocer::AttachExterior(*Shell, AcShoGrocer::ExteriorId);
	TestTrue(TEXT("Complete saved bundle binds"), Shell->ComponentHasTag(TEXT("ShoGrocerBound")));
	for (int32 Index = 0; Index < Lamps.Num(); ++Index)
	{
		UAcAuthoredPropComponent* Lamp = Lamps[Index];
		const FTransform NativePose = Lamp->Source->GetComponentTransform();
		const FTransform LightPose = Lights[Index]->GetComponentTransform();
		TestEqual(TEXT("Only the two upper grocer housings are masked"), Lamp->bHideShoLanternHousing, Index < 2);
		Lamp->FitShoLantern();
		Lamp->UpdateShoLantern();
		Lamp->UpdateShoLantern();
		TestTrue(TEXT("Rotated/scaled copy retains native anchor"), NativePose.GetLocation().Equals(
			Shell->GetComponentTransform().TransformPosition(Positions[Index]), .001));
		TestTrue(TEXT("No fixture refit or emitter drift"), Lamp->Parts[0]->GetComponentTransform().Equals(NativePose) &&
			Lights[Index]->GetComponentTransform().Equals(LightPose));
		TestEqual(TEXT("One original emitter per owner"), TInlineComponentArray<UPointLightComponent*>(Lamp->GetOwner()).Num(), 1);
		TestEqual(TEXT("Original intensity retained"), Lights[Index]->Intensity, 100.f);
		TestTrue(TEXT("Original emitter visibility retained"), Lights[Index]->IsVisible() && !Lights[Index]->bHiddenInGame);
		TestEqual(TEXT("Replacement cannot affect gameplay collision"), Lamp->Parts[0]->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		Lamp->Source->SetVisibility(false);
		Lamp->bApplied = true;
		Lamp->Restore();
		TestTrue(TEXT("Classic restores the native housing"), Lamp->Source->IsVisible());
		TestFalse(TEXT("Classic hides the replacement"), Lamp->Parts[0]->IsVisible());
		TestEqual(TEXT("Native query body retained"), Lamp->Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestTrue(TEXT("Classic leaves emitter pose intact"), Lights[Index]->GetComponentTransform().Equals(LightPose));
		Lamp->FitShoLantern();
		TestEqual(TEXT("Reapplication retains upper-only selection"), Lamp->bHideShoLanternHousing, Index < 2);
	}
	AActor* BatchActor = World->SpawnActor<AActor>();
	UInstancedStaticMeshComponent* Batch = NewObject<UInstancedStaticMeshComponent>(BatchActor);
	BatchActor->SetRootComponent(Batch);
	Batch->SetStaticMesh(Native);
	Batch->SetWorldTransform(Shell->GetComponentTransform());
	Batch->RegisterComponent();
	Batch->AddInstance(FTransform(FQuat::Identity, Positions[0]));
	Batch->AddInstance(FTransform(FQuat::Identity, Positions[2]));
	UAcAuthoredPropComponent::Attach(*Batch, 0x02000338u);
	UAcAuthoredPropComponent* BatchLamp = BatchActor->FindComponentByClass<UAcAuthoredPropComponent>();
	BatchLamp->FitShoLantern();
	TestFalse(TEXT("Mixed batch cannot hide unrelated lower fixtures"), BatchLamp->bHideShoLanternHousing);
	Shell->ComponentTags.Remove(TEXT("ShoGrocerBound"));
	UAcAuthoredPropComponent::RefreshShoLanternMounts(*World);
	TestFalse(TEXT("Absent bundle clears the housing mask"), Lamps[0]->bHideShoLanternHousing);
	return !HasAnyErrors();
}
#endif
