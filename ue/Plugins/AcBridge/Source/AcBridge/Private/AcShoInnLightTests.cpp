#include "AcAuthoredPropComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoInnLightTest,
	"Mattekar.Rendering.ShoInn.RetainedWallLightsAndRestore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoInnLightTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	AActor* Building = World->SpawnActor<AActor>();
	UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Building);
	Building->SetRootComponent(Shell);
	Shell->SetStaticMesh(Native);
	Shell->SetWorldTransform(FTransform(FRotator(0, 65, 0), FVector(1500, 800, 400), FVector(1.25)));
	Shell->RegisterComponent();
	AActor* Actor = World->SpawnActor<AActor>();
	UInstancedStaticMeshComponent* Sources = NewObject<UInstancedStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Sources);
	Sources->SetStaticMesh(Native);
	Sources->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Sources->SetWorldTransform(Shell->GetComponentTransform());
	Sources->RegisterComponent();
	const TArray<FVector> Positions = {FVector(-831, -681, 292), FVector(-640, 635, 495),
		FVector(630, -679, 492), FVector(-284, -331, 987), FVector(287, 289, 990), FVector(0, 0, 400)};
	const TArray<FVector> Mounts = {FVector(-833.8, -300, 280), FVector(-480, 833.8, 280),
		FVector(833.8, -420, 280), FVector(-633.8, -300, 735), FVector(633.8, 250, 735), FVector(0, 0, 400)};
	const TArray<double> Yaws = {-90, 180, 90, -90, 90, 0};
	TArray<UPointLightComponent*> Lights;
	for (const FVector& Position : Positions)
	{
		Sources->AddInstance(FTransform(FQuat::Identity, Position));
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
		Actor->AddInstanceComponent(Light);
		Light->SetupAttachment(Sources);
		Light->SetRelativeLocation(Position + FVector(0, 0, -28.25));
		Light->SetIntensity(100.f);
		Light->RegisterComponent();
		Lights.Add(Light);
	}
	UAcAuthoredPropComponent::Attach(*Sources, 0x02000338u);
	UAcAuthoredPropComponent* Lamps = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Shared Sho lantern route"), Lamps)) { return false; }
	Lamps->PrepareAssets();
	FlushAsyncLoading();
	if (!TestTrue(TEXT("Saved Sho lantern loads"), Lamps->LoadParts())) { return false; }
	Lamps->FitShoLantern();
	UInstancedStaticMeshComponent* Parts = Cast<UInstancedStaticMeshComponent>(Lamps->Parts[0]);
	if (!TestNotNull(TEXT("Instanced inn lamps"), Parts)) { return false; }
	FTransform EarlyPose = FTransform::Identity;
	Parts->GetInstanceTransform(0, EarlyPose, true);
	TestTrue(TEXT("Lamps retain their source pose before the building is ready"), EarlyPose.GetLocation().Equals(
		Shell->GetComponentTransform().TransformPosition(Positions[0]), .001));
	Lamps->SupportRetrySeconds = 0.f;
	Shell->ComponentTags.Add(TEXT("ShoInnBound"));
	UAcAuthoredPropComponent::RefreshShoLanternMounts(*World);
	Lamps->UpdateShoLantern();
	Lamps->UpdateShoLantern();
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		FTransform Presentation = FTransform::Identity;
		Parts->GetInstanceTransform(Index, Presentation, true);
		TestTrue(TEXT("Rotated/scaled inn fitting preserves unmatched lamps"),
			Presentation.GetLocation().Equals(Shell->GetComponentTransform().TransformPosition(Mounts[Index]), .001));
		const FVector Facing = FRotator(0, Yaws[Index], 0).RotateVector(FVector::YAxisVector);
		TestTrue(TEXT("Glazing faces into the room"), Presentation.TransformVectorNoScale(FVector::YAxisVector).Equals(
			Shell->GetComponentTransform().TransformVectorNoScale(Facing), .001));
		TestTrue(TEXT("Each original emitter follows without drift"), Lights[Index]->GetComponentLocation().Equals(
			Presentation.TransformPosition(FVector(0, 0, -28.25)), .001));
		FTransform SourcePose = FTransform::Identity;
		Sources->GetInstanceTransform(Index, SourcePose, false);
		TestTrue(TEXT("Native fixture anchors are unchanged"), SourcePose.GetLocation().Equals(Positions[Index]));
		TestEqual(TEXT("Native light intensity is unchanged"), Lights[Index]->Intensity, 100.f);
	}
	TInlineComponentArray<UPointLightComponent*> RetainedLights(Actor);
	TestEqual(TEXT("No duplicate retained emitters"), RetainedLights.Num(), Positions.Num());
	TestEqual(TEXT("Authored fixtures have no collision"), Parts->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	Lamps->bApplied = true;
	Lamps->Restore();
	TestFalse(TEXT("Classic hides authored fixtures"), Parts->IsVisible());
	TestTrue(TEXT("Classic keeps native fixture visibility"), Sources->IsVisible());
	TestEqual(TEXT("Native collision survives"), Sources->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		TestTrue(TEXT("Classic restores every emitter"), Lights[Index]->GetRelativeLocation().Equals(
			Positions[Index] + FVector(0, 0, -28.25), .001));
	}
	return !HasAnyErrors();
}
#endif
