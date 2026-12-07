#if WITH_DEV_AUTOMATION_TESTS
#include "AcOlthoiLightOrganComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcSetupLightService.h"
#include "AcWorldStreamerTypes.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiLightOrganTest, "AcBridge.OlthoiTunnel.LightOrganOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiLightOrganTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : UAcOlthoiLightOrganComponent::AssetPaths())
	{
		if (!TestNotNull(TEXT("Saved-only organ dependency"), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Shell);
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Shell->SetStaticMesh(Original);
	Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Shell->RegisterComponent();
	Shell->SetWorldLocationAndRotation(FVector(12000, -3000, -600), FRotator(0, 180, 0));
	FAcEnvCell Cell;
	Cell.AcPos = FVector(50, 70, -6);
	FAcScenePlacement& Marker = Cell.Statics.AddDefaulted_GetRef();
	Marker.ModelId = 0x02000817;
	Marker.AcPos = Cell.AcPos + FVector(.8, 2., 1.2);
	AActor* NativeActor = World->SpawnActor<AActor>();
	USceneComponent* NativeRoot = NewObject<USceneComponent>(NativeActor);
	NativeActor->SetRootComponent(NativeRoot); NativeRoot->RegisterComponent();
	UPointLightComponent* Native = NewObject<UPointLightComponent>(NativeActor);
	Native->SetupAttachment(NativeRoot); Native->RegisterComponent();
	NativeActor->SetActorLocation(Shell->GetComponentLocation() + FVector(80, -200, 120));
	Native->SetIntensityUnits(ELightUnits::Unitless);
	Native->SetLightColor(FLinearColor(FColor(201, 100, 201)));
	UAcSetupLightService* Service = NewObject<UAcSetupLightService>(NativeActor);
	UAcSetupLightService::FSpawnedLight Entry;
	Entry.Light = Native; Entry.BaseIntensity = 1; Entry.BaseRangeM = 5.2f; Entry.bLocal = true;
	Entry.SetupId = 0x02000817; Entry.NativeColor = Native->GetLightColor(); Entry.NativeLocation = Native->GetRelativeLocation();
	Service->SpawnedLights.Add(Entry); Service->UpdateSpawnedLights();
	const float OriginalIntensity = Native->Intensity;
	const float OriginalRadius = Native->AttenuationRadius;
	const float OriginalSourceRadius = Native->SourceRadius;
	const FLinearColor OriginalColour = Native->GetLightColor();
	const FVector OriginalEmitter = Native->GetComponentLocation();
	if (!TestTrue(TEXT("Saved organ kit attaches"), UAcOlthoiLightOrganComponent::Attach(*Shell, Cell, TEXT("bend")))) { return false; }
	UAcOlthoiLightOrganComponent* Organ = Actor->FindComponentByClass<UAcOlthoiLightOrganComponent>();
	UAcHoltburgPresentationComponent* Presentation = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Organ lifecycle owner"), Organ) || !TestNotNull(TEXT("Shared presentation owner"), Presentation)) { return false; }
	Presentation->Present(true); Organ->TickComponent(0.f, LEVELTICK_All, nullptr); Service->UpdateSpawnedLights();
	TestEqual(TEXT("Two organs retain four saved meshes"), Organ->Meshes.Num(), 4);
	TestEqual(TEXT("One native marker is reused instead of duplicated"), Organ->Lights.Num(), 1);
	for (const UStaticMeshComponent* Mesh : Organ->Meshes)
	{
		TestTrue(TEXT("Authored mesh is shown"), Mesh->IsVisible());
		TestEqual(TEXT("Four authored detail levels"), Mesh->GetStaticMesh()->GetNumLODs(), 4);
		TestEqual(TEXT("Native collision stays authoritative"), Mesh->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestFalse(TEXT("Dressing does not duplicate tunnel distance fields"), Mesh->bAffectDistanceFieldLighting);
	}
	TestTrue(TEXT("Native emitter moves to its physical organ"), !Native->GetComponentLocation().Equals(OriginalEmitter));
	TestEqual(TEXT("Native reach is retained"), Native->AttenuationRadius, OriginalRadius);
	TestEqual(TEXT("Small organ emitter radius"), Native->SourceRadius, 12.f);
	const auto Luminance = [](const FLinearColor& Colour) { return .2126f * Colour.R + .7152f * Colour.G + .0722f * Colour.B; };
	TestTrue(TEXT("Native luminance is retained"), FMath::IsNearlyEqual(Native->Intensity * Luminance(FLinearColor(.39f, .14f, .62f)),
		OriginalIntensity * Luminance(OriginalColour), .01f));
	Presentation->Present(false); Organ->TickComponent(0.f, LEVELTICK_All, nullptr); Service->UpdateSpawnedLights();
	TestFalse(TEXT("Classic extinguishes added light"), Organ->Lights[0]->IsVisible());
	TestEqual(TEXT("Classic restores native intensity"), Native->Intensity, OriginalIntensity);
	TestTrue(TEXT("Classic restores native tint"), Native->GetLightColor().Equals(OriginalColour));
	TestTrue(TEXT("Classic restores native emitter"), Native->GetComponentLocation().Equals(OriginalEmitter));
	TestEqual(TEXT("Classic restores native source radius"), Native->SourceRadius, OriginalSourceRadius);
	Presentation->Present(true); Organ->TickComponent(0.f, LEVELTICK_All, nullptr); Service->UpdateSpawnedLights();
	TestTrue(TEXT("Remastered relights added organ"), Organ->Lights[0]->IsVisible());
	Organ->DestroyComponent(); Service->UpdateSpawnedLights();
	TestTrue(TEXT("Teardown restores native emitter"), Native->GetComponentLocation().Equals(OriginalEmitter));
	TestEqual(TEXT("Teardown removes all added lights"), TInlineComponentArray<UPointLightComponent*>(Actor).Num(), 0);
	TestTrue(TEXT("Source mesh is retained"), Shell->GetStaticMesh() == Original);
	TestEqual(TEXT("Source collision is retained"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	return true;
}
#endif
