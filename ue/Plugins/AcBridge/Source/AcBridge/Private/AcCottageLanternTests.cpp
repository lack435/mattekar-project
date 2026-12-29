#include "AcHoltburgPresentationComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcPrimitiveDataSlots.h"
#include "AcTownDecorationAssets.h"
#include "AcTownDecorationLoadTestHelpers.h"
#include "AcWorldSet.h"
#include "AcWorldStreamerTypes.h"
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
	TestTrue(TEXT("A cottage room prepares the lantern kit wherever it stands"),
		AcTownDecorationAssets::RequiredSets(0xBA9F, 0x03480000).Contains(ESet::CottageLantern));
	TestFalse(TEXT("Another room does not request it"),
		AcTownDecorationAssets::RequiredSets(0xBA9E, 0x03480001).Contains(ESet::CottageLantern));
	const TSharedPtr<FStreamableHandle> Load = LoadTownDecorationForTest(*this,
		AcTownDecorationAssets::Paths(ESet::CottageLantern), TEXT("Lantern assets"));
	const TSharedPtr<FStreamableHandle> LightLoad = LoadTownDecorationForTest(*this,
		AcTownDecorationAssets::Paths(ESet::CottageLanternLight), TEXT("Lantern light profile"));
	if (!Load || !LightLoad) { return false; }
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
	UAcHoltburgPresentationComponent::AddCottageLantern(*Source);
	UAcHoltburgPresentationComponent::AddCottageLantern(*Source);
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
		TestTrue(TEXT("The housing shades its light, straight down"),
			Light->IESTexture && Light->GetForwardVector().Equals(FVector::DownVector, .001));
		TestTrue(TEXT("Shared lantern color"), Light->GetLightColor().Equals(
			FLinearColor(250.0f / 255.0f, 215.0f / 255.0f, 156.0f / 255.0f), 0.01f));
		TestEqual(TEXT("Shared fixture intensity units"), Light->IntensityUnits, ELightUnits::Unitless);
		TestFalse(TEXT("Shared non-inverse-square falloff"), Light->bUseInverseSquaredFalloff);
		Source->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, 0.17f);
		Owner->UpdateAdditions(true);
		TestTrue(TEXT("Native service supplies light intensity"), Light->Intensity > 0.0f);
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part == Source) { continue; }
			const TArray<float>& Data = Part->GetCustomPrimitiveData().Data;
			TestTrue(TEXT("Glass and flame follow current native intensity"),
				Data.IsValidIndex(AcPrimitiveDataSlots::LampGlow) && FMath::IsNearlyEqual(Data[AcPrimitiveDataSlots::LampGlow], Light->Intensity / 360.0f));
			TestTrue(TEXT("Other cell presentation data is retained"),
				Data.IsValidIndex(AcPrimitiveDataSlots::InteriorAmbient) && FMath::IsNearlyEqual(Data[AcPrimitiveDataSlots::InteriorAmbient], 0.17f));
		}
		Owner->Present(true);
		ExpectCameraBodies(*this, *Actor);
		Owner->UpdateAdditions(false);
		TestFalse(TEXT("Hidden or non-remastered room extinguishes lantern"), Light->IsVisible());
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part == Source) { continue; }
			TestFalse(TEXT("Hidden room hides housing"), Part->IsVisible());
			TestEqual(TEXT("Hidden room extinguishes glass"), Part->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::LampGlow], 0.0f);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCottageLanternNeedTest,
	"Mattekar.Rendering.CottageLanternNeed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCottageLanternNeedTest::RunTest(const FString&)
{
	// The cottage at 0x9EA20100 (#10209): the next room's retail lantern hangs 76 cm from this room's beam mount.
	FAcEnvCell Next;
	Next.ShapeKey = 0x03480001;
	FAcEnvCell Room;
	Room.ShapeKey = 0x03480000;
	Room.AcPos = FVector(60.0, 36.0, 136.0);
	Room.AcRot = FQuat(FVector::UpVector, UE_DOUBLE_HALF_PI);
	Room.Visible = {0x101, 0x102};
	const auto FindCell = [&Next](uint16 Index) -> const FAcEnvCell* { return Index == 0x101 ? &Next : nullptr; };
	TestTrue(TEXT("a cottage room with no lamp gets one"), UAcHoltburgPresentationComponent::NeedsCottageLantern(Room, FindCell));
	FAcScenePlacement Lantern;
	Lantern.ModelId = 0x020001BD;
	// The mount turns with the room: 2.05 m along its X is 2.05 m along the landblock's Y.
	Lantern.AcPos = FVector(60.4, 38.7, 138.95);
	Next.Statics = {Lantern};
	TestFalse(TEXT("not beside the next room's lantern"), UAcHoltburgPresentationComponent::NeedsCottageLantern(Room, FindCell));
	Next.Statics[0].AcPos = FVector(62.05, 36.0, 138.95);
	TestTrue(TEXT("a lantern elsewhere in the next room leaves it dark"), UAcHoltburgPresentationComponent::NeedsCottageLantern(Room, FindCell));
	Next.Statics.Reset();
	Lantern.ModelId = 0x020001BC;
	Room.Statics = {Lantern};
	TestFalse(TEXT("a room with its own lamp needs none"), UAcHoltburgPresentationComponent::NeedsCottageLantern(Room, FindCell));
	Room.Statics.Reset();
	Room.ShapeKey = 0x03480001;
	TestFalse(TEXT("another room gets none"), UAcHoltburgPresentationComponent::NeedsCottageLantern(Room, FindCell));
	return true;
}
#endif
