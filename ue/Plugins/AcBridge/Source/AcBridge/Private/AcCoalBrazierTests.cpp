#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcFireComponent.h"
#include "AcFireLightLook.h"
#include "AcFireProfiles.h"
#include "AcSetupLightService.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoalBrazierTest, "Mattekar.WorldArt.CoalBrazier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoalBrazierTest::RunTest(const FString&)
{
	// Retail hangs the one coal brazier model under four setups (#3668, #4423), and the tall twin's under four more;
	// all draw the authored brazier and take its light.
	for (const uint32 Setup : {0x02000348u, 0x02000349u, 0x0200034Au, 0x02000347u})
	{
		TestTrue(FString::Printf(TEXT("0x%08X selects the coal brazier"), Setup),
			AcAuthoredProp::Role(Setup) == AcAuthoredProp::ERole::CoalBrazier);
		TestNotNull(FString::Printf(TEXT("0x%08X takes the kit's light"), Setup), AcFire::FindLightLook(Setup));
	}
	for (const uint32 Setup : {0x02000355u, 0x02000356u, 0x02000357u, 0x02000358u})
	{
		TestTrue(FString::Printf(TEXT("0x%08X selects the tall brazier"), Setup),
			AcAuthoredProp::Role(Setup) == AcAuthoredProp::ERole::TallBrazier);
		TestNotNull(FString::Printf(TEXT("0x%08X takes the kit's light"), Setup), AcFire::FindLightLook(Setup));
	}
	const AcFixtureLight::FProfile* Look = AcFire::FindLightLook(0x0200034A);
	const AcFixtureLight::FProfile* TallLook = AcFire::FindLightLook(0x02000355);
	if (!TestNotNull(TEXT("the coal brazier has a kit light look"), Look) || !TestNotNull(TEXT("so does its tall twin"), TallLook))
	{
		return false;
	}
	TestTrue(TEXT("its light burns below the hub"), Look->EmitterLocation && Look->EmitterLocation->Equals(AcFire::CoalBrazierLightCm));
	TestTrue(TEXT("the tall twin's light stands where its scaled hub puts it"),
		TallLook->EmitterLocation && TallLook->EmitterLocation->Equals(AcFire::CoalBrazierLightCm * 1.37, .01));

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source); Source->RegisterComponent();
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
	Actor->AddInstanceComponent(Light); Light->SetupAttachment(Source); Light->RegisterComponent();
	Light->SetRelativeLocation(FVector(-10, 1.5, 241)); Light->SetIntensity(100); Light->SetAttenuationRadius(1000);
	UAcAuthoredPropComponent* Prop = NewObject<UAcAuthoredPropComponent>(Actor);
	Actor->AddInstanceComponent(Prop); Prop->RegisterComponent();
	Prop->Source = Source; Prop->Identity = 0x0200034A;
	Prop->PrepareAssets();
	FlushAsyncLoading();
	TestTrue(TEXT("the brazier and the fire kit load"), Prop->PrepareAssets() && UAcFireComponent::AreAssetsReady());
	if (TestTrue(TEXT("the authored brazier loads"), Prop->LoadParts()))
	{
		for (const UStaticMeshComponent* Part : Prop->Parts)
		{
			TestFalse(TEXT("the brazier's iron does not shadow the hall its light fills"), Part->CastShadow);
		}
		Prop->bApplied = true;
		Prop->UpdatePropFire(true);
		if (TestEqual(TEXT("a lit brazier burns a fire in each bowl"), Prop->Fires.Num(), 3))
		{
			for (int32 Index = 0; Index < 3; ++Index)
			{
				const FVector Expected = AcFire::CoalBrazierBowls[Index] + AcFire::CoalBrazier().Base;
				TestTrue(TEXT("each fire stands on its bowl's coals"), Prop->Fires[Index]->GetRelativeLocation().Equals(Expected, .01));
				TestTrue(TEXT("each fire burns while the light is on"), Prop->Fires[Index]->IsLit());
			}
		}

		// The service, the light's only writer, takes the kit's look and moves the light below the hub.
		UAcSetupLightService* Service = NewObject<UAcSetupLightService>();
		UAcSetupLightService::FSpawnedLight& Entry = Service->SpawnedLights.AddDefaulted_GetRef();
		Entry.Light = Light; Entry.BaseIntensity = 100; Entry.BaseRangeM = 10; Entry.bLocal = true;
		Entry.SetupId = 0x0200034A; Entry.NativeColor = Light->GetLightColor(); Entry.NativeLocation = Light->GetRelativeLocation();
		Service->UpdateSpawnedLights();
		TestTrue(TEXT("the burning brazier takes the kit's amber"), Light->GetLightColor().Equals(*Look->Colour, .01f));
		TestTrue(TEXT("its light moves below the hub"), Light->GetRelativeLocation().Equals(AcFire::CoalBrazierLightCm, .01));

		Light->SetIntensity(0); Prop->UpdatePropFire(true);
		TestFalse(TEXT("an unlit brazier burns no fire"), Prop->Fires.Num() == 3 && Prop->Fires[0]->IsLit());
		Light->SetIntensity(100); Prop->UpdatePropFire(false);
		TestFalse(TEXT("Effects Classic puts the fires out"), Prop->Fires.Num() == 3 && Prop->Fires[0]->IsLit());
		Prop->ClearParts();
		TestTrue(TEXT("clearing the brazier removes its fires"), Prop->Fires.IsEmpty());
	}
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSquareCoalPitLightTest, "Mattekar.WorldArt.SquareCoalPitLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSquareCoalPitLightTest::RunTest(const FString&)
{
	// The pit's retail light stands under its coal bed, inside the remastered bowl (#4687): the coals may not shadow it, and
	// while the fire burns it lifts over the bowl in the coal braziers' amber, as the pedestal's over the same bowl.
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source); Source->RegisterComponent();
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
	Actor->AddInstanceComponent(Light); Light->SetupAttachment(Source); Light->RegisterComponent();
	const FVector Native(.1, -.7, 2.8);
	const FLinearColor Colour(.99f, .76f, .53f);
	Light->SetRelativeLocation(Native); Light->SetIntensity(100); Light->SetAttenuationRadius(1500); Light->SetLightColor(Colour);
	UAcAuthoredPropComponent* Prop = NewObject<UAcAuthoredPropComponent>(Actor);
	Actor->AddInstanceComponent(Prop); Prop->RegisterComponent();
	Prop->Source = Source; Prop->Identity = 0x020017CA;
	Prop->PrepareAssets();
	FlushAsyncLoading();
	TestTrue(TEXT("the pit and the fire kit load"), Prop->PrepareAssets() && UAcFireComponent::AreAssetsReady());
	if (TestTrue(TEXT("the authored pit loads"), Prop->LoadParts()) && TestEqual(TEXT("bowl and coals"), Prop->Parts.Num(), 2))
	{
		TestTrue(TEXT("the bowl casts its shadow"), Prop->Parts[0]->CastShadow);
		TestFalse(TEXT("its coals, a borrowed '_embers' finish, cast none over the light beneath them"), Prop->Parts[1]->CastShadow);
		Prop->bApplied = true;
		Prop->UpdatePropFire(true);
		TestTrue(TEXT("the pit burns its fire"), Prop->Fires.Num() == 1 && Prop->Fires[0]->IsLit());

		UAcSetupLightService* Service = NewObject<UAcSetupLightService>();
		UAcSetupLightService::FSpawnedLight& Entry = Service->SpawnedLights.AddDefaulted_GetRef();
		Entry.Light = Light; Entry.BaseIntensity = 100; Entry.BaseRangeM = 15; Entry.bLocal = true;
		Entry.SetupId = 0x020017CA; Entry.NativeColor = Colour; Entry.NativeLocation = Native;
		Service->UpdateSpawnedLights();
		const AcFixtureLight::FProfile* Look = AcFire::FindLightLook(0x020017CA);
		TestTrue(TEXT("while it burns its light stands over the bowl"),
			Look && Look->EmitterLocation && Light->GetRelativeLocation().Equals(*Look->EmitterLocation, .01) &&
			Look->EmitterLocation->Z > 30.4);
		const AcFixtureLight::FProfile* Pedestal = AcFire::FindLightLook(0x02000242);
		TestTrue(TEXT("in the coal pedestal's amber, not retail's pale yellow"), Look && Look->Colour && Pedestal && Pedestal->Colour &&
			Look->Colour->Equals(*Pedestal->Colour) && Light->GetLightColor().Equals(*Look->Colour, .01f));
		Prop->ClearParts();
	}
	World->DestroyWorld(false);
	return true;
}
#endif
