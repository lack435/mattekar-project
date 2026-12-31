#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcFireComponent.h"
#include "AcSetupLightService.h"
#include "AcTorchLight.h"
#include "Components/PointLightComponent.h"
#include "Engine/Scene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "Util/AcConsoleVariableOverride.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTorchLightIntentTest, "Mattekar.Rendering.TorchLight.Intent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTorchLightIntentTest::RunTest(const FString&)
{
	const FLinearColor Retail(250.f / 255.f, 215.f / 255.f, 156.f / 255.f);
	const FLinearColor Previous = FLinearColor::FromSRGBColor(FColor(255, 234, 176));
	const AcTorchLight::FLook Warm = AcTorchLight::Resolve(0x020001E5, true, Retail, Previous);
	TestTrue(TEXT("fort torch with retail amber intent takes the shared flame colour"),
		Warm.bApplied && Warm.Colour.Equals(AcWallTorchFlameColor));
	TestNearlyEqual(TEXT("accepted Drudge audition retains its brightness compensation"), Warm.IntensityScale, 1.747405f, .0001f);
	const FLinearColor StoredTarget = FLinearColor::FromSRGBColor(Warm.Colour.ToFColorSRGB());
	TestNearlyEqual(TEXT("actual stored light output preserves Rec709 luminance"),
		Warm.IntensityScale * AcTorchLight::Luminance(StoredTarget), AcTorchLight::Luminance(Previous), .0001f);
	TestTrue(TEXT("wall torch yellow is eligible"), AcTorchLight::HasWarmIntent(0x0200026E, FLinearColor(1.f, 1.f, .2f)));
	TestTrue(TEXT("dim orange intent is independent of brightness"),
		AcTorchLight::HasWarmIntent(0x020001EB, FLinearColor(.1f, .05f, .01f)));

	const FLinearColor Preserved[] = {FLinearColor::Green, FLinearColor::Blue, FLinearColor::Red,
		FLinearColor(.5f, .1f, 1.f), FLinearColor::White, FLinearColor(1.f, .98f, .9f), FLinearColor::Black};
	for (const FLinearColor& Native : Preserved)
	{
		// Even if a preceding treatment looks warm, classification must use the original colour.
		const AcTorchLight::FLook Look = AcTorchLight::Resolve(0x020001E5, true, Native, Previous);
		TestTrue(TEXT("coloured magic and ambiguous neutral light keep the existing policy"),
			!Look.bApplied && Look.Colour.Equals(Previous) && Look.IntensityScale == 1.f);
	}
	const AcTorchLight::FLook MagicalFixture = AcTorchLight::Resolve(0x020001F6, true, Retail, Previous);
	TestTrue(TEXT("a magical sconce is excluded even with warm RGB"), !MagicalFixture.bApplied && MagicalFixture.IntensityScale == 1.f);
	TestTrue(TEXT("the lever candle lights as its dungeon's wall torch"),
		AcTorchLight::Resolve(0x02000BE9, true, FLinearColor(1.f, 150.f / 255.f, 80.f / 255.f), Previous).bApplied);
	// The gilded wall sconce is a magic torch (#4586): lit as a torch in its own retail cyan, not the shared amber.
	const FLinearColor Cyan(0.f, 1.f, 1.f);
	const AcTorchLight::FLook Magic = AcTorchLight::Resolve(0x02001238, true, Cyan, Previous);
	TestTrue(TEXT("a magic torch keeps its retail colour and brightness"),
		Magic.bApplied && Magic.Colour.Equals(Cyan) && Magic.IntensityScale == 1.f);
	TestFalse(TEXT("and only while its remastered flame burns"), AcTorchLight::Resolve(0x02001238, false, Cyan, Previous).bApplied);
	const AcTorchLight::FLook Classic = AcTorchLight::Resolve(0x020001E5, false, Retail, Previous);
	TestTrue(TEXT("without a remastered flame both colour and brightness follow existing policy"),
		!Classic.bApplied && Classic.Colour.Equals(Previous) && Classic.IntensityScale == 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTorchLightLifecycleTest, "Mattekar.Rendering.TorchLight.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTorchLightLifecycleTest::RunTest(const FString&)
{
	// No content dependency: exercise the service and the same burning-state signal the fire kit owns.
	FAcConsoleVariableOverride Flicker;
	FAcConsoleVariableOverride RetailShape;
	ON_SCOPE_EXIT { Flicker.Restore(); RetailShape.Restore(); };
	Flicker.Apply(TEXT("ac.LightFlicker"), TEXT("0"));
	RetailShape.Apply(TEXT("ac.RetailLightShape"), TEXT("0"));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
	Actor->SetRootComponent(Light); Light->RegisterComponent();
	UAcFireComponent* Fire = NewObject<UAcFireComponent>(Actor);
	Actor->AddInstanceComponent(Fire); Fire->SetupAttachment(Light); Fire->RegisterComponent();
	const FLinearColor Retail(250.f / 255.f, 215.f / 255.f, 156.f / 255.f);
	Light->SetLightColor(Retail);
	Light->SetIntensityUnits(ELightUnits::Unitless);
	UAcSetupLightService* Service = NewObject<UAcSetupLightService>(Actor);
	UAcSetupLightService::FSpawnedLight& Entry = Service->SpawnedLights.AddDefaulted_GetRef();
	Entry.Light = Light; Entry.BaseIntensity = 93.f; Entry.BaseRangeM = 4.5f; Entry.bLocal = true;
	Entry.SetupId = 0x020001E5; Entry.NativeColor = Retail; Entry.bWarm = true;
	Service->UpdateSpawnedLights();
	const float OriginalIntensity = Light->Intensity;
	const FLinearColor OriginalColour = Light->GetLightColor();
	const float OriginalRadius = Light->AttenuationRadius;
	const float OriginalFalloff = Light->LightFalloffExponent;
	const float OriginalSourceRadius = Light->SourceRadius;
	const bool bOriginalShadows = Light->CastShadows;

	// Only the service is under test: bypass the visual kit's SetLit, which requires its built meshes.
	Fire->bLit = true; Service->UpdateSpawnedLights();
	const float WarmIntensity = Light->Intensity;
	TestTrue(TEXT("lighting the remastered fire applies amber outside the dungeon hue-deepening path"),
		Entry.bWarmTorch && Light->GetLightColor().Equals(AcWallTorchFlameColor, .002f));
	TestNearlyEqual(TEXT("service preserves pool luminance"),
		Light->Intensity * AcTorchLight::Luminance(Light->GetLightColor()),
		OriginalIntensity * AcTorchLight::Luminance(OriginalColour), .001f);
	for (int32 Tick = 0; Tick < 10; ++Tick) { Service->UpdateSpawnedLights(); }
	TestEqual(TEXT("brightness compensation never compounds"), Light->Intensity, WarmIntensity);
	TestEqual(TEXT("range is unchanged"), Light->AttenuationRadius, OriginalRadius);
	TestEqual(TEXT("falloff is unchanged"), Light->LightFalloffExponent, OriginalFalloff);
	TestEqual(TEXT("source size is unchanged"), Light->SourceRadius, OriginalSourceRadius);
	TestEqual(TEXT("shadow setting is unchanged"), bool(Light->CastShadows), bOriginalShadows);

	Flicker.Set(TEXT("0.2")); Service->UpdateSpawnedLights();
	TestTrue(TEXT("flicker stays centred on compensated brightness"),
		Light->Intensity >= WarmIntensity * .79f && Light->Intensity <= WarmIntensity * 1.21f);
	Flicker.Set(TEXT("0")); Service->UpdateSpawnedLights();
	TestEqual(TEXT("turning flicker off restores compensated steady output"), Light->Intensity, WarmIntensity);
	Fire->bLit = false; Service->UpdateSpawnedLights();
	TestFalse(TEXT("Classic/extinguished fire clears the treatment latch"), Entry.bWarmTorch);
	TestEqual(TEXT("Classic restores original brightness"), Light->Intensity, OriginalIntensity);
	TestTrue(TEXT("Classic restores original colour"), Light->GetLightColor().Equals(OriginalColour));
	Fire->bLit = true; Service->UpdateSpawnedLights();
	TestEqual(TEXT("relighting reapplies the same compensation"), Light->Intensity, WarmIntensity);

	// Outside automation a light re-derives on its own slot (#4568): an owner's change reaches it within
	// ac.LightDeriveStride updates rather than on the same one.
	{
		FAcConsoleVariableOverride Stride;
		ON_SCOPE_EXIT { Stride.Restore(); };
		Stride.Apply(TEXT("ac.LightDeriveStride"), TEXT("4"));
		TGuardValue<bool> Production(GIsAutomationTesting, false);
		const auto UpdatesUntil = [&](const bool bWarm)
		{
			for (int32 Update = 1; Update <= 8; ++Update)
			{
				Service->UpdateSpawnedLights();
				if (Entry.bWarmTorch == bWarm)
				{
					return Update;
				}
			}
			return 0;
		};
		Fire->bLit = false;
		const int32 Extinguished = UpdatesUntil(false);
		TestTrue(TEXT("an extinguished fire reaches its light within the stride"), Extinguished >= 1 && Extinguished <= 4);
		TestEqual(TEXT("and restores its brightness"), Light->Intensity, OriginalIntensity);
		Fire->bLit = true;
		const int32 Relit = UpdatesUntil(true);
		TestTrue(TEXT("a relit fire reaches its light within the stride"), Relit >= 1 && Relit <= 4);
		TestEqual(TEXT("and reapplies the same compensation"), Light->Intensity, WarmIntensity);
	}
	// Dawn and dusk move the exposure a hair every frame (#9691): an interior light follows on its own slot, not
	// on every update, and ends exactly on it. A jump reaches it at once.
	{
		FAcConsoleVariableOverride Stride;
		FAcConsoleVariableOverride Exposure;
		ON_SCOPE_EXIT { Stride.Restore(); Exposure.Restore(); };
		Stride.Apply(TEXT("ac.LightDeriveStride"), TEXT("4"));
		Exposure.Apply(TEXT("ac.ExposureEV"), TEXT("-5.6"));
		TGuardValue<bool> Production(GIsAutomationTesting, false);
		Service->UpdateSpawnedLights();
		const float Before = Light->Intensity;
		Exposure.Set(TEXT("-5.601"));
		int32 Writes = 0;
		for (int32 Update = 0; Update < 8; ++Update)
		{
			const float Held = Light->Intensity;
			Service->UpdateSpawnedLights();
			Writes += Light->Intensity != Held ? 1 : 0;
		}
		TestEqual(TEXT("a drift writes the light once"), Writes, 1);
		TestNearlyEqual(TEXT("and lands on the compensated brightness"), Light->Intensity / Before, FMath::Exp2(.001f), 1e-5f);
		Exposure.Set(TEXT("-6.6"));
		Service->UpdateSpawnedLights();
		TestNearlyEqual(TEXT("a jump reaches the light on the next update"), Light->Intensity / Before, 2.f, 1e-4f);
	}
	Service->UpdateSpawnedLights();
	Fire->DestroyComponent(); Service->UpdateSpawnedLights();
	TestEqual(TEXT("teardown restores brightness"), Light->Intensity, OriginalIntensity);
	TestTrue(TEXT("teardown restores colour"), Light->GetLightColor().Equals(OriginalColour));

	// The owner's parts and placement are kept while nothing changes (#9386): a change is still seen on the next update.
	for (int32 Tick = 0; Tick < 5; ++Tick) { Service->UpdateSpawnedLights(); }
	UAcFireComponent* Later = NewObject<UAcFireComponent>(Actor);
	Actor->AddInstanceComponent(Later); Later->SetupAttachment(Light); Later->RegisterComponent();
	Later->bLit = true; Service->UpdateSpawnedLights();
	TestEqual(TEXT("a fire that joins a settled owner reaches its light"), Light->Intensity, WarmIntensity);
	Later->DestroyComponent(); Service->UpdateSpawnedLights();
	TestEqual(TEXT("and leaves it when it goes"), Light->Intensity, OriginalIntensity);

	FAcConsoleVariableOverride VirtualShadows;
	FAcConsoleVariableOverride RoomShadow;
	ON_SCOPE_EXIT { VirtualShadows.Restore(); RoomShadow.Restore(); };
	VirtualShadows.Apply(TEXT("r.Shadow.Virtual.Enable"), TEXT("1"));
	RoomShadow.Apply(TEXT("ac.LightRoomShadowResolutionScale"), TEXT("8"));
	Actor->Tags.Add(TEXT("MattekarPlacement"));
	TGuardValue<bool> Production(GIsAutomationTesting, false);
	for (const bool bOutdoor : {false, true, false, true})
	{
		UAcSetupLightService::SetOutdoorPlacement(*Actor, bOutdoor);
		Service->UpdateSpawnedLights();
		TestEqual(TEXT("an owner that crosses a doorway has its light's shadow scale on the next update"),
			Light->ShadowResolutionScale, bOutdoor ? 1.0f : 8.0f);
		TestEqual(TEXT("and trees sway in its shadows only outdoors"), Light->bForceCachedShadowsForMovablePrimitives, !bOutdoor);
	}
	UAcSetupLightService::SetOutdoorPlacement(*Actor, false);
	for (const bool bVirtual : {true, false})
	{
		VirtualShadows.Apply(TEXT("r.Shadow.Virtual.Enable"), bVirtual ? TEXT("1") : TEXT("0"));
		Service->UpdateSpawnedLights();
		TestEqual(TEXT("classic shadow maps never get the flag"), Light->bForceCachedShadowsForMovablePrimitives, bVirtual);
	}
	return true;
}
#endif
