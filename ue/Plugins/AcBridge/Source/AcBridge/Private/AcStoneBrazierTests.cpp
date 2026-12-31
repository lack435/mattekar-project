#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcFireComponent.h"
#include "AcFireLightLook.h"
#include "AcFireProfiles.h"
#include "AcSetupLightService.h"
#include "AcTownDecorationAssets.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStoneBrazierTest, "Mattekar.WorldArt.StoneBrazier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcStoneBrazierTest::RunTest(const FString&)
{
	// Every lit setup on the brazier's model (#4029): ordinary fire takes the amber look; magical
	// fire keeps its native colour.
	struct FVariant { uint32 Setup; bool bMagical; };
	const FVariant Variants[] = {
		{0x02000285, false}, {0x02000286, false}, {0x02000287, false}, {0x02000625, false}, {0x02000627, false},
		{0x020005B5, true}, {0x02000629, true}, {0x0200062A, true},
		{0x020005B6, true}, {0x02000626, true}, {0x02000628, true}, {0x02001A7E, true}};
	for (const FVariant& Variant : Variants)
	{
		const FString Name = FString::Printf(TEXT("0x%08X"), Variant.Setup);
		TestTrue(Name + TEXT(" selects the stone brazier"), AcAuthoredProp::Role(Variant.Setup) == AcAuthoredProp::ERole::StoneBrazier);
		TestEqual(Name + TEXT(" burns magical fire"), AcAuthoredProp::IsMagicalStoneBrazier(Variant.Setup), Variant.bMagical);
		const AcFixtureLight::FProfile* VariantLook = AcFire::FindLightLook(Variant.Setup);
		if (TestNotNull(Name + TEXT(" has a kit light look"), VariantLook))
		{
			TestEqual(Name + TEXT(" keeps its native colour only when magical"), !VariantLook->Colour.IsSet(), Variant.bMagical);
		}
	}
	TestTrue(TEXT("the bare setup has its own activation and stays native"), AcAuthoredProp::Role(0x02001944) == AcAuthoredProp::ERole::None);
	TestTrue(TEXT("the bare setup the game sets its fire in takes the kit (#3668)"), AcAuthoredProp::Role(0x02000104) == AcAuthoredProp::ERole::StoneBrazier);
	TestTrue(TEXT("fort brazier remains independent"), AcAuthoredProp::Role(0x0200034C) == AcAuthoredProp::ERole::FortBrazier);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source); Source->RegisterComponent();
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
	Actor->AddInstanceComponent(Light); Light->SetupAttachment(Source); Light->RegisterComponent();
	Light->SetRelativeLocation(FVector(3, 4, 231)); Light->SetIntensity(93); Light->SetAttenuationRadius(900);
	const FLinearColor Color = Light->GetLightColor();
	UAcAuthoredPropComponent* Prop = NewObject<UAcAuthoredPropComponent>(Actor);
	Actor->AddInstanceComponent(Prop); Prop->RegisterComponent();
	Prop->Source = Source; Prop->Identity = 0x02000285;
	Prop->PrepareAssets();
	FlushAsyncLoading();
	TestTrue(TEXT("saved bundle assets resolve"), Prop->PrepareAssets());
	UStaticMesh* Body = AcTownDecorationAssets::Resolve<UStaticMesh>(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/StoneBrazier/SM_stone"));
	if (!TestNotNull(TEXT("brazier body"), Body)) { World->DestroyWorld(false); return false; }
	UMaterialInterface* OriginalMaterial = Body->GetStaticMaterials()[0].MaterialInterface;
	Body->GetStaticMaterials()[0].MaterialInterface = nullptr;
	TestFalse(TEXT("incomplete material bundle stays native"), Prop->LoadParts());
	TestTrue(TEXT("fallback creates no partial replacement"), Prop->Parts.IsEmpty() && Source->IsVisible());
	Body->GetStaticMaterials()[0].MaterialInterface = OriginalMaterial;
	const bool bLoaded = TestTrue(TEXT("complete saved bundle loads"), Prop->LoadParts());
	if (bLoaded)
	{
		TestEqual(TEXT("the brazier keeps its body, fuel and embers; the kit draws the fire"), Prop->Parts.Num(), 3);
		UAcSetupLightService* Service = NewObject<UAcSetupLightService>();
		UAcSetupLightService::FSpawnedLight& Entry = Service->SpawnedLights.AddDefaulted_GetRef();
		Entry.Light = Light; Entry.BaseIntensity = 93; Entry.BaseRangeM = 9; Entry.bLocal = true;
		Entry.SetupId = 0x02000285; Entry.NativeColor = Color;
		Service->UpdateSpawnedLights();
		const float NativeIntensity = Light->Intensity;
		TestTrue(TEXT("native light keeps its colour while the fixture is native"), Light->GetLightColor().Equals(Color));

		Prop->bApplied = true;
		Prop->Parts[0]->SetVisibility(true); Prop->Parts[1]->SetVisibility(true);
		Prop->UpdateStoneBrazier(true, true);
		TestTrue(TEXT("retained light moves into the fire"), Light->GetRelativeLocation().Equals(FVector(0, 0, 260)));
		TestEqual(TEXT("a lit brazier burns one kit fire"), Prop->Fires.Num(), 1);
		TestTrue(TEXT("the fire burns while its light is on"), Prop->Fires.Num() == 1 && Prop->Fires[0]->IsLit());
		for (int32 Index = 0; Index < Prop->Parts.Num(); ++Index)
		{
			TestEqual(TEXT("no added gameplay collision"), Prop->Parts[Index]->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		}

		// The service, the light's only writer, takes the kit's look while the kit's fire is drawn.
		const AcFixtureLight::FProfile& Look = *AcFire::FindLightLook(0x02000285);
		Service->UpdateSpawnedLights();
		TestTrue(TEXT("remastered fire takes the kit's light colour"), Light->GetLightColor().Equals(*Look.Colour, .01f));
		TestEqual(TEXT("remastered fire pools its light"), Light->LightFalloffExponent, Look.Room.FalloffExponent);
		TestTrue(TEXT("remastered fire scales the native intensity"),
			FMath::IsNearlyEqual(Light->Intensity, NativeIntensity * Look.Room.IntensityScale, .01f));

		// The same brazier burning outdoors keeps the outdoor policy: the room's pooling stays in the room (#3768).
		UPointLightComponent* Street = NewObject<UPointLightComponent>(Actor);
		Actor->AddInstanceComponent(Street); Street->SetupAttachment(Source); Street->RegisterComponent();
		UAcSetupLightService::FSpawnedLight& Outdoor = Service->SpawnedLights.AddDefaulted_GetRef();
		Outdoor.Light = Street; Outdoor.BaseIntensity = 93; Outdoor.BaseRangeM = 9; Outdoor.bLocal = true;
		Outdoor.bOutdoor = true; Outdoor.SetupId = 0x02000285; Outdoor.NativeColor = Color;
		Service->UpdateSpawnedLights();
		const float PolicyFalloff = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LightFalloffExponent"))->GetFloat();
		TestTrue(TEXT("an outdoor fire still takes the kit's colour"), Street->GetLightColor().Equals(*Look.Colour, .01f));
		TestEqual(TEXT("an outdoor fire keeps the policy falloff"), Street->LightFalloffExponent, PolicyFalloff);
		TestEqual(TEXT("an outdoor fire keeps the fire's source size"), Street->SourceRadius, Look.SourceRadiusCm);
		const float OutdoorScale = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LightIntensityScaleOutdoor"))->GetFloat();
		if (OutdoorScale >= 0.f)
		{
			TestTrue(TEXT("an outdoor fire takes no room intensity scale"),
				FMath::IsNearlyEqual(Street->Intensity, 93.f * OutdoorScale, .01f));
		}
		// The fixture reads every light on its actor; the rest of this test is about one.
		Street->DestroyComponent();
		Service->UpdateSpawnedLights();

		auto CheckBrazierGlow = [&](float Expected, const TCHAR* Label)
		{
			for (UMaterialInstanceDynamic* Material : Prop->HeatMaterials)
			{
				float Heat = -1.f;
				TestTrue(Label, Material->GetScalarParameterValue(FName(TEXT("FixtureLit")), Heat) && Heat == Expected);
			}
		};
		Light->SetIntensity(0); Prop->UpdateStoneBrazier(true, true);
		TestFalse(TEXT("unlit source puts the fire out"), Prop->Fires[0]->IsLit());
		TestFalse(TEXT("unlit source hides its embers"), Prop->Parts[2]->IsVisible());
		CheckBrazierGlow(0.f, TEXT("unlit source leaves coals cold"));
		TestTrue(TEXT("unlit fuel remains visible"), Prop->Parts[1]->IsVisible());
		Light->SetIntensity(93); Prop->UpdateStoneBrazier(true, false);
		TestFalse(TEXT("Effects Classic puts the kit's fire out"), Prop->Fires[0]->IsLit());
		TestTrue(TEXT("Effects Classic keeps lit brazier embers visible (#10587)"), Prop->Parts[2]->IsVisible());
		CheckBrazierGlow(1.f, TEXT("Effects Classic keeps lit brazier coals glowing (#10587)"));
		Light->SetIntensity(0); Prop->UpdateStoneBrazier(true, false);
		TestFalse(TEXT("unlit brazier stays dark under Effects Classic"), Prop->Parts[2]->IsVisible());
		CheckBrazierGlow(0.f, TEXT("unlit brazier coals stay cold under Effects Classic"));
		Light->SetIntensity(93);

		Prop->Restore();
		CheckBrazierGlow(0.f, TEXT("Classic restores brazier coals to cold"));
		TestTrue(TEXT("Classic restores exact light position"), Light->GetRelativeLocation().Equals(FVector(3, 4, 231)));
		TestEqual(TEXT("Classic leaves native collision"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestTrue(TEXT("Classic restores source drawing"), Source->IsVisible() && !Source->bHiddenInGame);
		TestFalse(TEXT("Classic puts the kit's fire out"), Prop->Fires[0]->IsLit());
		Service->UpdateSpawnedLights();
		TestTrue(TEXT("Classic restores the native light colour"), Light->GetLightColor().Equals(Color, .01f));
		Prop->ClearParts();
		TestTrue(TEXT("clearing the fixture removes its fire"), Prop->Fires.IsEmpty());

		// The green variant reuses the body, burns clean and never inherits orange coals or light.
		Prop->Identity = 0x020005B5;
		const FLinearColor Green(0.f, .58f, .13f);
		Light->SetLightColor(Green);
		Service->SpawnedLights[0].SetupId = 0x020005B5;
		Service->SpawnedLights[0].NativeColor = Green;
		TestTrue(TEXT("green variant reuses the complete saved bundle"), Prop->LoadParts());
		Prop->bApplied = true;
		Prop->UpdateStoneBrazier(true, true);
		if (TestEqual(TEXT("green variant burns one kit fire"), Prop->Fires.Num(), 1))
		{
			TArray<USceneComponent*> Children;
			Prop->Fires[0]->GetChildrenComponents(true, Children);
			int32 TintedPieces = 0;
			const FLinearColor ExpectedTint = AcFire::Tinted(AcFire::StoneBrazier(), Green).Tint;
			for (USceneComponent* Child : Children)
			{
				if (UStaticMeshComponent* Piece = Cast<UStaticMeshComponent>(Child))
				{
					FLinearColor Tint{FLinearColor::Transparent};
					TestTrue(TEXT("each magical fire piece takes the native green tint"),
						Piece->GetMaterial(0)->GetVectorParameterValue(FName(TEXT("Tint")), Tint) && Tint.Equals(ExpectedTint, .01f));
					++TintedPieces;
				}
			}
			TestEqual(TEXT("magic draws flame, tongues and two tinted swarms without smoke or haze"),
				TintedPieces, 1 + AcFire::StoneBrazier().Tongues.Num() + 2);
		}
		TestFalse(TEXT("green fire hides saved orange embers"), Prop->Parts[2]->IsVisible());
		for (UMaterialInstanceDynamic* Material : Prop->HeatMaterials)
		{
			float Heat = -1.f;
			TestTrue(TEXT("magic leaves the saved orange fuel cold"),
				Material->GetScalarParameterValue(FName(TEXT("FixtureLit")), Heat) && Heat == 0.f);
		}
		Service->UpdateSpawnedLights();
		TestTrue(TEXT("green fire keeps its native light colour"), Light->GetLightColor().Equals(Green, .01f));
		Prop->UpdateStoneBrazier(true, false);
		TestFalse(TEXT("Effects Classic extinguishes magical kit fire"), Prop->Fires[0]->IsLit());
		TestFalse(TEXT("Effects Classic keeps magical brazier orange embers hidden"), Prop->Parts[2]->IsVisible());
		for (UMaterialInstanceDynamic* Material : Prop->HeatMaterials)
		{
			float Heat = -1.f;
			TestTrue(TEXT("Effects Classic leaves magical orange fuel cold"),
				Material->GetScalarParameterValue(FName(TEXT("FixtureLit")), Heat) && Heat == 0.f);
		}
		Prop->Restore();
		TestTrue(TEXT("Classic restores the magical light's native position"), Light->GetRelativeLocation().Equals(FVector(3, 4, 231)));
		Service->UpdateSpawnedLights();
		TestTrue(TEXT("Classic keeps its green native light"), Light->GetLightColor().Equals(Green, .01f));
	}
	Prop->ClearParts(); World->DestroyWorld(false);
	return bLoaded;
}
#endif
