#include "AcOlthoiAcid.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcOlthoiAcidBasinMotion.h"
#include "AcParticles.h"
#include "AcSetupLightService.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiAcidPolicyTest, "Mattekar.Rendering.OlthoiAcid.Policy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiAcidPolicyTest::RunTest(const FString& Parameters)
{
	const FVector Absolute(2704598.599, -56668.9, -441.712);
	const AcOlthoiAcid::FPhases First = AcOlthoiAcid::MakePhases(Absolute);
	const FVector Origin(2700000, -57000, 0);
	const AcOlthoiAcid::FPhases Rebased = AcOlthoiAcid::MakePhases((Absolute - Origin) + Origin);
	TestEqual(TEXT("Brightness key survives rebasing"), First.Brightness, Rebased.Brightness);
	TestEqual(TEXT("Colour key survives rebasing"), First.Colour, Rebased.Colour);
	const AcOlthoiAcid::FPhases Neighbour = AcOlthoiAcid::MakePhases(FVector(2703868.9, -56201.4, -441.712));
	TestTrue(TEXT("Nearby brightness clocks differ"), FMath::Abs(FMath::Sin(First.Brightness - Neighbour.Brightness)) > .1);
	TestTrue(TEXT("Nearby colour clocks differ"), FMath::Abs(FMath::Sin(First.Colour - Neighbour.Colour)) > .1);
	const FLinearColor Native(FColor(0, 201, 0));
	const auto Luminance = [](const FLinearColor& Colour) { return .2126f * Colour.R + .7152f * Colour.G + .0722f * Colour.B; };
	for (int32 Sample = 0; Sample < 80; ++Sample)
	{
		const double Seconds = Sample * .5;
		const float Scale = AcOlthoiAcid::Brightness(Seconds, First, 1);
		const float White = AcOlthoiAcid::Whitening(Seconds, First, 1);
		TestTrue(TEXT("Brightness retains accepted amplitude"), Scale >= .9199f && Scale <= 1.0801f);
		TestTrue(TEXT("Whitening retains accepted amplitude"), White >= 0.f && White <= .3001f);
		TestTrue(TEXT("Whitening keeps linear luminance"), FMath::IsNearlyEqual(Luminance(AcOlthoiAcid::Tint(Native, White)), Luminance(Native), 1.e-6f));
		TestEqual(TEXT("Reduced motion holds brightness"), AcOlthoiAcid::Brightness(Seconds, First, 0), 1.f);
		TestEqual(TEXT("Reduced motion holds native tint"), AcOlthoiAcid::Whitening(Seconds, First, 0), 0.f);
	}
	TestTrue(TEXT("Black light remains black"), AcOlthoiAcid::Tint(FLinearColor::Black, .3f).IsAlmostBlack());
	return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FAcOlthoiAcidBasinTest, "Mattekar.Rendering.OlthoiAcid.Presentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The basin's own setup and the tunnels' green wall ooze, the same retail model, draw the same remaster
// and claim their light the same way (#4270).
void FAcOlthoiAcidBasinTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutBeautifiedNames.Add(TEXT("AcidBasin")); OutTestCommands.Add(TEXT("02000AB3"));
	OutBeautifiedNames.Add(TEXT("WallOoze")); OutTestCommands.Add(TEXT("0200028D"));
}

bool FAcOlthoiAcidBasinTest::RunTest(const FString& Parameters)
{
	const uint32 SetupId = FParse::HexNumber(*Parameters);
	if (!TestTrue(TEXT("Setup draws the acid basin remaster"), AcOlthoiAcid::IsBasinSetup(SetupId))) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* NativeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(NativeMesh);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
	Light->SetupAttachment(Source); Light->SetIntensityUnits(ELightUnits::Unitless);
	Light->SetRelativeLocation(FVector(100, 0, -29.5));
	Light->SetLightColor(FLinearColor(FColor(0, 201, 0))); Light->RegisterComponent();
	UAcSetupLightService* Lighting = NewObject<UAcSetupLightService>(Actor);
	UAcSetupLightService::FSpawnedLight Entry;
	Entry.Light = Light; Entry.BaseIntensity = 1; Entry.BaseRangeM = 5.2f; Entry.bLocal = true;
	Entry.SetupId = SetupId; Entry.NativeColor = FLinearColor(FColor(0, 201, 0));
	Entry.NativeLocation = Light->GetRelativeLocation();
	Lighting->SpawnedLights.Add(Entry); Lighting->UpdateSpawnedLights();
	const float BaselineIntensity = Light->Intensity;
	const FLinearColor BaselineColour = Light->GetLightColor();
	const float BaselineRadius = Light->AttenuationRadius;
	UAcAuthoredPropComponent::Attach(*Source, SetupId);
	UAcAuthoredPropComponent::Attach(*Source, SetupId);
	TestEqual(TEXT("One owner per source"), TInlineComponentArray<UAcAuthoredPropComponent*>(Actor).Num(), 1);
	UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Acid basin owner"), Overlay)) { return false; }
	Overlay->PrepareAssets(); FlushAsyncLoading();
	Overlay->Present(0.f, true, false);
	if (!TestEqual(TEXT("Complete grown basin bundle"), Overlay->Parts.Num(), 10)) { return false; }
	for (const UStaticMeshComponent* Part : Overlay->Parts)
	{
		TestEqual(TEXT("Four authored levels"), Part->GetStaticMesh()->GetNumLODs(), 4);
		TestEqual(TEXT("Native collision stays authoritative"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	}
	UAcParticleComponent* Emitter = NewObject<UAcParticleComponent>(Actor);
	Actor->AddInstanceComponent(Emitter); Emitter->SetupAttachment(Source); Emitter->RegisterComponent();
	Overlay->Present(.5f, true, true); Lighting->UpdateSpawnedLights();
	UAcOlthoiAcidBasinMotion* Motion = Overlay->AcidMotion;
	if (!TestNotNull(TEXT("Permanent motion owner"), Motion)) { return false; }
	TestFalse(TEXT("Native body is replaced"), Source->IsVisible());
	TestTrue(TEXT("Native emitter lights the vapor"), Overlay->Parts[4]->IsVisible());
	TestEqual(TEXT("Program replacement is tracked"), Motion->Emitters.Num(), 1);
	TestEqual(TEXT("No second fixture light"), TInlineComponentArray<UPointLightComponent*>(Actor).Num(), 1);
	TestTrue(TEXT("Accepted brightness modulation composes on native baseline"),
		Light->Intensity >= BaselineIntensity * .9199f && Light->Intensity <= BaselineIntensity * 1.0801f);
	TestEqual(TEXT("Pulse keeps light range"), Light->AttenuationRadius, BaselineRadius);
	Emitter->Stop(); Overlay->Present(1.f, true, true);
	TestFalse(TEXT("Drained native emission stops authored vapor"), Overlay->Parts[4]->IsVisible());
	Overlay->Present(.1f, true, false); Lighting->UpdateSpawnedLights();
	TestTrue(TEXT("Effects Classic keeps authored shell"), Overlay->Parts[0]->IsVisible());
	for (int32 Index = 5; Index < Overlay->Parts.Num(); ++Index)
	{
		TestTrue(TEXT("Effects Classic keeps the grown body and roots"), Overlay->Parts[Index]->IsVisible());
	}
	TestFalse(TEXT("Effects Classic hides bubbles"), Overlay->Parts[3]->IsVisible());
	TestFalse(TEXT("Effects Classic hides authored vapor"), Overlay->Parts[4]->IsVisible());
	TestEqual(TEXT("Effects Classic returns native light intensity"), Light->Intensity, BaselineIntensity);
	TestTrue(TEXT("Effects Classic returns native light colour"), Light->GetLightColor().Equals(BaselineColour));
	TestTrue(TEXT("Effects Classic releases native programs"), Motion->Emitters.IsEmpty());
	if (UMaterialParameterCollection* Weather = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather")))
	{
		UKismetMaterialLibrary::SetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion"), 1.f);
		const double Before = Motion->MotionTime;
		Overlay->Present(1.f, true, true); Lighting->UpdateSpawnedLights();
		TestEqual(TEXT("Reduced motion freezes liquid and vapor clock"), Motion->MotionTime, Before);
		float GasTime = -1.f;
		TestTrue(TEXT("Saved diffusing gas consumes the fixture clock"), Motion->Materials[4]->GetScalarParameterValue(FMaterialParameterInfo(TEXT("BasinTime")), GasTime));
		TestEqual(TEXT("Reduced motion reaches the diffusing gas"), GasTime, static_cast<float>(Before));
		TestEqual(TEXT("Reduced motion keeps native brightness"), Light->Intensity, BaselineIntensity);
		TestTrue(TEXT("Reduced motion keeps native green"), Light->GetLightColor().Equals(BaselineColour));
	}
	Overlay->Present(.1f, false, true); Lighting->UpdateSpawnedLights();
	TestTrue(TEXT("World Art Classic restores native body"), Source->IsVisible());
	TestTrue(TEXT("World Art Classic releases gas programs"), Motion->Emitters.IsEmpty());
	for (const UStaticMeshComponent* Part : Overlay->Parts) { TestFalse(TEXT("Classic hides all new geometry"), Part->IsVisible()); }
	TestTrue(TEXT("Original mesh retained"), Source->GetStaticMesh() == NativeMesh);
	TestEqual(TEXT("Original collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	UAcOlthoiAcidBasinMotion* Incomplete = NewObject<UAcOlthoiAcidBasinMotion>(Actor);
	TArray<TObjectPtr<UStaticMeshComponent>> Partial = Overlay->Parts; Partial.Pop();
	TestFalse(TEXT("Partial bundle cannot animate or claim programs"), Incomplete->Initialize(*Source, Partial));
	Overlay->DestroyComponent(); Lighting->UpdateSpawnedLights();
	TestFalse(TEXT("Cleanup unregisters motion owner"), Motion->IsRegistered());
	TestTrue(TEXT("Cleanup leaves native light colour"), Light->GetLightColor().Equals(BaselineColour));
	UInstancedStaticMeshComponent* Instances = NewObject<UInstancedStaticMeshComponent>(Actor);
	Instances->SetStaticMesh(NativeMesh); Instances->RegisterComponent(); Instances->AddInstance(FTransform::Identity);
	UAcAuthoredPropComponent::Attach(*Instances, SetupId);
	Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Unsupported instance still has fallback owner"), Overlay)) { return false; }
	TestFalse(TEXT("Instanced fallback retains native setup"), Overlay->LoadParts());
	TestTrue(TEXT("Fallback creates no parts"), Overlay->Parts.IsEmpty());
	return true;
}
#endif
