#if WITH_DEV_AUTOMATION_TESTS
#include "AcOlthoiCeiling.h"
#include "AcOlthoiHiveMotion.h"
#include "AcOlthoiHiveStyle.h"
#include "AcHoltburgPresentationComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiCeilingTest, "AcBridge.OlthoiHive.CeilingOwnershipAndLightBalance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiCeilingTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : UAcOlthoiCeiling::AssetPaths())
	{
		if (!TestNotNull(TEXT("Saved ceiling dependency"), Path.TryLoad()))
		{
			return false;
		}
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
	UPointLightComponent* Native = NewObject<UPointLightComponent>(Actor);
	Native->SetupAttachment(Shell);
	Native->SetIntensity(321.f);
	Native->RegisterComponent();
	TArray<UStaticMeshComponent*> Added;
	if (!TestTrue(TEXT("Ceiling attaches in a translated rotated frame"),
		UAcOlthoiCeiling::Attach(*Shell, TEXT("MouthARoof"), Added)))
	{
		return false;
	}
	TestEqual(TEXT("A mouth roof owns one spine, hood and gill membrane"), Added.Num(), 3);
	UAcHoltburgPresentationComponent* Presentation = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	UAcOlthoiCeiling* Motion = Actor->FindComponentByClass<UAcOlthoiCeiling>();
	USpotLightComponent* Main = Actor->FindComponentByClass<USpotLightComponent>();
	if (!TestNotNull(TEXT("Shared presentation owner"), Presentation) ||
		!TestNotNull(TEXT("Gill motion owner"), Motion) || !TestNotNull(TEXT("Directional light"), Main))
	{
		return false;
	}
	Presentation->Present(true);
	Motion->TickComponent(.25f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("Accepted primary intensity"), Main->Intensity, 315.9f);
	TestEqual(TEXT("Accepted primary reach"), Main->AttenuationRadius, 1150.f);
	TestTrue(TEXT("Primary light keeps shadows"), Main->CastShadows != 0);
	TestTrue(TEXT("Primary points down after source rotation"),
		Main->GetForwardVector().Equals(FVector(0, 0, -1), .001));
	UPointLightComponent* Attachment = nullptr;
	TArray<UPointLightComponent*> Lights;
	Actor->GetComponents(Lights);
	for (UPointLightComponent* Light : Lights)
	{
		if (Light->ComponentHasTag(TEXT("MattekarOlthoiGillAttachmentLight")))
		{
			Attachment = Light;
		}
	}
	if (!TestNotNull(TEXT("Short-range attachment fill"), Attachment))
	{
		return false;
	}
	TestTrue(TEXT("Accepted attachment power"), FMath::IsNearlyEqual(Attachment->Intensity, 252.72f, .001f));
	TestEqual(TEXT("Attachment stays local"), Attachment->AttenuationRadius, 260.f);
	TestFalse(TEXT("Attachment approximates distributed emission"), Attachment->CastShadows != 0);
	TestEqual(TEXT("Attachment adds no indirect wash"), Attachment->IndirectLightingIntensity, 0.f);
	UStaticMeshComponent* Gill = nullptr;
	for (UStaticMeshComponent* Piece : Added)
	{
		TestEqual(TEXT("Four useful saved levels"), Piece->GetStaticMesh()->GetNumLODs(), 4);
		TestEqual(TEXT("Dressing preserves native collision"), Piece->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestFalse(TEXT("Dressing does not duplicate native distance fields"), Piece->bAffectDistanceFieldLighting);
		if (Piece->ComponentHasTag(TEXT("MattekarOlthoiGill")))
		{
			Gill = Piece;
		}
	}
	if (!TestNotNull(TEXT("Saved gill membrane"), Gill))
	{
		return false;
	}
	UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Gill->GetMaterial(0));
	if (!TestNotNull(TEXT("Local gill clock"), Material))
	{
		return false;
	}
	const float Phase = Material->K2_GetScalarParameterValue(TEXT("OrganTime"));
	UMaterialParameterCollection* Weather = LoadObject<UMaterialParameterCollection>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"));
	if (!TestNotNull(TEXT("Shared reduced-motion driver"), Weather))
	{
		return false;
	}
	const float Previous = UKismetMaterialLibrary::GetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion"));
	ON_SCOPE_EXIT { UKismetMaterialLibrary::SetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion"), Previous); };
	UKismetMaterialLibrary::SetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion"), 1.f);
	Motion->TickComponent(.25f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("Reduced motion freezes phase"), Material->K2_GetScalarParameterValue(TEXT("OrganTime")), Phase);
	Gill->SetMaterial(0, Gill->GetStaticMesh()->GetMaterial(0));
	Motion->TickComponent(.25f, LEVELTICK_All, nullptr);
	Material = Cast<UMaterialInstanceDynamic>(Gill->GetMaterial(0));
	TestNotNull(TEXT("Rebound gill material receives the clock"), Material);
	if (!Material)
	{
		return false;
	}
	TestEqual(TEXT("Rebinding preserves phase"), Material->K2_GetScalarParameterValue(TEXT("OrganTime")), Phase);
	UKismetMaterialLibrary::SetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion"), 0.f);
	Presentation->Present(false);
	Motion->TickComponent(.25f, LEVELTICK_All, nullptr);
	TestFalse(TEXT("Classic hides the primary"), Main->IsVisible());
	TestFalse(TEXT("Classic hides the attachment"), Attachment->IsVisible());
	TestEqual(TEXT("Classic pauses the gill phase"), Material->K2_GetScalarParameterValue(TEXT("OrganTime")), Phase);
	TestEqual(TEXT("Native light remains untouched"), Native->Intensity, 321.f);
	Presentation->Present(true);
	Motion->TickComponent(.25f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("Remastered resumes phase"), Material->K2_GetScalarParameterValue(TEXT("OrganTime")), Phase + .25f);
	Motion->DestroyComponent();
	TestFalse(TEXT("Teardown unregisters primary"), Main->IsRegistered());
	TestFalse(TEXT("Teardown unregisters attachment"), Attachment->IsRegistered());
	Presentation->DestroyComponent();
	TestTrue(TEXT("Source mesh survives teardown"), Shell->GetStaticMesh() == Original);
	TestEqual(TEXT("Source collision survives teardown"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	return true;
}
#endif
