#include "AcFireplaceFireComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcBridgeReaderTypes.h"
#include "AcFireComponent.h"
#include "AcFireKitTestFixture.h"
#include "AcFireLightLook.h"
#include "AcFireProfiles.h"
#include "AcFurnishedChamber.h"
#include "AcFurnishedChamberHearthComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcParticles.h"
#include "AcRetailFlame.h"
#include "AcStaticParticles.h"
#include "AcWorldStreamerHelpers.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLooseFireVariantTest, "Mattekar.Rendering.AuthoredProps.LooseFireVariants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLooseFireVariantTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto PlaceRetailFire = [&](uint32 SetupId, uint32 CellId) -> UAcFireplaceFireComponent*
	{
		AActor* Emitter = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Emitter);
		Emitter->SetRootComponent(Root);
		Root->RegisterComponent();
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Emitter);
		Emitter->AddInstanceComponent(Program);
		Program->SetupAttachment(Root);
		Program->RegisterComponent();
		Program->ParentCellId = CellId;
		UAcFireplaceFireComponent::Attach(*Program, SetupId);
		return Emitter->FindComponentByClass<UAcFireplaceFireComponent>();
	};
	// Retail's other bedless fires (#4566) attach as the game's does: the furnaces' and lava fields' fire and the alcove
	// wall of fire, with the kit's light. The lava chamber's inferno and the ice beacon are set pieces and keep retail.
	for (const uint32 Variant : {AcBurning::FurnaceFire, AcBurning::AlcoveFire, AcBurning::FireWallFire, AcBurning::ColumnFire,
		AcBurning::PlainFire, AcBurning::VatCard})
	{
		if (UAcFireplaceFireComponent* Loose = PlaceRetailFire(Variant, 0x00F1037A); TestNotNull(TEXT("A bedless fire attaches"), Loose))
		{
			TestFalse(TEXT("With the kit's light"), Loose->bKeepsOwnLight);
			TestFalse(TEXT("As the game's fire, not a fire of its own setup's"), Loose->bOwnFire);
		}
	}
	// Indoors with no smith furnace holding it, the furnace fire is the chaos rooms' effect: nothing hosts it, whatever
	// stands near, so retail's stays.
	if (UAcFireplaceFireComponent* Chaos = PlaceRetailFire(AcBurning::FurnaceFire, 0x00620169); TestNotNull(TEXT("The chaos fire attaches"), Chaos))
	{
		TestFalse(TEXT("But nothing hosts it"), Chaos->LoadPresentation());
		TestFalse(TEXT("So it draws no stand-in"), IsValid(Chaos->StandIn));
	}
	// The wall of fire outdoors stands in the volcano's set piece beside the inferno: nothing hosts it there.
	if (UAcFireplaceFireComponent* Outdoor = PlaceRetailFire(AcBurning::FireWallFire, 0x070F0025); TestNotNull(TEXT("An outdoor wall of fire attaches"), Outdoor))
	{
		TestFalse(TEXT("But keeps retail's"), Outdoor->LoadPresentation());
	}
	// Retail's fire card burns only in a stone vat: with none near (the robed statues' hall), nothing hosts it.
	if (UAcFireplaceFireComponent* Card = PlaceRetailFire(AcBurning::VatCard, 0x008603AC); TestNotNull(TEXT("The vat's card attaches"), Card))
	{
		TestFalse(TEXT("But with no vat near it keeps retail's"), Card->LoadPresentation());
	}
	TestNull(TEXT("The inferno keeps retail's"), PlaceRetailFire(0x02000D7F, 0x005E01F7));
	TestNull(TEXT("The ice beacon keeps retail's"), PlaceRetailFire(0x02001312, 0x2BF4000E));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFarFirePacingTest, "Mattekar.Rendering.AuthoredProps.FarFirePacing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFarFirePacingTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	const FVector Tent(1000000, 0, 500);
	UAcFireplaceFireComponent* First = FAcFireKitTestFixture::SpawnGameFire(*World, Tent);
	UAcFireplaceFireComponent* Second = FAcFireKitTestFixture::SpawnGameFire(*World, Tent + FVector(300, 0, 0));
	if (!TestNotNull(TEXT("The first fire attaches"), First) || !TestNotNull(TEXT("The second fire attaches"), Second))
	{
		return false;
	}
	TestFalse(TEXT("With no view to measure from, no fire waits"), First->WaitsItsTurn() || Second->WaitsItsTurn());

	APlayerController* Controller = World->SpawnActor<APlayerController>();
	World->AddController(Controller);
	Controller->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
	Controller->PlayerCameraManager->InitializeFor(Controller);
	const auto LookFrom = [Controller](const FVector& Where)
	{
		FMinimalViewInfo View;
		View.Location = Where;
		Controller->PlayerCameraManager->SetCameraCachePOV(View);
	};
	LookFrom(FVector::ZeroVector);
	const TGuardValue<uint64> NextFrame(GFrameCounter, GFrameCounter + 1);
	TestFalse(TEXT("One far fire is built in a frame"), First->WaitsItsTurn());
	TestTrue(TEXT("The next far one waits"), Second->WaitsItsTurn());
	{
		const TGuardValue<uint64> FrameAfter(GFrameCounter, GFrameCounter + 1);
		TestFalse(TEXT("Its turn comes in a later frame"), Second->WaitsItsTurn());
		LookFrom(Tent);
		TestFalse(TEXT("In view, every fire is built in the frame it is found"), First->WaitsItsTurn() || Second->WaitsItsTurn());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLooseFireTest,
	"Mattekar.Rendering.AuthoredProps.LooseFire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLooseFireTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths()) { Path.TryLoad(); }
	auto SpriteOf = [](const UAcFireplaceFireComponent& Fire) { return Fire.Source->Emitters[1].Component.Get(); };
	// A setup's program on a mesh of its own (the burning A-frame), with one retail sprite.
	auto PlaceOwnFire = [](UWorld& World, const FVector& Where, uint32 SetupId) -> UAcFireplaceFireComponent*
	{
		AActor* Frame = World.SpawnActor<AActor>();
		UStaticMeshComponent* Logs = NewObject<UStaticMeshComponent>(Frame);
		Frame->SetRootComponent(Logs);
		Logs->RegisterComponent();
		Logs->SetWorldLocationAndRotation(Where, FRotator(0, -143, 0));
		UAcStaticParticleComponent* Own = NewObject<UAcStaticParticleComponent>(Frame);
		Frame->AddInstanceComponent(Own);
		Own->SetupAttachment(Logs);
		Own->RegisterComponent();
		UAcParticleComponent* Flames = NewObject<UAcParticleComponent>(Frame);
		Frame->AddInstanceComponent(Flames);
		Flames->SetupAttachment(Own);
		Flames->RegisterComponent();
		Own->Emitters.Add(1).Component = Flames;
		UAcFireplaceFireComponent::Attach(*Own, SetupId);
		return Frame->FindComponentByClass<UAcFireplaceFireComponent>();
	};

	// The burning A-frame (0x020006FA) carries its own fire program: the kit's fire burns on the
	// frame, in its frame, and its sprites give way while it burns. Another setup's program stays.
	TestNull(TEXT("Another setup's own program is untouched"), PlaceOwnFire(*World, FVector(8000, 0, 500), 0x020006FB));
	UAcFireplaceFireComponent* FrameFire = PlaceOwnFire(*World, FVector(8000, 4000, 500), 0x020006FA);
	if (TestNotNull(TEXT("The burning A-frame's fire attaches"), FrameFire) &&
		TestTrue(TEXT("It burns on the frame itself"), FrameFire->LoadPresentation()))
	{
		TestTrue(TEXT("Where it stands"), FrameFire->Host == UAcFireplaceFireComponent::EHost::Loose);
		TestEqual(TEXT("One fire on the frame"), FAcFireKitTestFixture::FiresOn(*FrameFire->StandIn).Num(), 1);
		const FTransform Frame = FrameFire->Source->GetAttachParent()->GetComponentTransform();
		TestTrue(TEXT("In the frame's own frame"), FrameFire->StandIn->GetComponentTransform().Equals(Frame, 1e-3));
		FrameFire->ApplyPresentation(true, true);
		TestTrue(TEXT("Lit, its sprites give way"), SpriteOf(*FrameFire)->bPresentationReplaced);
		if (TestEqual(TEXT("It carries one light"), FrameFire->HearthLights.Num(), 1))
		{
			TestTrue(TEXT("Lit while it burns"), FrameFire->HearthLights[0]->IsVisible());
		}
		FrameFire->ApplyPresentation(true, false);
		TestFalse(TEXT("Out, its sprites come back"), SpriteOf(*FrameFire)->bPresentationReplaced);
	}

	// The small dungeon brazier (#3723) carries its own fire program too: the kit's fire burns in the
	// bowl, in the brazier's frame, with no char and no light of its own; the setup's own light
	// takes the brazier look while it burns. The pedestal brazier is the stone brazier's kit, which
	// burns its own fire: its program is not taken.
	TestNull(TEXT("The pedestal brazier's program is the stone brazier kit's"), PlaceOwnFire(*World, FVector(8000, 7000, 500), 0x02000625));
	for (const uint32 Setup : {AcBurning::SmallBrazier, AcBurning::PedestalBrazier, AcBurning::RatStake})
	{
		// The small brazier has a light of its own; the pedestal brazier brings one over its dish, the
		// rat stake one over its spike.
		const bool bLightless = Setup != AcBurning::SmallBrazier;
		UAcFireplaceFireComponent* BrazierFire = PlaceOwnFire(*World, FVector(8000, 9000, 500), Setup);
		if (TestNotNull(TEXT("The brazier's own fire attaches"), BrazierFire) &&
			TestTrue(TEXT("It burns in the bowl"), BrazierFire->LoadPresentation()))
		{
			TestTrue(TEXT("As a brazier"), BrazierFire->Host == UAcFireplaceFireComponent::EHost::Brazier);
			TestEqual(TEXT("One fire in the bowl"), FAcFireKitTestFixture::FiresOn(*BrazierFire->StandIn).Num(), 1);
			const FTransform Brazier = BrazierFire->Source->GetAttachParent()->GetComponentTransform();
			TestTrue(TEXT("In the brazier's own frame"), BrazierFire->StandIn->GetComponentTransform().Equals(Brazier, 1e-3));
			TestTrue(TEXT("Its retail brazier is drawn"), BrazierFire->IsHostDrawn(*BrazierFire->Fireplace));
			BrazierFire->ApplyPresentation(true, true);
			TestTrue(TEXT("Lit, its sprites give way"), SpriteOf(*BrazierFire)->bPresentationReplaced);
			TestEqual(TEXT("A light of its own only where it has none"), BrazierFire->HearthLights.Num(), bLightless ? 1 : 0);
			TestFalse(TEXT("And chars nothing"), BrazierFire->CharActor.IsValid());
			if (!bLightless) { TestNotNull(TEXT("Its setup light takes the brazier look"), AcFire::FindLightLook(Setup)); }
			BrazierFire->ApplyPresentation(true, false);
			TestFalse(TEXT("Out, its sprites come back"), SpriteOf(*BrazierFire)->bPresentationReplaced);
		}
	}

	// The guardian's fire only takes its sprite while the accepted stepped stone is drawn.
	UAcFireplaceFireComponent* Guardian = PlaceOwnFire(*World, FVector(8000, 12000, 500), AcBurning::PillarGuardian);
	if (TestNotNull(TEXT("the pillar guardian owns its fire"), Guardian) &&
		TestTrue(TEXT("the beacon loads the shared fire kit"), Guardian->LoadPresentation()))
	{
		TestFalse(TEXT("native fallback keeps its original flame"), Guardian->IsHostDrawn(*Guardian->Fireplace));
		UStaticMeshComponent* Stone = NewObject<UStaticMeshComponent>(Guardian->GetOwner());
		Stone->SetupAttachment(Guardian->Fireplace.Get());
		Stone->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,
			TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Guardian/SM_pillar.SM_pillar")));
		Stone->ComponentTags.Add(TEXT("CragstoneAuthored"));
		Stone->RegisterComponent();
		TestTrue(TEXT("saved stepped stone admits the beacon"), Guardian->IsHostDrawn(*Guardian->Fireplace));
		UPointLightComponent* NativeLight = NewObject<UPointLightComponent>(Guardian->GetOwner());
		NativeLight->SetupAttachment(Guardian->Fireplace.Get());
		NativeLight->SetIntensity(123.f);
		NativeLight->RegisterComponent();
		Guardian->ApplyPresentation(true, true);
		TestEqual(TEXT("one fire per pillar guardian"), FAcFireKitTestFixture::FiresOn(*Guardian->StandIn).Num(), 1);
		TestTrue(TEXT("native sprite gives way while the kit burns"), SpriteOf(*Guardian)->bPresentationReplaced);
		TestTrue(TEXT("the fire sits on the front ledge"), FAcFireKitTestFixture::FiresOn(*Guardian->StandIn)[0]->GetComponentLocation().Equals(
			Guardian->Fireplace->GetComponentTransform().TransformPosition(AcFire::PillarGuardian().Base), .01));
		TestTrue(TEXT("the native service remains the only light owner"), Guardian->HearthLights.IsEmpty() && NativeLight->Intensity == 123.f);
		SpriteOf(*Guardian)->Stop();
		Guardian->ApplyPresentation(true, SpriteOf(*Guardian)->IsLit());
		TestFalse(TEXT("the native program can extinguish the beacon"), Guardian->StandIn->IsVisible());
		Stone->SetVisibility(false);
		Guardian->ApplyPresentation(Guardian->IsHostDrawn(*Guardian->Fireplace), true);
		TestFalse(TEXT("Classic stone restores native particle presentation"), SpriteOf(*Guardian)->bPresentationReplaced);
		Guardian->DestroyComponent();
	}

	// The volcano cave's magma pool lies in its fire's frame, molten while the fire burns.
	if (!TestNotNull(TEXT("The magma pool"), LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_magma_pool")))) { return false; }
	AActor* Cave = World->SpawnActor<AActor>();
	UStaticMeshComponent* CaveShell = NewObject<UStaticMeshComponent>(Cave);
	Cave->SetRootComponent(CaveShell);
	CaveShell->RegisterComponent();
	CaveShell->SetWorldLocationAndRotation(FVector(3000, -6000, 700), FRotator(0, 134, 0));
	AActor* Emitter = World->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Emitter);
	Emitter->SetRootComponent(Root);
	Root->RegisterComponent();
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Emitter);
	Emitter->AddInstanceComponent(Program);
	Program->SetupAttachment(Root);
	Program->RegisterComponent();
	UAcFireplaceFireComponent::Attach(*Program, 0x02000485);
	UAcFireplaceFireComponent* PoolFire = Emitter->FindComponentByClass<UAcFireplaceFireComponent>();
	if (!TestNotNull(TEXT("The pool's fire attaches"), PoolFire)) { return false; }
	PoolFire->Host = UAcFireplaceFireComponent::EHost::Pool;
	PoolFire->Fireplace = CaveShell;
	UStaticMeshComponent* PoolBed = NewObject<UStaticMeshComponent>(Emitter);
	PoolBed->RegisterComponent();
	PoolBed->SetWorldTransform(FTransform(FVector(-31, -1362, -520)) * CaveShell->GetComponentTransform());
	PoolFire->StandIn = PoolBed;
	PoolFire->UpdateCoalBed(true, true);
	if (TestNotNull(TEXT("A shown pool lays its magma"), PoolFire->CoalBed.Get()))
	{
		TestTrue(TEXT("In its fire's frame"), PoolFire->CoalBed->GetComponentTransform().Equals(PoolBed->GetComponentTransform(), .01));
		auto Molten = [&]
		{
			return PoolFire->CoalHeat.Num() == 1 ? PoolFire->CoalHeat[0]->K2_GetScalarParameterValue(TEXT("HeatEnabled")) : -1.f;
		};
		TestEqual(TEXT("Molten while the fire burns"), Molten(), 1.f);
		PoolFire->UpdateCoalBed(true, false);
		TestEqual(TEXT("Dull when it goes out"), Molten(), 0.f);
	}

	// A fire the game sets on a crate burns across the crate's whole top, turned with it, and chars
	// the crate while it burns; on a floor it burns where it stands.
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube"));
	if (!TestNotNull(TEXT("A crate to burn"), Cube) ||
		!TestNotNull(TEXT("The char"), Cast<UMaterialInterface>(UAcFireplaceFireComponent::CharMaterialPath().TryLoad()))) { return false; }
	auto PlaceBlock = [&](const FVector& Where, const FVector& Size, float Yaw) -> UStaticMeshComponent*
	{
		AActor* Block = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Block);
		Block->SetRootComponent(Mesh);
		Mesh->SetStaticMesh(Cube);
		Mesh->RegisterComponent();
		Mesh->SetWorldTransform(FTransform(FRotator(0, Yaw, 0), Where, Size / 100.));
		return Mesh;
	};
	const FVector Camp(-9000, 9000, 300);
	UStaticMeshComponent* Floor = PlaceBlock(Camp - FVector(0, 0, 5), FVector(900, 900, 10), 0.f);
	UStaticMeshComponent* Crate = PlaceBlock(Camp + FVector(100, 50, 40), FVector(120, 80, 80), 30.f);
	AActor* CrateFire = World->SpawnActor<AActor>();
	USceneComponent* CrateRoot = NewObject<USceneComponent>(CrateFire);
	CrateFire->SetRootComponent(CrateRoot);
	CrateRoot->RegisterComponent();
	CrateRoot->SetWorldLocation(Camp + FVector(80, 60, 85));
	UAcStaticParticleComponent* CrateProgram = NewObject<UAcStaticParticleComponent>(CrateFire);
	CrateFire->AddInstanceComponent(CrateProgram);
	CrateProgram->SetupAttachment(CrateRoot);
	CrateProgram->RegisterComponent();
	UAcFireplaceFireComponent::Attach(*CrateProgram, 0x02000485);
	UAcFireplaceFireComponent* OnCrate = CrateFire->FindComponentByClass<UAcFireplaceFireComponent>();
	if (!TestNotNull(TEXT("The crate's fire attaches"), OnCrate)) { return false; }
	UMeshComponent* Found = Floor;
	FTransform Bed(FVector::ZeroVector);
	AcFire::FProfile Fitted;
	if (TestTrue(TEXT("It fits the crate it stands on"), OnCrate->FitLooseFire(Found, Bed, Fitted)))
	{
		TestTrue(TEXT("The crate holds the fire"), Found == Crate);
		TestTrue(TEXT("Over the crate's middle, at the fire's height"),
			Bed.GetLocation().Equals(FVector(Crate->Bounds.Origin.X, Crate->Bounds.Origin.Y, Camp.Z + 85), 1.));
		TestEqual(TEXT("Turned with the crate"), Bed.Rotator().Yaw, 30., 1e-3);
		TestEqual(TEXT("Across its top"), Fitted.Footprint.X, 120. * .85, 1e-3);
		TestEqual(TEXT("And its depth"), Fitted.Footprint.Y, 80. * .85, 1e-3);
		TestTrue(TEXT("It chars the crate"), OnCrate->CharActor.Get() == Crate->GetOwner());
	}
	OnCrate->UpdateChar(true);
	UMaterialInstanceDynamic* Charred = Cast<UMaterialInstanceDynamic>(Crate->GetOverlayMaterial());
	if (TestNotNull(TEXT("Burning, the crate is charred"), Charred))
	{
		TestEqual(TEXT("Round the one fire"), Charred->K2_GetScalarParameterValue(TEXT("HookCount")), 1.f);
	}
	TestTrue(TEXT("Its char sorts behind the fire, as a wall's must"), Crate->TranslucencySortPriority < 0);
	TestNull(TEXT("The floor beside it is not"), Floor->GetOverlayMaterial());
	OnCrate->UpdateChar(false);
	TestNull(TEXT("Out, the char is handed back"), Crate->GetOverlayMaterial());
	TestEqual(TEXT("And its sorting"), Crate->TranslucencySortPriority, 0);
	CrateRoot->SetWorldLocation(Camp + FVector(-300, -300, 1));
	Found = Floor;
	TestFalse(TEXT("On the floor it does not fit"), OnCrate->FitLooseFire(Found, Bed, Fitted));
	TestTrue(TEXT("And chars the floor round itself"), OnCrate->CharActor.Get() == Floor->GetOwner());
	TestEqual(TEXT("Seated on the floor"), Bed.GetLocation().Z, Camp.Z, 1.);
	// Set out past the floor's edge (a roof's eave), it steps in until the floor is under it.
	CrateRoot->SetWorldLocation(Camp + FVector(-470, 0, 40));
	Found = Floor;
	OnCrate->FitLooseFire(Found, Bed, Fitted);
	TestTrue(TEXT("Off an edge, it is drawn back onto the floor"),
		Bed.GetLocation().X >= Camp.X - 450. && FMath::IsNearlyEqual(Bed.GetLocation().Z, Camp.Z, 1.));

	// Round the burning tent (building 0x01002294), two of the game's fires on one crate burn one
	// fire across it; two on the floor each burn their own.
	AActor* Tent = World->SpawnActor<AActor>();
	UStaticMeshComponent* TentRoot = NewObject<UStaticMeshComponent>(Tent);
	Tent->SetRootComponent(TentRoot);
	TentRoot->RegisterComponent();
	TentRoot->SetWorldLocation(Camp);
	UAcHoltburgPresentationComponent* TentPresentation = NewObject<UAcHoltburgPresentationComponent>(Tent);
	Tent->AddInstanceComponent(TentPresentation);
	TentPresentation->RegisterComponent();
	AcWorldStreamerPrivate::TagSourceModel(*TentRoot, AcBurning::BuildingSetup);
	auto PlaceTentFire = [&](const FVector& Where) -> UAcFireplaceFireComponent*
	{
		AActor* Emitter = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Emitter);
		Emitter->SetRootComponent(Root);
		Root->RegisterComponent();
		Root->SetWorldLocation(Camp + Where);
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Emitter);
		Emitter->AddInstanceComponent(Program);
		Program->SetupAttachment(Root);
		Program->RegisterComponent();
		UAcFireplaceFireComponent::Attach(*Program, 0x02000485);
		UAcFireplaceFireComponent* Fire = Emitter->FindComponentByClass<UAcFireplaceFireComponent>();
		return Fire && Fire->LoadPresentation() ? Fire : nullptr;
	};
	UAcFireplaceFireComponent* CrateFirst = PlaceTentFire(FVector(80, 60, 85));
	UAcFireplaceFireComponent* CrateSecond = PlaceTentFire(FVector(120, 40, 85));
	if (TestNotNull(TEXT("The tent holds a fire set on its crate"), CrateFirst) &&
		TestNotNull(TEXT("And a second on the same crate"), CrateSecond))
	{
		TestTrue(TEXT("The first burns across the crate"), CrateFirst->bFitted && IsValid(CrateFirst->StandIn) &&
			CrateFirst->Fireplace.Get() == Crate);
		TestTrue(TEXT("The second shares its fire"), CrateSecond->SharedFire.Get() == CrateFirst && !CrateSecond->StandIn);
	}
	UAcFireplaceFireComponent* FloorFirst = PlaceTentFire(FVector(-300, -300, 1));
	UAcFireplaceFireComponent* FloorSecond = PlaceTentFire(FVector(-300, 300, 1));
	if (TestNotNull(TEXT("The tent holds a fire on its floor"), FloorFirst) &&
		TestNotNull(TEXT("And another"), FloorSecond))
	{
		TestTrue(TEXT("Each floor fire burns its own"), IsValid(FloorFirst->StandIn) && IsValid(FloorSecond->StandIn) &&
			!FloorSecond->SharedFire.IsValid());
	}

	// Outdoors (#3703), a fire nothing else holds burns on what it stands on: across a pedestal's
	// top, or seated on the ground, which it does not char. A stove's keeps its sprites.
	const FVector Field(20000, -20000, 1000);
	UStaticMeshComponent* Ground = PlaceBlock(Field - FVector(0, 0, 5), FVector(4000, 4000, 10), 0.f);
	UStaticMeshComponent* Pedestal = PlaceBlock(Field + FVector(0, 0, 100), FVector(80, 80, 200), 15.f);
	UStaticMeshComponent* Stove = PlaceBlock(Field + FVector(-800, 0, 50), FVector(100, 100, 100), 0.f);
	AcWorldStreamerPrivate::TagSourceModel(*Stove, AcBurning::Stove);
	auto PlaceOutdoorFire = [&](const FVector& Where) -> UAcFireplaceFireComponent*
	{
		AActor* Emitter = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Emitter);
		Emitter->SetRootComponent(Root);
		Root->RegisterComponent();
		Root->SetWorldLocation(Field + Where);
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Emitter);
		Emitter->AddInstanceComponent(Program);
		Program->SetupAttachment(Root);
		Program->RegisterComponent();
		UAcFireplaceFireComponent::Attach(*Program, 0x02000485);
		return Emitter->FindComponentByClass<UAcFireplaceFireComponent>();
	};
	UAcFireplaceFireComponent* OnPedestal = PlaceOutdoorFire(FVector(0, 0, 210));
	UAcFireplaceFireComponent* OnGrass = PlaceOutdoorFire(FVector(800, 0, 40));
	UAcFireplaceFireComponent* InStove = PlaceOutdoorFire(FVector(-800, 0, 110));
	if (!TestTrue(TEXT("The outdoor fires attach"), OnPedestal && OnGrass && InStove)) { return false; }
	FTransform OutdoorBed(FVector::ZeroVector);
	Found = OnPedestal->FindOutdoorSupport(Ground, OutdoorBed);
	if (TestTrue(TEXT("A fire on a pedestal stands on it"), Found == Pedestal && !OnPedestal->bOnGround))
	{
		TestTrue(TEXT("And burns across its top"), OnPedestal->FitLooseFire(Found, OutdoorBed, Fitted) && Found == Pedestal);
		TestTrue(TEXT("Charring it"), OnPedestal->CharActor.Get() == Pedestal->GetOwner());
	}
	Found = OnGrass->FindOutdoorSupport(Ground, OutdoorBed);
	if (TestTrue(TEXT("A fire on open ground stands on the ground, though its top is within reach"),
		Found == Ground && OnGrass->bOnGround))
	{
		TestFalse(TEXT("It does not fit the ground"), OnGrass->FitLooseFire(Found, OutdoorBed, Fitted));
		TestEqual(TEXT("Seated on it"), OutdoorBed.GetLocation().Z, Field.Z, 1.);
		TestFalse(TEXT("And chars none of it"), OnGrass->CharActor.IsValid());
	}
	TestNull(TEXT("A fire in a stove keeps its sprites"), InStove->FindOutdoorSupport(Ground, OutdoorBed));

	// The burning dungeon (5860, #3668): retail's own fire setups there burn as the game's fires do, a
	// lit one keeping its own light instead of the kit adding one; elsewhere they are untouched.
	auto PlaceRetailFire = [&](uint32 SetupId, uint32 CellId) -> UAcFireplaceFireComponent*
	{
		AActor* Emitter = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Emitter);
		Emitter->SetRootComponent(Root);
		Root->RegisterComponent();
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Emitter);
		Emitter->AddInstanceComponent(Program);
		Program->SetupAttachment(Root);
		Program->RegisterComponent();
		Program->ParentCellId = CellId;
		UAcFireplaceFireComponent::Attach(*Program, SetupId);
		return Emitter->FindComponentByClass<UAcFireplaceFireComponent>();
	};
	TestNull(TEXT("A flame sheet outside the burning dungeon keeps its sprites"), PlaceRetailFire(0x02001806, 0x58610100));
	TestNull(TEXT("Another setup in the burning dungeon is untouched"), PlaceRetailFire(0x02000994, 0x586002E1));
	if (UAcFireplaceFireComponent* Sheet = PlaceRetailFire(0x02001806, 0x586002E5); TestNotNull(TEXT("A flame sheet there burns the kit's fire"), Sheet))
	{
		TestFalse(TEXT("Unlit by retail, it brings its own light"), Sheet->bKeepsOwnLight);
		TestFalse(TEXT("And is not a fire of its own setup's"), Sheet->bOwnFire);
	}
	if (UAcFireplaceFireComponent* Wall = PlaceRetailFire(0x020017DF, 0x58600114); TestNotNull(TEXT("A fire wall there burns it too"), Wall))
	{
		TestTrue(TEXT("Its own light stays the fire's"), Wall->bKeepsOwnLight);
		Wall->Host = UAcFireplaceFireComponent::EHost::Loose;
		Wall->HostIdentity = AcBurning::BurningDungeon;
		Wall->StandIn = NewObject<UStaticMeshComponent>(Wall->GetOwner());
		Wall->StandIn->RegisterComponent();
		Wall->UpdateHearthLights(true);
		TestTrue(TEXT("So the kit adds none"), Wall->HearthLights.IsEmpty());
	}

	// A flame sheet's blaze engulfs the pile round it: two crates side by side burn as one fire over both,
	// from just under their top, and both char; a crate across the room is no part of it.
	UStaticMesh* CrateMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	auto PlaceCrate = [&](const FVector& Centre) -> AActor*
	{
		AActor* Crate = World->SpawnActor<AActor>();
		UStaticMeshComponent* Box = NewObject<UStaticMeshComponent>(Crate);
		Crate->SetRootComponent(Box);
		Box->SetStaticMesh(CrateMesh);
		Box->RegisterComponent();
		Box->SetWorldLocation(Centre);
		return Crate;
	};
	const FVector PileFloor(20000, 0, 0);
	AActor* Left = PlaceCrate(PileFloor + FVector(-60, 0, 50));
	AActor* Right = PlaceCrate(PileFloor + FVector(60, 0, 50));
	AActor* Far = PlaceCrate(PileFloor + FVector(0, 600, 50));
	if (UAcFireplaceFireComponent* Sheet = PlaceRetailFire(0x02001806, 0x5860031B); TestNotNull(TEXT("The flame sheet attaches"), Sheet))
	{
		Sheet->GetOwner()->SetActorLocation(PileFloor + FVector(0, -80, 0));
		UMeshComponent* Burning = nullptr;
		FTransform PileBed = FTransform::Identity;
		AcFire::FProfile Blaze;
		if (TestTrue(TEXT("It blazes over its pile"), Sheet->FitBlaze(Burning, PileBed, Blaze)))
		{
			TestTrue(TEXT("Over both crates"), Blaze.Footprint.X >= 200.);
			TestEqual(TEXT("From just under the pile's top"), PileBed.GetLocation().Z, PileFloor.Z + 100. - 45., 1.);
			TestTrue(TEXT("Charring both crates"), Sheet->Chars(*Left) && Sheet->Chars(*Right));
			TestFalse(TEXT("But not one across the room"), Sheet->Chars(*Far));
			TestTrue(TEXT("Standing tall enough to read as engulfed"), Blaze.FlameHeight >= 200.f);
			// Its pieces stream with their cells: one come back, or one gone, is a pile to fit again.
			TestTrue(TEXT("Its pile is the one it was fitted to"), Sheet->IsPileCurrent());
			AActor* Late = PlaceCrate(PileFloor + FVector(0, 80, 50));
			TestFalse(TEXT("A crate streamed in beside it changes the pile"), Sheet->IsPileCurrent());
			Late->Destroy();
			TestTrue(TEXT("And streamed out again, it is the fitted pile"), Sheet->IsPileCurrent());
			Right->Destroy();
			TestFalse(TEXT("A crate streamed out of the pile changes it"), Sheet->IsPileCurrent());
		}
	}
	if (UAcFireplaceFireComponent* Lone = PlaceRetailFire(0x02001806, 0x58600322); TestNotNull(TEXT("A lone flame sheet attaches"), Lone))
	{
		Lone->GetOwner()->SetActorLocation(PileFloor + FVector(3000, 0, 0));
		UMeshComponent* Burning = nullptr;
		FTransform LoneBed = FTransform::Identity;
		AcFire::FProfile Blaze;
		if (TestTrue(TEXT("With no pile it still blazes"), Lone->FitBlaze(Burning, LoneBed, Blaze)))
		{
			TestEqual(TEXT("On the floor where it stands"), LoneBed.GetLocation().Z, PileFloor.Z, 1.);
			TestTrue(TEXT("Charring nothing"), Lone->PileActors.IsEmpty());
		}
	}
	if (UAcFireplaceFireComponent* Flat = PlaceRetailFire(0x020005AE, 0x58600197); TestNotNull(TEXT("A flat fire attaches"), Flat))
	{
		UMeshComponent* Burning = nullptr;
		FTransform FlatBed = FTransform::Identity;
		AcFire::FProfile Blaze;
		TestFalse(TEXT("A flat fire is no blaze"), Flat->FitBlaze(Burning, FlatBed, Blaze));
	}
	TestNull(TEXT("Indoors or while its landblock spawns there is no ground"), OnGrass->FindOutdoorSupport(nullptr, OutdoorBed));
	return true;
}
#endif
