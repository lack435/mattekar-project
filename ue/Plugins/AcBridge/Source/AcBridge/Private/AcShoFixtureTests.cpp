#include "AcAuthoredPropComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropPolicy.h"
#include "AcPrimitiveDataSlots.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoFixtureTest,
	"Mattekar.Rendering.ShoSmith.SharedFixtureLightAndRestore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoFixtureTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	TArray<UAcAuthoredPropComponent*> Lamps;
	TArray<UPointLightComponent*> NativeLights;
	for (uint32 Identity : {0x0200033Au, 0x02000338u, 0x02000337u})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
		Actor->AddInstanceComponent(Light);
		Light->SetupAttachment(Source);
		Light->SetRelativeLocation(FVector(3, 5, 7));
		Light->SetIntensity(100.f);
		Light->RegisterComponent();
		NativeLights.Add(Light);
		UAcAuthoredPropComponent::Attach(*Source, Identity);
		UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
		if (!TestNotNull(TEXT("Exact Sho lantern route"), Overlay)) { return false; }
		Overlay->PrepareAssets();
		FlushAsyncLoading();
		if (!TestTrue(TEXT("Saved Sho fixture loads"), Overlay->LoadParts())) { return false; }
		if (!TestEqual(TEXT("One consolidated lantern"), Overlay->Parts.Num(), 1)) { return false; }
		Overlay->UpdateShoLantern();
		TestEqual(TEXT("Native lit state enables glazing"), Overlay->Parts[0]->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::HeatEnabled], 1.f);
		TestFalse(TEXT("Housing does not swallow its source light"), Overlay->Parts[0]->CastShadow);
		TestEqual(TEXT("Fixture has no gameplay collision"), Overlay->Parts[0]->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestTrue(TEXT("Native emitter position is retained"), Light->GetRelativeLocation().Equals(FVector(3, 5, 7)));
		Lamps.Add(Overlay);
	}
	TestTrue(TEXT("Both setups share the first Sho lighting mesh"), Lamps[0]->Parts[0]->GetStaticMesh() == Lamps[1]->Parts[0]->GetStaticMesh());
	TestTrue(TEXT("Glass-cage setup shares the Sho lighting mesh"), Lamps[0]->Parts[0]->GetStaticMesh() == Lamps[2]->Parts[0]->GetStaticMesh());
	AActor* Building = World->SpawnActor<AActor>();
	UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Building);
	Building->SetRootComponent(Shell);
	Shell->SetStaticMesh(Native);
	Shell->ComponentTags.Add(TEXT("ShoSmithBound"));
	Shell->SetWorldTransform(FTransform(FRotator(0, 65, 0), FVector(1500, 800, 400)));
	Shell->RegisterComponent();
	const FTransform Mount(FQuat::Identity, FVector(-912, 907, 96));
	Lamps[1]->Source->SetWorldTransform(Mount * Shell->GetComponentTransform());
	const FTransform NativePose = Lamps[1]->Source->GetComponentTransform();
	Lamps[1]->FitShoLantern();
	const FVector RoomFacing = Shell->GetComponentTransform().TransformVectorNoScale(FVector::YAxisVector);
	TestTrue(TEXT("Lower south glazing faces into a rotated smith"),
		Lamps[1]->Parts[0]->GetComponentTransform().TransformVectorNoScale(FVector::YAxisVector).Equals(RoomFacing, .001));
	TestTrue(TEXT("Lantern sits on the vertical doorway wall below the cove"),
		Lamps[1]->Parts[0]->GetComponentLocation().Equals(Shell->GetComponentTransform().TransformPosition(FVector(-430, 460.6, -65)), .001));
	TestTrue(TEXT("Fitting preserves the native fixture anchor"), Lamps[1]->Source->GetComponentTransform().Equals(NativePose));
	Lamps[1]->UpdateShoLantern();
	const FVector Emitter = Lamps[1]->Parts[0]->GetComponentTransform().TransformPosition(FVector(3, 5, 7));
	TestTrue(TEXT("The retained emitter follows the wall lantern"), NativeLights[1]->GetComponentLocation().Equals(Emitter, .001));
	Lamps[1]->UpdateShoLantern();
	TestTrue(TEXT("Repeated updates do not accumulate an emitter offset"), NativeLights[1]->GetComponentLocation().Equals(Emitter, .001));
	NativeLights[0]->SetVisibility(false);
	for (UAcAuthoredPropComponent* Lamp : Lamps) { Lamp->UpdateShoLantern(); }
	TestEqual(TEXT("Extinguished fixture glazing is dark"), Lamps[0]->Parts[0]->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::HeatEnabled], 0.f);
	TestEqual(TEXT("Its neighbour remains independently lit"), Lamps[1]->Parts[0]->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::HeatEnabled], 1.f);
	NativeLights[1]->SetIntensity(0.f);
	Lamps[1]->UpdateShoLantern();
	TestEqual(TEXT("Native day schedule extinguishes glazing"), Lamps[1]->Parts[0]->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::HeatEnabled], 0.f);
	for (UAcAuthoredPropComponent* Lamp : Lamps)
	{
		Lamp->bApplied = true;
		Lamp->Source->SetVisibility(false);
		Lamp->Parts[0]->SetVisibility(true);
		Lamp->Restore();
		TestTrue(TEXT("Classic restores the native fixture"), Lamp->Source->IsVisible());
		TestFalse(TEXT("Classic hides authored lighting geometry"), Lamp->Parts[0]->IsVisible());
		TestEqual(TEXT("Native fixture collision survives"), Lamp->Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TInlineComponentArray<UPointLightComponent*> Lights(Lamp->GetOwner());
		TestEqual(TEXT("No second lantern light was introduced"), Lights.Num(), 1);
		TestTrue(TEXT("Classic restores the native emitter offset"), Lights[0]->GetRelativeLocation().Equals(FVector(3, 5, 7)));
	}
	AActor* InstancedActor = World->SpawnActor<AActor>();
	UInstancedStaticMeshComponent* Sources = NewObject<UInstancedStaticMeshComponent>(InstancedActor);
	InstancedActor->SetRootComponent(Sources);
	Sources->SetStaticMesh(Native);
	Sources->SetWorldTransform(Shell->GetComponentTransform());
	Sources->RegisterComponent();
	TArray<UPointLightComponent*> InstanceLights;
	for (const FVector& Position : {FVector(-912, 907, 96), FVector(-193, -905, 100)})
	{
		Sources->AddInstance(FTransform(FQuat::Identity, Position));
		UPointLightComponent* Light = NewObject<UPointLightComponent>(InstancedActor);
		InstancedActor->AddInstanceComponent(Light);
		Light->SetupAttachment(Sources);
		Light->SetRelativeLocation(Position + FVector(0, 0, -28.25));
		Light->RegisterComponent();
		InstanceLights.Add(Light);
	}
	UAcAuthoredPropComponent::Attach(*Sources, 0x02000338u);
	UAcAuthoredPropComponent* Instanced = InstancedActor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Instanced Sho route"), Instanced)) { return false; }
	Instanced->PrepareAssets();
	FlushAsyncLoading();
	if (!TestTrue(TEXT("Instanced Sho mesh loads"), Instanced->LoadParts())) { return false; }
	Instanced->FitShoLantern();
	Instanced->UpdateShoLantern();
	UInstancedStaticMeshComponent* Presentations = Cast<UInstancedStaticMeshComponent>(Instanced->Parts[0]);
	if (!TestNotNull(TEXT("Shared instance presentation"), Presentations)) { return false; }
	for (int32 Index = 0; Index < InstanceLights.Num(); ++Index)
	{
		FTransform Presentation = FTransform::Identity;
		Presentations->GetInstanceTransform(Index, Presentation, true);
		TestTrue(TEXT("Each instance keeps its own emitter"), InstanceLights[Index]->GetComponentLocation().Equals(
			Presentation.TransformPosition(FVector(0, 0, -28.25)), .001));
	}
	Shell->ComponentTags.Remove(TEXT("ShoSmithBound"));
	Shell->ComponentTags.Add(TEXT("ShoFletcherBound"));
	AActor* FletcherActor = World->SpawnActor<AActor>();
	UInstancedStaticMeshComponent* FletcherSources = NewObject<UInstancedStaticMeshComponent>(FletcherActor);
	FletcherActor->SetRootComponent(FletcherSources);
	FletcherSources->SetStaticMesh(Native);
	FletcherSources->SetWorldTransform(Shell->GetComponentTransform());
	FletcherSources->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	FletcherSources->RegisterComponent();
	const TArray<FVector> FletcherPositions = {FVector(827.5, 567.5, 197.5), FVector(-830, -580, 197.5),
		FVector(-833.5, 579.5, 498.5), FVector(835.5, -580.5, 498.5), FVector(0, 0, 190)};
	const TArray<FVector> FletcherMounts = {FVector(310.6, 235, 85), FVector(-310.6, -235, 85),
		FVector(-310.6, -330, 455), FVector(310.6, 330, 455), FVector(0, 0, 190)};
	TArray<UPointLightComponent*> FletcherLights;
	for (const FVector& Position : FletcherPositions)
	{
		FletcherSources->AddInstance(FTransform(FQuat::Identity, Position));
		UPointLightComponent* Light = NewObject<UPointLightComponent>(FletcherActor);
		FletcherActor->AddInstanceComponent(Light);
		Light->SetupAttachment(FletcherSources);
		Light->SetRelativeLocation(Position + FVector(0, 0, -28.25));
		Light->RegisterComponent();
		FletcherLights.Add(Light);
	}
	UAcAuthoredPropComponent::Attach(*FletcherSources, 0x02000338u);
	UAcAuthoredPropComponent* Fletcher = FletcherActor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Fletcher retains the shared Sho route"), Fletcher)) { return false; }
	Fletcher->PrepareAssets();
	FlushAsyncLoading();
	if (!TestTrue(TEXT("Fletcher shared lantern loads"), Fletcher->LoadParts())) { return false; }
	Fletcher->FitShoLantern();
	Fletcher->UpdateShoLantern();
	Fletcher->UpdateShoLantern();
	UInstancedStaticMeshComponent* FletcherPresentations = Cast<UInstancedStaticMeshComponent>(Fletcher->Parts[0]);
	if (!TestNotNull(TEXT("Fletcher instance presentation"), FletcherPresentations)) { return false; }
	for (int32 Index = 0; Index < FletcherPositions.Num(); ++Index)
	{
		FTransform Presentation = FTransform::Identity;
		FletcherPresentations->GetInstanceTransform(Index, Presentation, true);
		TestTrue(TEXT("Fletcher wall fitting follows the rotated building and leaves unmatched fixtures alone"),
			Presentation.GetLocation().Equals(Shell->GetComponentTransform().TransformPosition(FletcherMounts[Index]), .001));
		TestTrue(TEXT("Every retained fletcher emitter follows once, without drift"), FletcherLights[Index]->GetComponentLocation().Equals(
			Presentation.TransformPosition(FVector(0, 0, -28.25)), .001));
		FTransform Original = FTransform::Identity;
		FletcherSources->GetInstanceTransform(Index, Original, false);
		TestTrue(TEXT("Fletcher fitting preserves native anchors"), Original.GetLocation().Equals(FletcherPositions[Index]));
	}
	Fletcher->bApplied = true;
	Fletcher->Restore();
	for (int32 Index = 0; Index < FletcherLights.Num(); ++Index)
	{
		TestTrue(TEXT("Classic restores every fletcher emitter"), FletcherLights[Index]->GetRelativeLocation().Equals(
			FletcherPositions[Index] + FVector(0, 0, -28.25), .001));
	}
	TestEqual(TEXT("Fletcher source collision is unchanged"), FletcherSources->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	return !HasAnyErrors();
}
#endif
