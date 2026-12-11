#include "AcHoltburgPresentationComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldSet.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCottageLanternTest,
	"Mattekar.Rendering.CottageInstanceLantern", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCottageLanternTest::RunTest(const FString&)
{
	const AcWorldSet::FScopedRetailWorldForTest RetailWorld;
	using AcTownDecorationAssets::ESet;
	TestTrue(TEXT("Target cottage prepares the existing lantern kit"),
		AcTownDecorationAssets::RequiredSets(0xBA9E, 0x03480000).Contains(ESet::CottageLantern));
	TestFalse(TEXT("Other landblocks do not request the instance dressing"),
		AcTownDecorationAssets::RequiredSets(0xBA9F, 0x03480000).Contains(ESet::CottageLantern));
	const TSharedPtr<FStreamableHandle> Load = UAssetManager::GetStreamableManager().RequestAsyncLoad(
		AcTownDecorationAssets::Paths(ESet::CottageLantern));
	if (!TestTrue(TEXT("Lantern assets requested"), Load.IsValid())) { return false; }
	Load->WaitUntilComplete(10.0f);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->SetWorldTransform(FTransform(FRotator(0, 46.812513, 0), FVector(-3527, -644, 5400), FVector(0.999954)));
	Source->RegisterComponent();
	const FTransform Original = Source->GetComponentTransform();
	UAcHoltburgPresentationComponent::AddCottageLantern(*Source, 0xBA9F0100);
	UAcHoltburgPresentationComponent::AddCottageLantern(*Source, 0xBA9E0101);
	TestNull(TEXT("Neither another cottage nor the adjacent room receives the lantern"),
		Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	UAcHoltburgPresentationComponent::AddCottageLantern(*Source, 0xBA9E0100);
	UAcHoltburgPresentationComponent::AddCottageLantern(*Source, 0xBA9E0100);
	TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
	TInlineComponentArray<UPointLightComponent*> Lights(Actor);
	TestEqual(TEXT("One five-part lantern after repeated attachment"), Parts.Num(), 6);
	TestEqual(TEXT("One instance light"), Lights.Num(), 1);
	TestTrue(TEXT("Original room pose is retained"), Source->GetComponentTransform().Equals(Original));
	TestEqual(TEXT("Original room collision is retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	for (UStaticMeshComponent* Part : Parts)
	{
		if (Part == Source) { continue; }
		TestTrue(TEXT("Hanging ring retains the accepted beam mount"),
			Part->GetComponentLocation().Equals(FVector(-3386.7, -494.54, 5695.08), 0.1));
		TestEqual(TEXT("Lantern has no gameplay collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestFalse(TEXT("Housing cannot swallow its light"), Part->CastShadow);
	}
	UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Streamed room owns the lantern"), Owner) && Lights.Num() == 1)
	{
		UPointLightComponent* Light = Lights[0];
		TestTrue(TEXT("Light remains inside the accepted housing"),
			Light->GetComponentLocation().Equals(FVector(-3386.7, -494.54, 5659.08), 0.1));
		TestTrue(TEXT("Shared lantern color"), Light->GetLightColor().Equals(
			FLinearColor(250.0f / 255.0f, 215.0f / 255.0f, 156.0f / 255.0f), 0.01f));
		TestEqual(TEXT("Shared fixture intensity units"), Light->IntensityUnits, ELightUnits::Unitless);
		TestFalse(TEXT("Shared non-inverse-square falloff"), Light->bUseInverseSquaredFalloff);
		Source->SetCustomPrimitiveDataFloat(1, 0.17f);
		Owner->UpdateAdditions(true);
		TestTrue(TEXT("Native service supplies light intensity"), Light->Intensity > 0.0f);
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part == Source) { continue; }
			const TArray<float>& Data = Part->GetCustomPrimitiveData().Data;
			TestTrue(TEXT("Glass and flame follow current native intensity"),
				Data.IsValidIndex(0) && FMath::IsNearlyEqual(Data[0], Light->Intensity / 360.0f));
			TestTrue(TEXT("Other cell presentation data is retained"),
				Data.IsValidIndex(1) && FMath::IsNearlyEqual(Data[1], 0.17f));
		}
		Owner->Present(true);
		ExpectCameraBodies(*this, *Actor);
		Owner->UpdateAdditions(false);
		TestFalse(TEXT("Hidden or non-remastered room extinguishes lantern"), Light->IsVisible());
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part == Source) { continue; }
			TestFalse(TEXT("Hidden room hides housing"), Part->IsVisible());
			TestEqual(TEXT("Hidden room extinguishes glass"), Part->GetCustomPrimitiveData().Data[0], 0.0f);
		}
		Owner->UpdateAdditions(true);
		TestTrue(TEXT("Returning to the room relights the same lantern"), Light->IsVisible());
		Owner->DestroyComponent();
		TestFalse(TEXT("Room unload releases native light"), Light->IsRegistered());
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part != Source) { TestFalse(TEXT("Room unload releases housing"), Part->IsRegistered()); }
		}
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
