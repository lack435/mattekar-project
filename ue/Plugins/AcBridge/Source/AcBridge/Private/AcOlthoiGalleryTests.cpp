#if WITH_DEV_AUTOMATION_TESTS
#include "AcOlthoiGallery.h"
#include "AcOlthoiHiveMotion.h"
#include "AcOlthoiLightOrganComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGalleryTest, "AcBridge.OlthoiHive.GalleryOwnershipAndFlow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGalleryTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : AcOlthoiGallery::AssetPaths())
	{
		if (!TestNotNull(TEXT("Saved gallery dependency"), Path.TryLoad())) { return false; }
	}
	for (const FSoftObjectPath& Path : UAcOlthoiLightOrganComponent::AssetPaths())
	{
		if (!TestNotNull(TEXT("Shared light-organ dependency"), Path.TryLoad())) { return false; }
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
	Shell->SetWorldLocationAndRotation(FVector(12000, -3000, -600), FRotator(0, 37, 0));
	FAcEnvCell Cell;
	TArray<UStaticMeshComponent*> Added;
	if (!TestTrue(TEXT("Gallery attaches in a translated rotated frame"),
		AcOlthoiGallery::Attach(*Shell, Cell, TEXT("CornerC"), Added))) { return false; }
	UAcHoltburgPresentationComponent* Presentation = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	UAcOlthoiLightOrganComponent* Organ = Actor->FindComponentByClass<UAcOlthoiLightOrganComponent>();
	if (!TestNotNull(TEXT("Shared presentation owner"), Presentation) ||
		!TestNotNull(TEXT("Shared organ owner"), Organ) || !TestTrue(TEXT("Saved additions exist"), !Added.IsEmpty())) { return false; }
	Presentation->Present(true);
	UMaterialInstanceDynamic* Tissue = nullptr;
	UStaticMeshComponent* TissueMesh = nullptr;
	for (UStaticMeshComponent* Piece : Added)
	{
		TestEqual(TEXT("Four saved detail levels"), Piece->GetStaticMesh()->GetNumLODs(), 4);
		TestEqual(TEXT("Added dressing never changes native collision"), Piece->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestFalse(TEXT("Native shell retains the distance-field role"), Piece->bAffectDistanceFieldLighting);
		if (Piece->ComponentHasTag(TEXT("MattekarOlthoiGalleryTissue")))
		{
			Tissue = Cast<UMaterialInstanceDynamic>(Piece->GetMaterial(0));
			TissueMesh = Piece;
		}
	}
	if (!TestNotNull(TEXT("Tissue uses a local material clock"), Tissue)) { return false; }
	UMaterialParameterCollection* Weather = LoadObject<UMaterialParameterCollection>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"));
	if (!TestNotNull(TEXT("Shared reduced-motion input"), Weather)) { return false; }
	const float Previous = UKismetMaterialLibrary::GetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion"));
	ON_SCOPE_EXIT { UKismetMaterialLibrary::SetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion"), Previous); };
	UKismetMaterialLibrary::SetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion"), 0.f);
	UAcOlthoiHiveMotion* Motion = NewObject<UAcOlthoiHiveMotion>(Actor);
	FAcOlthoiHiveGroup Group;
	Motion->Initialize(*Shell, *Added[0], Group, Added);
	Motion->RegisterComponent();
	Motion->TickComponent(.25f, LEVELTICK_All, nullptr);
	const float Phase = Tissue->K2_GetScalarParameterValue(TEXT("TissueTime"));
	TestEqual(TEXT("Visible tissue advances"), Phase, .25f);
	UKismetMaterialLibrary::SetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion"), 1.f);
	Motion->TickComponent(.25f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("Reduced motion freezes the same phase"), Tissue->K2_GetScalarParameterValue(TEXT("TissueTime")), Phase);
	TissueMesh->SetMaterial(0, TissueMesh->GetStaticMesh()->GetMaterial(0));
	Motion->TickComponent(.25f, LEVELTICK_All, nullptr);
	Tissue = Cast<UMaterialInstanceDynamic>(TissueMesh->GetMaterial(0));
	if (!TestNotNull(TEXT("A replaced material binding receives the clock"), Tissue)) { return false; }
	TestEqual(TEXT("Rebinding keeps the frozen phase"), Tissue->K2_GetScalarParameterValue(TEXT("TissueTime")), Phase);
	UKismetMaterialLibrary::SetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion"), 0.f);
	Presentation->Present(false);
	Motion->TickComponent(.25f, LEVELTICK_All, nullptr);
	Organ->TickComponent(0.f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("Classic pauses the tissue"), Tissue->K2_GetScalarParameterValue(TEXT("TissueTime")), Phase);
	for (UStaticMeshComponent* Piece : Added)
	{
		TestFalse(TEXT("Classic hides the saved additions"), Piece->IsVisible());
	}
	Presentation->Present(true);
	Motion->TickComponent(.25f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("Remastered resumes without a phase jump"), Tissue->K2_GetScalarParameterValue(TEXT("TissueTime")), Phase + .25f);
	Motion->DestroyComponent();
	Organ->DestroyComponent();
	Presentation->DestroyComponent();
	TestTrue(TEXT("Source mesh survives teardown"), Shell->GetStaticMesh() == Original);
	TestEqual(TEXT("Source collision survives teardown"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	return true;
}
#endif
