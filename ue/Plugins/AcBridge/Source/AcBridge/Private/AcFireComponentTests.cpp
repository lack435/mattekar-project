#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcRuntimeStaticMesh.h"
#include "AcWorldPick.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Util/AcMeshCollision.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFireComponentTest, "Mattekar.Effects.FireKit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFireComponentTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	const AcFire::FProfile& Profile = AcFire::StoneBrazier();
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	auto Fixture = [World](const FVector& Location)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root); Root->RegisterComponent();
		Actor->SetActorLocation(Location);
		return Root;
	};
	USceneComponent* First = Fixture(FVector(1000, 2000, 0));
	UAcFireComponent* Fire = UAcFireComponent::Attach(*First, FTransform::Identity, Profile);
	if (!TestNotNull(TEXT("a fire attaches once its assets are loaded"), Fire)) { World->DestroyWorld(false); return false; }
	TestTrue(TEXT("the fire stands on the fuel"), Fire->GetRelativeLocation().Equals(Profile.Base));

	// Volume, tongues, the ember stream and the crackle, the smoke columns and the haze.
	const int32 Expected = 1 + Profile.Tongues.Num() + 2 + Profile.Smoke.Num() + 1;
	TestEqual(TEXT("one piece per profile layer"), Fire->Pieces.Num(), Expected);
	int32 Embers = 0;
	for (UPrimitiveComponent* Piece : Fire->Pieces)
	{
		TestEqual(TEXT("a fire adds no collision"), Piece->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestFalse(TEXT("a fire casts no shadow; its light does"), Piece->CastShadow != 0);
		// The volume box and the shader-placed cards are not the fixture's shape: the brazier is picked by its own art.
		TestTrue(TEXT("a fire piece is never pick geometry"), AcWorldPick::IsPickEffect(*Piece));
		if (const UInstancedStaticMeshComponent* Swarm = Cast<UInstancedStaticMeshComponent>(Piece)) { Embers += Swarm->GetInstanceCount(); }
	}
	TestEqual(TEXT("every ember and pop spark is an instance"), Embers, Profile.EmberCount + Profile.PopCount);
	TestFalse(TEXT("the fixture it burns on stays pickable"), AcWorldPick::IsPickEffect(*First));

	TestFalse(TEXT("a new fire waits unlit"), Fire->IsLit() || Fire->Pieces[0]->IsVisible());
	Fire->SetLit(true);
	// Nothing overhead stops the camera in an empty world: an open sky pools no haze.
	TestTrue(TEXT("lit, every piece but the haze draws"), Fire->Pieces.FindByPredicate(
		[Fire](const UPrimitiveComponent* Piece) { return Piece->IsVisible() == (Piece == Fire->Haze); }) == nullptr);
	TestTrue(TEXT("a burning fire is found on its owner"), UAcFireComponent::IsBurning(*First->GetOwner()));
	auto WindExposures = [Fire]
	{
		TArray<float> Exposures;
		for (const TArray<TObjectPtr<UMaterialInstanceDynamic>>* Materials : {&Fire->FlameMaterials, &Fire->SmokeMaterials, &Fire->SwarmMaterials})
		{
			for (const UMaterialInstanceDynamic* Material : *Materials)
			{
				Material->GetScalarParameterValue(FName(TEXT("WindExposure")), Exposures.AddDefaulted_GetRef());
			}
		}
		return Exposures;
	};
	TestEqual(TEXT("flames, smoke and embers all feel the wind"), WindExposures().Num(), 1 + Profile.Tongues.Num() + Profile.Smoke.Num() + 2);
	TestTrue(TEXT("the wind reaches a fire by default"), !WindExposures().ContainsByPredicate([](float Exposure) { return Exposure != 1.f; }));
	auto BoxWidth = [](const UAcFireComponent* Burning)
	{
		FLinearColor Size;
		Burning->FlameMaterials[0]->GetVectorParameterValue(FName(TEXT("BoxSize")), Size);
		return Size.R;
	};
	const float WindyBox = BoxWidth(Fire);
	TestEqual(TEXT("the box drawn is the box the flame marches"), static_cast<float>(Fire->VolumeBox->GetRelativeScale3D().X * 100.), WindyBox, 0.01f);
	TestTrue(TEXT("a burning fire's box holds its lean"), WindyBox > static_cast<float>(Fire->StillBoxSize.X));
	// The cell's tag can land after the fire attaches, so it counts from the next lighting.
	Fire->SetLit(false);
	First->GetOwner()->Tags.Add(UAcFireComponent::ShelteredActorTag);
	Fire->SetLit(true);
	TestTrue(TEXT("a surface building shelters the fire"), !WindExposures().ContainsByPredicate([](float Exposure) { return Exposure != 0.f; }));
	TestEqual(TEXT("a sheltered fire keeps the small box"), BoxWidth(Fire), static_cast<float>(Fire->StillBoxSize.X), 0.01f);
	First->GetOwner()->Tags.Remove(UAcFireComponent::ShelteredActorTag);
	UAcFireComponent* Lantern = UAcFireComponent::Attach(*First, FTransform::Identity, AcFire::StandingLantern());
	Lantern->SetLit(true);
	float LanternExposure = -1.f;
	Lantern->FlameMaterials[0]->GetScalarParameterValue(FName(TEXT("WindExposure")), LanternExposure);
	TestEqual(TEXT("a flame behind glass stays upright"), LanternExposure, 0.f);
	TestEqual(TEXT("and keeps the small box"), BoxWidth(Lantern), static_cast<float>(Lantern->StillBoxSize.X), 0.01f);
	Lantern->DestroyComponent();
	Fire->SetLit(false);
	TestFalse(TEXT("out, nothing draws"), Fire->Pieces[0]->IsVisible() || UAcFireComponent::IsBurning(*First->GetOwner()));

	// The flame follows its light's flicker, within bounds, without writing the light.
	UPointLightComponent* Light = NewObject<UPointLightComponent>(First->GetOwner());
	Light->SetupAttachment(First); Light->RegisterComponent();
	Light->SetIntensity(100);
	Fire->SetPulseLight(Light);
	Fire->SetLit(true);
	Fire->TickComponent(.016f, LEVELTICK_All, nullptr);
	Light->SetIntensity(1000);
	Fire->TickComponent(.016f, LEVELTICK_All, nullptr);
	float Pulse = 0.f;
	Fire->FlameMaterials[0]->GetScalarParameterValue(FName(TEXT("Pulse")), Pulse);
	TestTrue(TEXT("a flare brightens the flame, clamped"), FMath::IsNearlyEqual(Pulse, 1.25f));
	TestEqual(TEXT("the fire never writes its light"), Light->Intensity, 1000.f);

	// Neighbouring fires of one profile must not move in step.
	UAcFireComponent* Neighbour = UAcFireComponent::Attach(*Fixture(FVector(1180, 2000, 0)), FTransform::Identity, Profile);
	float SeedA = 0.f, SeedB = 0.f;
	Fire->FlameMaterials[0]->GetScalarParameterValue(FName(TEXT("Seed")), SeedA);
	Neighbour->FlameMaterials[0]->GetScalarParameterValue(FName(TEXT("Seed")), SeedB);
	TestFalse(TEXT("neighbouring fires seed apart"), FMath::IsNearlyEqual(SeedA, SeedB, .5f));
	float Again = 0.f;
	UAcFireComponent::Attach(*First, FTransform::Identity, Profile)->FlameMaterials[0]->GetScalarParameterValue(FName(TEXT("Seed")), Again);
	TestEqual(TEXT("one placement always seeds the same"), Again, SeedA);

	// Instanced scenery: the fire stands at the instance, turned with it.
	const FTransform Instance(FRotator(0, 90, 0), FVector(300, 0, 0));
	UAcFireComponent* Placed = UAcFireComponent::Attach(*First, Instance, Profile);
	TestTrue(TEXT("an instance's fire stands on that instance's fuel"),
		Placed->GetRelativeLocation().Equals(Instance.TransformPosition(Profile.Base), .01));

	// The small guardian beacon's thin plume fades out well below an open sky.
	const AcFire::FProfile& BeaconProfile = AcFire::PillarGuardian();
	UAcFireComponent* Beacon = UAcFireComponent::Attach(*Fixture(FVector(1500, 2500, 0)), FTransform::Identity, BeaconProfile);
	if (TestNotNull(TEXT("the guardian beacon attaches"), Beacon) &&
		TestEqual(TEXT("one thin smoke column"), Beacon->SmokeMaterials.Num(), 1))
	{
		float Height = 0.f;
		Beacon->SmokeMaterials[0]->GetScalarParameterValue(FName(TEXT("CardHeight")), Height);
		TestEqual(TEXT("open-sky smoke respects the short plume"), Height, (180.f - 25.f) / .92f, .01f);
		TestEqual(TEXT("scaled fires retain the plume fit"), AcFire::Scaled(BeaconProfile, .5f).SmokeHeightCm, 90.f);
	}
	Fire->DestroyComponent();
	TestTrue(TEXT("destroying the fire removes its pieces"), Fire->Pieces.IsEmpty());
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFireReplaceFlameTest, "Mattekar.Effects.FireReplacesFlame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFireReplaceFlameTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	const AcFire::FProfile& Profile = AcFire::WallTorch();
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Actor);
	Actor->SetRootComponent(Root); Root->RegisterComponent();
	// The owner's flame part, hidden until its owner shows it, with the torch's light beside it.
	UStaticMeshComponent* Flame = NewObject<UStaticMeshComponent>(Actor);
	Flame->SetupAttachment(Root); Flame->SetVisibility(false); Flame->RegisterComponent();
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
	Light->SetupAttachment(Root); Light->SetRelativeLocation(FVector(0, 28, 58)); Light->SetIntensity(50); Light->RegisterComponent();
	auto Fires = [Actor]
	{
		TInlineComponentArray<UAcFireComponent*> Result(Actor);
		return Result;
	};
	auto Tick = [&Fires]
	{
		for (UAcFireComponent* Fire : Fires()) { Fire->TickComponent(.1f, LEVELTICK_All, nullptr); }
	};

	if (!TestTrue(TEXT("the kit stands in for the flame"), UAcFireComponent::ReplaceFlame(*Flame, Profile))) { World->DestroyWorld(false); return false; }
	TestEqual(TEXT("one fire for one flame"), Fires().Num(), 1);
	UAcFireComponent* Fire = Fires()[0];
	TestTrue(TEXT("the fire stands on the torch head"), Fire->GetRelativeLocation().Equals(Profile.Base));
	TestFalse(TEXT("the flame mesh leaves every view"), Flame->bRenderInMainPass || Flame->bRenderInDepthPass);
	Tick();
	TestFalse(TEXT("unshown by its owner, the fire waits"), Fire->IsLit());
	Flame->SetVisibility(true);
	Tick();
	TestTrue(TEXT("shown by its owner, the fire burns"), Fire->IsLit() && Fire->Pieces[0]->IsVisible());
	TestTrue(TEXT("the owner's visibility is left alone"), Flame->GetVisibleFlag());
	TestTrue(TEXT("the fire pulses with the torch's own light"), Fire->PulseLight.Get() == Light);
	Flame->SetVisibility(false);
	Tick();
	TestFalse(TEXT("hidden again, the fire goes out"), Fire->IsLit());
	Fire->DestroyComponent();
	TestTrue(TEXT("without the fire, the flame mesh draws again"), Flame->bRenderInMainPass && Flame->bRenderInDepthPass);

	// An instanced flame (a saved room's torches): one fire per instance, gone with the flame.
	UInstancedStaticMeshComponent* Instanced = NewObject<UInstancedStaticMeshComponent>(Actor);
	Instanced->SetupAttachment(Root); Instanced->RegisterComponent();
	TestFalse(TEXT("nothing to stand in for"), UAcFireComponent::ReplaceFlame(*Instanced, Profile));
	const FTransform Second(FRotator(0, 180, 0), FVector(400, 0, 0));
	Instanced->AddInstances({FTransform::Identity, Second}, false, false);
	TestTrue(TEXT("the kit stands in for every instance"), UAcFireComponent::ReplaceFlame(*Instanced, Profile));
	TArray<UAcFireComponent*> Placed;
	for (UAcFireComponent* Candidate : Fires()) { if (Candidate->StandIn.Get() == Instanced) { Placed.Add(Candidate); } }
	TestEqual(TEXT("one fire per instance"), Placed.Num(), 2);
	TestTrue(TEXT("each at its instance's torch head"), Placed.ContainsByPredicate([&](const UAcFireComponent* Candidate)
		{ return Candidate->GetRelativeLocation().Equals(Second.TransformPosition(Profile.Base), .01); }));
	// A fixture authored larger (the fort's 1.4x torch) burns a fire in proportion, sized by
	// its profile: the cards, embers and smoke ignore a component scale.
	UStaticMeshComponent* Large = NewObject<UStaticMeshComponent>(Actor);
	Large->SetupAttachment(Root); Large->SetRelativeScale3D(FVector(1.4)); Large->RegisterComponent();
	UAcFireComponent::ReplaceFlame(*Large, Profile);
	UAcFireComponent* LargeFire = nullptr;
	for (UAcFireComponent* Candidate : Fires()) { if (Candidate->StandIn.Get() == Large) { LargeFire = Candidate; } }
	if (TestNotNull(TEXT("a scaled flame part gets its fire"), LargeFire))
	{
		TestTrue(TEXT("the fire stands on the scaled torch head"), LargeFire->GetComponentLocation().Equals(
			Large->GetComponentTransform().TransformPosition(Profile.Base), .01));
		TestTrue(TEXT("the fire itself is drawn unscaled"), LargeFire->GetComponentScale().Equals(FVector::OneVector));
		float Width = 0.f;
		LargeFire->FlameMaterials[0]->GetScalarParameterValue(FName(TEXT("Width")), Width);
		TestTrue(TEXT("its profile is the fixture's scale"), FMath::IsNearlyEqual(Width, Profile.Footprint.X * 1.4f, .01f));
	}
	UAcFireComponent::Retire(*Large);

	// A capped profile (the fort brazier under its roof) keeps its embers below the cap even
	// where the ceiling is higher (an empty world: open sky).
	UStaticMeshComponent* Basket = NewObject<UStaticMeshComponent>(Actor);
	Basket->SetupAttachment(Root); Basket->RegisterComponent();
	TestTrue(TEXT("the kit stands in for the basket's flame"), UAcFireComponent::ReplaceFlame(*Basket, AcFire::FortBrazier()));
	int32 Capped = 0;
	for (UAcFireComponent* Candidate : Fires())
	{
		if (Candidate->StandIn.Get() != Basket) { continue; }
		for (UPrimitiveComponent* Piece : Candidate->Pieces)
		{
			UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Piece->GetMaterial(0));
			float Ceiling = 0.f;
			if (Piece->IsA<UInstancedStaticMeshComponent>() && Material &&
				Material->GetScalarParameterValue(FName(TEXT("Ceiling")), Ceiling))
			{
				TestEqual(TEXT("embers live no higher than the profile's cap"), Ceiling, AcFire::FortBrazier().EmberHeightCm);
				++Capped;
			}
		}
	}
	TestEqual(TEXT("both swarms (embers and crackle) are capped"), Capped, 2);
	UAcFireComponent::Retire(*Basket);
	UAcFireComponent::Retire(*Instanced);
	TestTrue(TEXT("an owner tearing its flame down retires its fires at once"), Placed.ContainsByPredicate(
		[](const UAcFireComponent* Candidate) { return IsValid(Candidate) && Candidate->IsRegistered(); }) == false);
	Instanced->DestroyComponent();
	Tick();
	TestTrue(TEXT("the fires go with their flame"), Fires().ContainsByPredicate([](const UAcFireComponent* Candidate)
		{ return IsValid(Candidate); }) == false);
	World->DestroyWorld(false);
	return true;
}

// A 200 cm square floor at its origin, one-sided, facing down at the fire below it.
static UStaticMesh* CreateFireTestFloor()
{
	FAcRuntimeStaticMeshData Data;
	FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
	Section.SurfaceId = 0x08000001u;
	Section.IndexCount = 6;
	for (const FVector2f& Corner : {FVector2f(-100, -100), FVector2f(100, -100), FVector2f(100, 100), FVector2f(-100, 100)})
	{
		FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
		Vertex.Position = FVector3f(Corner.X, Corner.Y, 0.0f);
		Vertex.Normal = FVector3f(0.0f, 0.0f, -1.0f);
		Vertex.Uv = FVector2f(0.0f, 0.0f);
	}
	Data.Indices = {0, 1, 2, 0, 2, 3};
	FString Error;
	return FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, UMaterial::GetDefaultMaterial(MD_Surface), Error);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFireLateCeilingTest, "Mattekar.Effects.FireLateCeiling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #3651: a fire is built before its surroundings, and an authored floor answers the camera only
// once its owner draws it. The smoke must still stop under it.
bool FAcFireLateCeilingTest::RunTest(const FString&)
{
	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UStaticMesh* FloorMesh = CreateFireTestFloor();
	if (!TestNotNull(TEXT("transient floor mesh builds"), FloorMesh)) { return false; }
	const AcFire::FProfile& Profile = AcFire::StoneBrazier();
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Hearth = World->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Hearth);
	Hearth->SetRootComponent(Root); Root->RegisterComponent();
	UAcFireComponent* Fire = UAcFireComponent::Attach(*Root, FTransform::Identity, Profile);
	if (!TestNotNull(TEXT("a fire attaches"), Fire)) { World->DestroyWorld(false); return false; }

	// The floor overhead, built after the fire and not yet drawn: a kit addition's camera body.
	const float Closed = 180.f;
	AActor* Room = World->SpawnActor<AActor>();
	UStaticMeshComponent* Floor = NewObject<UStaticMeshComponent>(Room);
	Room->SetRootComponent(Floor);
	Floor->SetRelativeLocation(Fire->GetComponentLocation() + FVector(0, 0, Closed));
	Floor->SetStaticMesh(FloorMesh);
	AcUtil::PrepareCameraBody(*Floor);
	Floor->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Floor->SetVisibility(false);
	Floor->RegisterComponent();
	auto SmokeHeight = [Fire]
	{
		float Height = 0.f;
		Fire->SmokeMaterials[0]->GetScalarParameterValue(FName(TEXT("CardHeight")), Height);
		return Height;
	};
	auto EmberCeiling = [Fire]
	{
		float Height = 0.f;
		Fire->SwarmMaterials[0]->GetScalarParameterValue(FName(TEXT("Ceiling")), Height);
		return Height;
	};
	auto Tick = [Fire](float Seconds) { Fire->TickComponent(Seconds, LEVELTICK_All, nullptr); };

	Fire->SetLit(true);
	const float Open = Fire->Ceiling;
	TestTrue(TEXT("an undrawn floor does not stop the smoke"), Open > Closed + 50.f);
	TestFalse(TEXT("no haze under an open sky"), Fire->Haze->IsVisible());

	AcUtil::SetDrawnWithCameraBody(*Floor, true);
	Tick(.5f);
	TestEqual(TEXT("a burning fire waits before looking up again"), Fire->Ceiling, Open);
	Tick(.6f);
	TestTrue(TEXT("a burning fire finds the floor drawn after it"), FMath::IsNearlyEqual(Fire->Ceiling, Closed, 1.f));
	// AcFireSmoke draws a card's lower 92 percent: that much of it ends at the floor, not through it.
	TestTrue(TEXT("its smoke fades out at the floor"),
		FMath::IsNearlyEqual(Fire->SmokeBases[0] + SmokeHeight() * .92f, Closed, 1.f));
	TestTrue(TEXT("its embers die under the floor"), FMath::IsNearlyEqual(EmberCeiling(), Closed - 5.f, 1.f));
	TestTrue(TEXT("its smoke pools under the floor"),
		Fire->Haze->IsVisible() && FMath::IsNearlyEqual(Fire->Haze->GetRelativeLocation().Z, Closed - 12.f, 1.f));

	// The floor goes (its owner stops drawing it): relit, the fire looks again at once.
	AcUtil::SetDrawnWithCameraBody(*Floor, false);
	Fire->SetLit(false);
	TestFalse(TEXT("out, the haze goes too"), Fire->Haze->IsVisible());
	Fire->SetLit(true);
	TestEqual(TEXT("relit under nothing, the smoke rises open"), Fire->Ceiling, Open);
	TestFalse(TEXT("relit under nothing, no haze"), Fire->Haze->IsVisible());

	// Drawn while the fire is out: lighting it finds the floor without waiting for a tick.
	Fire->SetLit(false);
	AcUtil::SetDrawnWithCameraBody(*Floor, true);
	Fire->SetLit(true);
	TestTrue(TEXT("lighting looks overhead at once"), FMath::IsNearlyEqual(Fire->Ceiling, Closed, 1.f));
	TestTrue(TEXT("and pools its haze there"), Fire->Haze->IsVisible());

	// #3657: a pot hung over the fire is no ceiling; the smoke rises past it to the floor. Any other
	// body there, a building's or another setup's (a hood), stops it.
	AActor* Tripod = World->SpawnActor<AActor>();
	UStaticMeshComponent* Pot = NewObject<UStaticMeshComponent>(Tripod);
	Tripod->SetRootComponent(Pot);
	Pot->SetRelativeLocation(Fire->GetComponentLocation() + FVector(0, 0, 100));
	Pot->SetStaticMesh(FloorMesh);
	AcUtil::PrepareCameraBody(*Pot);
	Pot->ComponentTags.Add(TEXT("AcSource_0x02000345"));
	Pot->RegisterComponent();
	AcUtil::SetDrawnWithCameraBody(*Pot, true);
	Fire->SetLit(false);
	Fire->SetLit(true);
	TestTrue(TEXT("smoke rises past a pot hung over the fire"), FMath::IsNearlyEqual(Fire->Ceiling, Closed, 1.f));
	// #3665: nor is the stove, whose pot of bread stands in the fire's coals.
	Pot->ComponentTags = {FName(TEXT("AcSource_0x02000351"))};
	Fire->SetLit(false);
	Fire->SetLit(true);
	TestTrue(TEXT("smoke rises past a stove's pot"), FMath::IsNearlyEqual(Fire->Ceiling, Closed, 1.f));
	for (const TCHAR* Other : {TEXT("AcSource_0x01001050"), TEXT("AcSource_0x02000344")})
	{
		Pot->ComponentTags = {FName(Other)};
		Fire->SetLit(false);
		Fire->SetLit(true);
		TestTrue(FString::Printf(TEXT("%s stops it"), Other), FMath::IsNearlyEqual(Fire->Ceiling, 100.f, 1.f));
	}
	AcUtil::SetDrawnWithCameraBody(*Pot, false);

	// A wall torch mounted on a structure (the castle's stair beam) shares an actor with the landing
	// plank just above it: a fixture's fire looks past its own actor, a mounted one does not.
	AActor* Beam = World->SpawnActor<AActor>();
	USceneComponent* BeamRoot = NewObject<USceneComponent>(Beam);
	Beam->SetRootComponent(BeamRoot); BeamRoot->RegisterComponent();
	BeamRoot->SetWorldLocation(FVector(1000, 0, 0));
	const float Landing = 70.f;
	const AcFire::FProfile& Torch = AcFire::WallTorch();
	UStaticMeshComponent* Plank = NewObject<UStaticMeshComponent>(Beam);
	Plank->SetupAttachment(BeamRoot);
	Plank->SetRelativeLocation(Torch.Base + FVector(0, 0, Landing));
	Plank->SetStaticMesh(FloorMesh);
	AcUtil::PrepareCameraBody(*Plank);
	Plank->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Plank->RegisterComponent();
	UAcFireComponent* Fixture = UAcFireComponent::Attach(*BeamRoot, FTransform::Identity, Torch);
	UAcFireComponent* Mounted = UAcFireComponent::Attach(*BeamRoot, FTransform::Identity, Torch, EAcFireCeiling::IncludingOwner);
	if (TestNotNull(TEXT("both torch fires attach"), Fixture) && Mounted)
	{
		Fixture->SetLit(true);
		Mounted->SetLit(true);
		TestEqual(TEXT("a fixture's fire looks past its own actor"), Fixture->Ceiling, Open);
		TestTrue(TEXT("a mounted torch's fire stops under its own structure"), FMath::IsNearlyEqual(Mounted->Ceiling, Landing, 1.f));
		float Height = 0.f;
		Mounted->SmokeMaterials[0]->GetScalarParameterValue(FName(TEXT("CardHeight")), Height);
		TestTrue(TEXT("a low landing still holds the smoke under it"), Mounted->SmokeBases[0] + Height * .92f <= Landing + 1.f);
	}
	World->DestroyWorld(false);
	return true;
}
#endif
