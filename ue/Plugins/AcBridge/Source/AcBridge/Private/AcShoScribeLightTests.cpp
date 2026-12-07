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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoScribeLightTest,
	"Mattekar.Rendering.ShoScribe.RetainedWallLightsAndRestore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoScribeLightTest::RunTest(const FString& Parameters)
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
	const TArray<FVector> Positions = {FVector(-932.5, -625, 405), FVector(-932, 626.5, 405),
		FVector(-933.5, -628.5, 634), FVector(-366, 626.5, 634), FVector(931.5, -628.5, 634),
		FVector(366, 626.5, 634), FVector(0, 0, 405)};
	const TArray<FVector> Mounts = {FVector(-360.6, -150, 370), FVector(-755, 633.8, 370),
		FVector(-366.2, -335, 630), FVector(-755, 633.8, 630), FVector(933.8, -305, 630),
		FVector(650, 633.8, 630), FVector(0, 0, 405)};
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
	UInstancedStaticMeshComponent* Parts = Cast<UInstancedStaticMeshComponent>(Lamps->Parts[0]);
	if (!TestNotNull(TEXT("Instanced scribe lamps"), Parts)) { return false; }
	Lamps->FitShoLantern();
	FTransform EarlyPose = FTransform::Identity;
	Parts->GetInstanceTransform(0, EarlyPose, true);
	TestTrue(TEXT("A not-yet-ready shell leaves fixtures at their native anchors"), EarlyPose.GetLocation().Equals(
		Shell->GetComponentTransform().TransformPosition(Positions[0]), .001));
	Shell->ComponentTags.Add(TEXT("ShoScribeBound"));
	UAcAuthoredPropComponent::RefreshShoLanternMounts(*World);
	Lamps->UpdateShoLantern();
	Lamps->UpdateShoLantern();
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		FTransform Presentation = FTransform::Identity;
		Parts->GetInstanceTransform(Index, Presentation, true);
		TestTrue(TEXT("Rotated/scaled scribe fitting moves matching fixtures only"), Presentation.GetLocation().Equals(
			Shell->GetComponentTransform().TransformPosition(Mounts[Index]), .001));
		TestTrue(TEXT("Each original emitter follows without drift"), Lights[Index]->GetComponentLocation().Equals(
			Presentation.TransformPosition(FVector(0, 0, -28.25)), .001));
		TestEqual(TEXT("Native light intensity is unchanged"), Lights[Index]->Intensity, 100.f);
	}
	TInlineComponentArray<UPointLightComponent*> RetainedLights(Actor);
	TestEqual(TEXT("Retained fixtures gain no duplicate lights"), RetainedLights.Num(), Positions.Num());
	Lamps->bApplied = true;
	Lamps->Restore();
	TestFalse(TEXT("Classic hides authored fixtures"), Parts->IsVisible());
	TestTrue(TEXT("Classic retains native fixtures"), Sources->IsVisible());
	TestEqual(TEXT("Native collision survives"), Sources->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		TestTrue(TEXT("Classic restores each emitter"), Lights[Index]->GetRelativeLocation().Equals(
			Positions[Index] + FVector(0, 0, -28.25), .001));
	}
	return !HasAnyErrors();
}
#endif
