#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcFireComponent.h"
#include "AcFireLightLook.h"
#include "AcFireProfiles.h"
#include "AcPropFireProfiles.h"
#include "AcParticles.h"
#include "AcRetailFlame.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPropFireTest, "Mattekar.WorldArt.PropFire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPropFireTest::RunTest(const FString&)
{
	// One placed prop: its source, an optional native light and an optional retail flame emitter, as a cell static carries them.
	struct FPlaced
	{
		UAcAuthoredPropComponent* Prop = nullptr;
		UPointLightComponent* Light = nullptr;
		UAcParticleComponent* Retail = nullptr;
	};
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	const auto PlaceProp = [World](uint32 Identity, const FLinearColor* LightColour, bool bRetailFlame)
	{
		FPlaced Placed;
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source); Source->RegisterComponent();
		if (LightColour)
		{
			Placed.Light = NewObject<UPointLightComponent>(Actor);
			Actor->AddInstanceComponent(Placed.Light); Placed.Light->SetupAttachment(Source); Placed.Light->RegisterComponent();
			Placed.Light->SetIntensity(100); Placed.Light->SetLightColor(*LightColour);
		}
		if (bRetailFlame)
		{
			Placed.Retail = NewObject<UAcParticleComponent>(Actor);
			Actor->AddInstanceComponent(Placed.Retail); Placed.Retail->SetupAttachment(Source); Placed.Retail->RegisterComponent();
		}
		Placed.Prop = NewObject<UAcAuthoredPropComponent>(Actor);
		Actor->AddInstanceComponent(Placed.Prop); Placed.Prop->RegisterComponent();
		Placed.Prop->Source = Source; Placed.Prop->Identity = Identity;
		Placed.Prop->PrepareAssets();
		FlushAsyncLoading();
		return Placed;
	};
	// The lit twins batch 18 left drawing retail now take their model's remaster (#4423).
	TestTrue(TEXT("the lit candelabra is the candelabra"), AcAuthoredProp::Role(0x02000B8D) == AcAuthoredProp::ERole::Candelabra);
	TestTrue(TEXT("the lit Tumerok torch without a program is the Tumerok torch"),
		AcAuthoredProp::Role(0x02000B5B) == AcAuthoredProp::ERole::TumerokTorch);
	TestEqual(TEXT("the lit candelabra mounts through the unlit one's fitting"), AcAuthoredProp::FittedSetup(0x02000B8D), 0x02000105u);
	// The fireplace twin burning its own program (#4566) takes the fireplace remaster, mounted on its own part frame: the
	// kit was fitted to the bare part, which keeps its own mount.
	TestTrue(TEXT("the fireplace twin is the fireplace"), AcAuthoredProp::Role(0x02000BC8) == AcAuthoredProp::ERole::Fireplace);
	TestEqual(TEXT("its kit was fitted to the bare part"), AcAuthoredProp::FittedSetup(0x02000BC8), 0x01000A2Fu);
	TestEqual(TEXT("the bare part keeps its own frame"), AcAuthoredProp::FittedSetup(0x01000A2F), 0u);
	TestTrue(TEXT("the twin burns its full fire while its own program is lit"), AcAuthoredProp::BurnsOwnHearthFire(0x02000BC8) &&
		!AcAuthoredProp::BurnsOwnHearthFire(0x01000A2F));

	TestTrue(TEXT("the lever candle's server switches, spawned on a rig, take the remaster"),
		AcAuthoredProp::HasSkeletalSource(0x02000BE9));
	TestTrue(TEXT("and the fort torch's Torch levers (#4615)"), AcAuthoredProp::HasSkeletalSource(0x020001E5));

	// The coal pedestal's three setups share one model (#4561): each draws its remaster.
	for (const uint32 Pedestal : {0x02000242u, 0x02000229u, 0x02000273u})
	{
		TestTrue(TEXT("every coal pedestal setup is the coal pedestal"), AcAuthoredProp::Role(Pedestal) == AcAuthoredProp::ERole::CoalPedestal);
	}
	TestTrue(TEXT("every coal pedestal burns a low kit fire"),
		AcFire::FindPropFire(AcAuthoredProp::ERole::CoalPedestal).Profile == &AcFire::CoalPedestal());
	TestTrue(TEXT("and the game's fire set in its bowl gives way to it"), AcAuthoredProp::FireHostReachCm(AcAuthoredProp::ERole::CoalPedestal) > 0.);
	// The square coal pit's four setups share one model (#4687): each draws its remaster, burns the pit's flame (the
	// unlit 0x020017CF too) and keeps its own light's colour, not the pedestal's amber (Mattekar.WorldArt.SquareCoalPitLight).
	for (const uint32 Pit : {0x020017CAu, 0x020017CBu, 0x020017CCu, 0x020017CFu})
	{
		TestTrue(TEXT("every square coal pit setup is the square coal pit"), AcAuthoredProp::Role(Pit) == AcAuthoredProp::ERole::SquareCoalPit);
	}
	const AcFire::FPropFire PitFire = AcFire::FindPropFire(AcAuthoredProp::ERole::SquareCoalPit);
	TestTrue(TEXT("every square coal pit burns its flame, lit or not"), PitFire.Profile == &AcFire::SquareCoalPit() && PitFire.bBurnsUnlit);
	TestTrue(TEXT("the oil lamp burns a wick flame at its spout"),
		AcFire::FindPropFire(AcAuthoredProp::ERole::OilLamp).Profile == &AcFire::OilLampFlame());
	const AcFixtureLight::FProfile* LampLight = AcFire::FindLightLook(0x0200010B);
	TestTrue(TEXT("and lights warm from its flame, not retail's flat white"), LampLight && LampLight->Colour.IsSet() &&
		LampLight->Colour->B < LampLight->Colour->R && LampLight->EmitterLocation.IsSet());

	bool bLoaded = true;

	// The tiki torch burns retail's blue flame as the kit's, in its light's colour, in its bowl; retail's sprite gives way.
	const FLinearColor Blue(.25f, .45f, 1.f);
	FPlaced Tiki = PlaceProp(0x020009A3, &Blue, true);
	TestTrue(TEXT("the tiki torch and the fire kit load"), Tiki.Prop->PrepareAssets() && UAcFireComponent::AreAssetsReady());
	bLoaded &= TestTrue(TEXT("the authored tiki torch loads"), Tiki.Prop->LoadParts());
	if (bLoaded)
	{
		Tiki.Prop->bApplied = true;
		Tiki.Prop->UpdatePropFire(true);
		if (TestEqual(TEXT("a lit tiki torch burns one kit fire"), Tiki.Prop->Fires.Num(), 1))
		{
			UAcFireComponent* Fire = Tiki.Prop->Fires[0];
			TestTrue(TEXT("it burns while the torch's light does"), Fire->IsLit());
			TestTrue(TEXT("it stands in the bowl"), Fire->GetRelativeLocation().Equals(AcFire::TikiTorch().Base, .01));
			const FLinearColor ExpectedTint = AcFire::Tinted(AcFire::TikiTorch(), Blue).Tint;
			TArray<USceneComponent*> Children;
			Fire->GetChildrenComponents(true, Children);
			int32 TintedPieces = 0;
			for (USceneComponent* Child : Children)
			{
				const UStaticMeshComponent* Piece = Cast<UStaticMeshComponent>(Child);
				FLinearColor Tint{FLinearColor::Transparent};
				if (Piece && Piece->GetMaterial(0) && Piece->GetMaterial(0)->GetVectorParameterValue(FName(TEXT("Tint")), Tint) &&
					Tint.Equals(ExpectedTint, .01f))
				{
					++TintedPieces;
				}
			}
			TestTrue(TEXT("its flame takes the light's blue"), TintedPieces > 0);
		}
		TestTrue(TEXT("retail's sprite flame gives way to the kit's"), Tiki.Retail->bPresentationReplaced);
		Tiki.Light->SetIntensity(0); Tiki.Prop->UpdatePropFire(true);
		TestFalse(TEXT("a dark torch burns no fire"), Tiki.Prop->Fires[0]->IsLit());
		Tiki.Light->SetIntensity(100); Tiki.Prop->UpdatePropFire(false);
		TestFalse(TEXT("Effects Classic puts the kit's fire out"), Tiki.Prop->Fires[0]->IsLit());
		TestFalse(TEXT("and hands retail's flame back"), Tiki.Retail->bPresentationReplaced);
		Tiki.Prop->UpdatePropFire(true);
		Tiki.Prop->ClearParts();
		TestTrue(TEXT("clearing the torch removes its fire"), Tiki.Prop->Fires.IsEmpty());
		TestFalse(TEXT("and hands retail's flame back"), Tiki.Retail->bPresentationReplaced);
	}

	// The Tumerok torch's fire is an ordinary one, on the bundle in its basket.
	const FLinearColor Warm(1.f, .6f, .3f);
	FPlaced Tumerok = PlaceProp(0x02000AB9, &Warm, true);
	bLoaded &= TestTrue(TEXT("the authored Tumerok torch loads"), Tumerok.Prop->LoadParts());
	if (bLoaded)
	{
		Tumerok.Prop->bApplied = true;
		Tumerok.Prop->UpdatePropFire(true);
		if (TestEqual(TEXT("a lit Tumerok torch burns one kit fire"), Tumerok.Prop->Fires.Num(), 1))
		{
			TestTrue(TEXT("it stands on the bundle"), Tumerok.Prop->Fires[0]->GetRelativeLocation().Equals(AcFire::TumerokTorch().Base, .01));
			TestTrue(TEXT("it burns"), Tumerok.Prop->Fires[0]->IsLit());
		}
		TestTrue(TEXT("retail's sprite flame gives way"), Tumerok.Retail->bPresentationReplaced);
		Tumerok.Prop->ClearParts();
	}

	// The lit candelabra burns a flame on each candle; the unlit one, with no light, burns none.
	FPlaced Lit = PlaceProp(0x02000B8D, &Warm, true);
	bLoaded &= TestTrue(TEXT("the lit candelabra loads the candelabra"), Lit.Prop->LoadParts());
	if (bLoaded)
	{
		Lit.Prop->bApplied = true;
		Lit.Prop->UpdatePropFire(true);
		if (TestEqual(TEXT("a lit candelabra burns a flame on each candle"), Lit.Prop->Fires.Num(), 3))
		{
			const FTransform Mount = Lit.Prop->PartMount();
			for (int32 Index = 0; Index < 3; ++Index)
			{
				const FVector Expected = (FTransform(AcFire::CandelabraCandles[Index]) * Mount).TransformPosition(AcFire::CandelabraCandle().Base);
				TestTrue(TEXT("each flame stands in its candle"), Lit.Prop->Fires[Index]->GetRelativeLocation().Equals(Expected, .01));
			}
		}
		Lit.Prop->ClearParts();
	}
	// The wood stove has no light, only its flame program (#4586): its fire burns whenever Effects are Remastered and
	// casts its own firelight.
	FPlaced Stove = PlaceProp(0x02001766, nullptr, true);
	bLoaded &= TestTrue(TEXT("the authored wood stove loads"), Stove.Prop->LoadParts());
	if (bLoaded)
	{
		Stove.Prop->bApplied = true;
		Stove.Prop->UpdatePropFire(true);
		if (TestEqual(TEXT("a stove with no light burns one kit fire"), Stove.Prop->Fires.Num(), 1))
		{
			TestTrue(TEXT("it burns"), Stove.Prop->Fires[0]->IsLit());
			TestTrue(TEXT("on the coal bed behind the window"), Stove.Prop->Fires[0]->GetRelativeLocation().Equals(
				Stove.Prop->PartMount().TransformPosition(AcFire::IronStove().Base), .01));
		}
		if (TestEqual(TEXT("the stove casts one firelight"), Stove.Prop->FireLights.Num(), 1))
		{
			const UPointLightComponent* Glow = Stove.Prop->FireLights[0];
			TestTrue(TEXT("it shines while the fire burns"), Glow->IsVisible() && Glow->Intensity > 0.f);
			TestTrue(TEXT("in the firebox"), Glow->GetRelativeLocation().Equals(
				Stove.Prop->PartMount().TransformPosition(AcFire::IronStoveLight.Location), .01));
		}
		TestTrue(TEXT("retail's program gives way"), Stove.Retail->bPresentationReplaced);
		Stove.Prop->UpdatePropFire(false);
		TestFalse(TEXT("Effects Classic puts the stove's fire out"), Stove.Prop->Fires[0]->IsLit());
		TestFalse(TEXT("and its firelight"), Stove.Prop->FireLights[0]->IsVisible());
		TestFalse(TEXT("and hands retail's program back"), Stove.Retail->bPresentationReplaced);
		Stove.Prop->ClearParts();
		TestTrue(TEXT("clearing the stove removes its firelight"), Stove.Prop->FireLights.IsEmpty());
	}

	// The festival light burns a warm flame on each of its four coloured candles.
	FPlaced Festival = PlaceProp(0x02000706, &Warm, true);
	bLoaded &= TestTrue(TEXT("the authored festival light loads"), Festival.Prop->LoadParts());
	if (bLoaded)
	{
		Festival.Prop->bApplied = true;
		Festival.Prop->UpdatePropFire(true);
		TestEqual(TEXT("a lit festival light burns a flame on each candle"), Festival.Prop->Fires.Num(), 4);
		Festival.Light->SetIntensity(0); Festival.Prop->UpdatePropFire(true);
		TestFalse(TEXT("a festival light with a light, dark, burns nothing"), Festival.Prop->Fires[0]->IsLit());
		Festival.Prop->ClearParts();
	}

	// The lever candle's server switch never lights its light, yet retail burns its flame (#4586): the kit's flame burns,
	// and the server object's native flame rows give way to it.
	FPlaced Lever = PlaceProp(0x02000BE9, &Warm, true);
	bLoaded &= TestTrue(TEXT("the authored lever candle loads"), Lever.Prop->LoadParts());
	if (bLoaded)
	{
		Lever.Light->SetVisibility(false);
		Lever.Prop->bApplied = true;
		Lever.Prop->UpdatePropFire(true);
		TestTrue(TEXT("an unlit lever candle still burns its flame"), Lever.Prop->Fires.Num() == 1 && Lever.Prop->Fires[0]->IsLit());
		TestTrue(TEXT("and shines the light the server left dark"), Lever.Light->IsVisible());
		TestTrue(TEXT("its native flame rows give way"), AcRetailFlame::IsPresented(*Lever.Prop->GetOwner()));
		Lever.Prop->UpdatePropFire(false);
		TestFalse(TEXT("and come back under Effects Classic"), AcRetailFlame::IsPresented(*Lever.Prop->GetOwner()));
		TestFalse(TEXT("with its light dark again, as retail's"), Lever.Light->IsVisible());
		// The server lights it while the kit shows it (the mirror tags it lit): Classic leaves it lit.
		Lever.Prop->UpdatePropFire(true);
		Lever.Light->ComponentTags.AddUnique(AcFixtureLight::ServerLitTag);
		Lever.Prop->UpdatePropFire(false);
		TestTrue(TEXT("a light the server lit meanwhile stays lit"), Lever.Light->IsVisible());
		Lever.Prop->ClearParts();
	}

	FPlaced Unlit = PlaceProp(0x02000105, nullptr, false);
	bLoaded &= TestTrue(TEXT("the unlit candelabra loads"), Unlit.Prop->LoadParts());
	if (bLoaded)
	{
		Unlit.Prop->bApplied = true;
		Unlit.Prop->UpdatePropFire(true);
		TestTrue(TEXT("an unlit candelabra burns nothing"), Unlit.Prop->Fires.IsEmpty());
		Unlit.Prop->ClearParts();
	}
	World->DestroyWorld(false);
	return bLoaded;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFireplaceTwinLightTest, "Mattekar.WorldArt.FireplaceTwinLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The fireplace twin 0x02000BC8 has no light of its own: the hearth's light pair lights it while its own fire program
// burns, standing in its rotated part frame as the kit's fire does (#4589).
bool FAcFireplaceTwinLightTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	World->AddController(Controller);
	Controller->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
	Controller->PlayerCameraManager->InitializeFor(Controller);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source); Source->RegisterComponent();
	UAcParticleComponent* Program = NewObject<UAcParticleComponent>(Actor);
	Actor->AddInstanceComponent(Program); Program->SetupAttachment(Source); Program->RegisterComponent();
	UAcAuthoredPropComponent* Prop = NewObject<UAcAuthoredPropComponent>(Actor);
	Actor->AddInstanceComponent(Prop); Prop->RegisterComponent();
	Prop->Source = Source; Prop->Identity = 0x02000BC8;
	Prop->PrepareAssets();
	FlushAsyncLoading();
	const bool bLoaded = TestTrue(TEXT("the fireplace twin and the fire kit load"),
		Prop->PrepareAssets() && UAcFireComponent::AreAssetsReady() && Prop->LoadParts());
	if (bLoaded)
	{
		Program->SetScheduleDark(true);
		Prop->UpdateHeat(true);
		TestTrue(TEXT("a twin whose fire is out casts no light"), Prop->Lights.IsEmpty());
		Program->SetScheduleDark(false);
		Prop->UpdateHeat(true);
		// The twin's part frame is rotated and raised against the bare part's the kit was fitted to: a test against an
		// identity mount would prove nothing.
		TestFalse(TEXT("the twin mounts its kit through its own part frame"), Prop->PartMount().Equals(FTransform::Identity, .1));
		if (TestEqual(TEXT("a burning twin lights its hearth"), Prop->Lights.Num(), 2))
		{
			const FVector Core = Source->GetComponentTransform().TransformPosition(Prop->PartMount().TransformPosition(FVector(-43, 0, -98)));
			TestTrue(TEXT("its core light stands in the hearth's frame, not under the floor"),
				Prop->Lights[0]->GetComponentLocation().Equals(Core, .01));
		}
		Prop->UpdateHeat(false);
		TestTrue(TEXT("Effects Classic puts its light out"), Prop->Lights.IsEmpty());
	}
	World->DestroyWorld(false);
	return bLoaded;
}
#endif
