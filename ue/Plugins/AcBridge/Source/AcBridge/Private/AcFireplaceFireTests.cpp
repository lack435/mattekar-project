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
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFireplaceFireTest,
	"Mattekar.Rendering.AuthoredProps.FireplaceFire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static TArray<UAcFireComponent*> FiresOn(const USceneComponent& StandIn)
{
	TArray<UAcFireComponent*> Fires;
	for (USceneComponent* Child : StandIn.GetAttachChildren())
	{
		if (UAcFireComponent* Fire = Cast<UAcFireComponent>(Child)) { Fires.Add(Fire); }
	}
	return Fires;
}


// An authored kit standing in for a placed setup, its parts loaded; null where they do not load.
UAcAuthoredPropComponent* FAcFireKitTestFixture::SpawnKit(UWorld& World, uint32 Identity, const FVector& Where,
	const FRotator& Turn)
{
	AActor* Kit = World.SpawnActor<AActor>();
	UStaticMeshComponent* KitSource = NewObject<UStaticMeshComponent>(Kit);
	Kit->SetRootComponent(KitSource);
	KitSource->RegisterComponent();
	KitSource->SetWorldLocationAndRotation(Where, Turn);
	UAcAuthoredPropComponent* Replacement = NewObject<UAcAuthoredPropComponent>(Kit);
	Kit->AddInstanceComponent(Replacement);
	Replacement->RegisterComponent();
	Replacement->Source = KitSource;
	Replacement->Identity = Identity;
	Replacement->PrepareAssets();
	FlushAsyncLoading();
	return Replacement->PrepareAssets() && Replacement->LoadParts() ? Replacement : nullptr;
}

// The game's fire (0x02000485, or another fire setup), with one retail sprite.
UAcFireplaceFireComponent* FAcFireKitTestFixture::SpawnGameFire(UWorld& World, const FVector& Where, uint32 Setup)
{
	AActor* Emitter = World.SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Emitter);
	Emitter->SetRootComponent(Root);
	Root->RegisterComponent();
	Root->SetWorldLocation(Where);
	UAcStaticParticleComponent* KitProgram = NewObject<UAcStaticParticleComponent>(Emitter);
	Emitter->AddInstanceComponent(KitProgram);
	KitProgram->SetupAttachment(Root);
	KitProgram->RegisterComponent();
	UAcParticleComponent* KitSprite = NewObject<UAcParticleComponent>(Emitter);
	Emitter->AddInstanceComponent(KitSprite);
	KitSprite->SetupAttachment(KitProgram);
	KitSprite->RegisterComponent();
	KitProgram->Emitters.Add(1).Component = KitSprite;
	UAcFireplaceFireComponent::Attach(*KitProgram, Setup);
	return Emitter->FindComponentByClass<UAcFireplaceFireComponent>();
}

bool FAcFireplaceFireTest::RunTest(const FString& Parameters)
{
	const UStaticMesh* Embers = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_fireplace_ember"));
	if (!TestNotNull(TEXT("Fireplace embers"), Embers)) { return false; }
	const FBox Bed = Embers->GetBoundingBox();
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Building = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Building);
	Building->SetRootComponent(Source);
	Source->RegisterComponent();
	Source->SetWorldLocationAndRotation(FVector(1000, 2000, 300), FRotator(0, 90, 0));
	UAcAuthoredPropComponent* Fireplace = NewObject<UAcAuthoredPropComponent>(Building);
	Building->AddInstanceComponent(Fireplace);
	Fireplace->RegisterComponent();
	Fireplace->Source = Source;
	Fireplace->Identity = 0x01000A2F;
	// LoadParts only resolves what is already loaded; preparing loads every part it names.
	Fireplace->PrepareAssets();
	FlushAsyncLoading();
	TestTrue(TEXT("The fireplace's assets resolve"), Fireplace->PrepareAssets());
	TestTrue(TEXT("The fireplace loads"), Fireplace->LoadParts());
	auto OnTheBed = [&](const UAcFireComponent& Fire)
	{
		// Measured against the embers themselves, not the profile it was placed from.
		const FVector Local = Source->GetComponentTransform().InverseTransformPosition(Fire.GetComponentLocation());
		return Local.X > Bed.Min.X && Local.X < Bed.Max.X && Local.Y > Bed.Min.Y && Local.Y < Bed.Max.Y &&
			FMath::Abs(Local.Z - Bed.Max.Z) < 2.;
	};

	// Unlit by the game, the fireplace smoulders on its bed.
	TArray<UAcFireComponent*> HearthFire;
	if (TestNotNull(TEXT("The fireplace smoulders"), Fireplace->HearthFire.Get()))
	{
		HearthFire = FiresOn(*Fireplace->HearthFire);
		if (TestEqual(TEXT("One smoulder"), HearthFire.Num(), 1))
		{
			TestTrue(TEXT("The smoulder lies on the bed"), OnTheBed(*HearthFire[0]));
		}
	}

	// The game's fire in its mouth finds it and burns the kit's fire on the same bed.
	AActor* Mouth = World->SpawnActor<AActor>();
	USceneComponent* MouthRoot = NewObject<USceneComponent>(Mouth);
	Mouth->SetRootComponent(MouthRoot);
	MouthRoot->RegisterComponent();
	MouthRoot->SetWorldLocation(Source->GetComponentTransform().TransformPosition(FVector(-75, 0, -95)));
	UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Mouth);
	Mouth->AddInstanceComponent(Program);
	Program->SetupAttachment(MouthRoot);
	Program->RegisterComponent();
	UAcFireplaceFireComponent::Attach(*Program, 0x02000484);
	TestNull(TEXT("Another setup is untouched"), Mouth->FindComponentByClass<UAcFireplaceFireComponent>());
	UAcFireplaceFireComponent::Attach(*Program, 0x02000485);
	UAcFireplaceFireComponent* Fire = Mouth->FindComponentByClass<UAcFireplaceFireComponent>();
	if (!TestNotNull(TEXT("The fireplace's fire attaches"), Fire)) { return false; }
	TArray<UAcFireComponent*> Burning;
	if (TestTrue(TEXT("It finds its fireplace"), Fire->LoadPresentation()))
	{
		Burning = FiresOn(*Fire->StandIn);
		if (TestEqual(TEXT("One fire"), Burning.Num(), 1))
		{
			TestTrue(TEXT("The fire burns on the bed"), OnTheBed(*Burning[0]));
		}
	}
	// A fire that has gone out shows no kit fire, hands its fading sprite back and lets the
	// fireplace smoulder.
	UAcParticleComponent* Sprite = NewObject<UAcParticleComponent>(Mouth);
	Mouth->AddInstanceComponent(Sprite);
	Sprite->SetupAttachment(Program);
	Sprite->RegisterComponent();
	Sprite->SetScheduleDark(true);
	Sprite->SetPresentationReplaced(true);
	Program->Emitters.Add(1).Component = Sprite;
	Fireplace->bApplied = true;
	Fireplace->Parts[0]->SetVisibility(true);
	UAcAuthoredPropComponent::SetFireplaceBurning(*Source, *Fire, true);
	Fire->UpdatePresentation(true);
	TestFalse(TEXT("A fire gone out shows no kit fire"), Fire->StandIn->IsVisible());
	TestFalse(TEXT("A fire gone out hands its sprite back"), Sprite->bPresentationReplaced);
	TestFalse(TEXT("A fire gone out lets the fireplace smoulder"), Fireplace->IsFireplaceBurning());
	UAcAuthoredPropComponent::SetFireplaceBurning(*Source, *Fire, true);
	TestTrue(TEXT("A burning fire sends the smoulder out"), Fireplace->IsFireplaceBurning());

	// Removing the fire hands the bed back to the smoulder and retires the fire.
	Fire->DestroyComponent();
	TestFalse(TEXT("The smoulder returns"), Fireplace->IsFireplaceBurning());
	for (const UAcFireComponent* Retired : Burning)
	{
		TestFalse(TEXT("Removing the fire retires it"), IsValid(Retired) && Retired->IsRegistered());
	}
	Fireplace->ClearParts();
	TestNull(TEXT("Clearing the parts drops the smoulder"), Fireplace->HearthFire.Get());

	// The swamp hearth burns a coal fire of its own on the same-shaped bed.
	const UStaticMesh* SwampEmbers = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_swamp_fireplace_ember"));
	if (!TestNotNull(TEXT("Swamp embers"), SwampEmbers)) { return false; }
	AActor* Dungeon = World->SpawnActor<AActor>();
	UStaticMeshComponent* SwampSource = NewObject<UStaticMeshComponent>(Dungeon);
	Dungeon->SetRootComponent(SwampSource);
	SwampSource->RegisterComponent();
	SwampSource->SetWorldLocation(FVector(-500, 300, 155));
	UAcAuthoredPropComponent* SwampHearth = NewObject<UAcAuthoredPropComponent>(Dungeon);
	Dungeon->AddInstanceComponent(SwampHearth);
	SwampHearth->RegisterComponent();
	SwampHearth->Source = SwampSource;
	SwampHearth->Identity = 0x02000344;
	SwampHearth->PrepareAssets();
	FlushAsyncLoading();
	TestTrue(TEXT("The swamp hearth's assets resolve"), SwampHearth->PrepareAssets());
	TestTrue(TEXT("The swamp hearth loads"), SwampHearth->LoadParts());
	if (TestNotNull(TEXT("The swamp hearth has its fire"), SwampHearth->HearthFire.Get()))
	{
		const TArray<UAcFireComponent*> Coals = FiresOn(*SwampHearth->HearthFire);
		const FBox SwampBed = SwampEmbers->GetBoundingBox();
		const FVector Local = Coals.Num() == 1 ?
			SwampSource->GetComponentTransform().InverseTransformPosition(Coals[0]->GetComponentLocation()) : FVector::ZeroVector;
		TestTrue(TEXT("Its coal fire lies on its embers"), Coals.Num() == 1 &&
			Local.X > SwampBed.Min.X && Local.X < SwampBed.Max.X && Local.Y > SwampBed.Min.Y && Local.Y < SwampBed.Max.Y &&
			FMath::Abs(Local.Z - SwampBed.Max.Z) < 2.);
		SwampHearth->ClearParts();
		for (const UAcFireComponent* Retired : Coals)
		{
			TestFalse(TEXT("Clearing the swamp hearth retires its fire"), IsValid(Retired) && Retired->IsRegistered());
		}
	}
	for (const UAcFireComponent* Retired : HearthFire)
	{
		TestFalse(TEXT("Clearing the parts retires the smoulder"), IsValid(Retired) && Retired->IsRegistered());
	}

	// An oven's fire lays the coal bed in the oven cell's frame; its coals glow only while it burns.
	if (!TestNotNull(TEXT("The oven's coal bed"), LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/DryreachCottage/SM_oven_coal_bed")))) { return false; }
	AActor* Cottage = World->SpawnActor<AActor>();
	UStaticMeshComponent* OvenShell = NewObject<UStaticMeshComponent>(Cottage);
	Cottage->SetRootComponent(OvenShell);
	OvenShell->RegisterComponent();
	OvenShell->SetWorldLocationAndRotation(FVector(-2000, 400, 900), FRotator(0, 198, 0));
	AActor* OvenMouth = World->SpawnActor<AActor>();
	USceneComponent* OvenRoot = NewObject<USceneComponent>(OvenMouth);
	OvenMouth->SetRootComponent(OvenRoot);
	OvenRoot->RegisterComponent();
	UAcStaticParticleComponent* OvenProgram = NewObject<UAcStaticParticleComponent>(OvenMouth);
	OvenMouth->AddInstanceComponent(OvenProgram);
	OvenProgram->SetupAttachment(OvenRoot);
	OvenProgram->RegisterComponent();
	UAcFireplaceFireComponent::Attach(*OvenProgram, 0x02000485);
	UAcFireplaceFireComponent* OvenFire = OvenMouth->FindComponentByClass<UAcFireplaceFireComponent>();
	if (!TestNotNull(TEXT("The oven's fire attaches"), OvenFire)) { return false; }
	OvenFire->Host = UAcFireplaceFireComponent::EHost::Oven;
	OvenFire->Fireplace = OvenShell;
	OvenFire->UpdateCoalBed(true, true);
	UStaticMeshComponent* CoalBed = OvenFire->CoalBed;
	if (!TestNotNull(TEXT("A shown oven lays its coal bed"), CoalBed)) { return false; }
	TestTrue(TEXT("The bed lies in the oven's frame"),
		CoalBed->GetComponentTransform().Equals(OvenShell->GetComponentTransform(), 0.01));
	auto Heat = [&]
	{
		return OvenFire->CoalHeat.Num() == 2 ? OvenFire->CoalHeat[1]->K2_GetScalarParameterValue(TEXT("HeatEnabled")) : -1.f;
	};
	TestEqual(TEXT("Its coals glow while the fire burns"), Heat(), 1.f);
	OvenFire->UpdateCoalBed(true, false);
	TestEqual(TEXT("They go cold when it goes out"), Heat(), 0.f);
	TestTrue(TEXT("A cold bed still shows"), CoalBed->IsVisible());
	OvenFire->UpdateCoalBed(false, false);
	TestFalse(TEXT("Classic art hides the bed"), CoalBed->IsVisible());

	// Retail's own fire pieces in the oven give way while the kit's fire burns, and get back only
	// what the fire hid.
	AActor* RetailFire = World->SpawnActor<AActor>();
	UStaticMeshComponent* RetailBed = NewObject<UStaticMeshComponent>(RetailFire);
	RetailFire->SetRootComponent(RetailBed);
	RetailBed->RegisterComponent();
	UPointLightComponent* RetailLight = NewObject<UPointLightComponent>(RetailFire);
	RetailFire->AddInstanceComponent(RetailLight);
	RetailLight->SetupAttachment(RetailBed);
	RetailLight->RegisterComponent();
	UStaticMeshComponent* Unshown = NewObject<UStaticMeshComponent>(RetailFire);
	RetailFire->AddInstanceComponent(Unshown);
	Unshown->SetupAttachment(RetailBed);
	Unshown->RegisterComponent();
	Unshown->SetVisibility(false);
	UAcParticleComponent* RetailSprite = NewObject<UAcParticleComponent>(RetailFire);
	RetailFire->AddInstanceComponent(RetailSprite);
	RetailSprite->SetupAttachment(RetailBed);
	RetailSprite->RegisterComponent();
	OvenFire->FireStandIns.Add(RetailFire);
	OvenFire->UpdateFireStandIns(true);
	TestFalse(TEXT("Its fire bed gives way"), RetailBed->IsVisible());
	TestFalse(TEXT("Its light gives way"), RetailLight->IsVisible());
	TestTrue(TEXT("Its sprites give way"), RetailSprite->bPresentationReplaced);
	OvenFire->UpdateFireStandIns(false);
	TestTrue(TEXT("A fire gone out hands its bed back"), RetailBed->IsVisible());
	TestTrue(TEXT("And its light"), RetailLight->IsVisible());
	TestFalse(TEXT("And its sprites"), RetailSprite->bPresentationReplaced);
	TestFalse(TEXT("What the fire never hid stays as it was"), Unshown->IsVisible());
	OvenFire->DestroyComponent();
	TestFalse(TEXT("Removing the fire takes its bed"), IsValid(CoalBed) && CoalBed->IsRegistered());

	// A kit may hold the game's fire as its own (#3657). A log stack lit at its origin burns the
	// kit's log fire there, turned with the stack, with a hearth light while it burns.
	auto PlaceKit = [&](uint32 Identity, const FVector& Where, const FRotator& Turn)
	{
		return FAcFireKitTestFixture::SpawnKit(*World, Identity, Where, Turn);
	};
	auto PlaceFire = [&](const FVector& Where) { return FAcFireKitTestFixture::SpawnGameFire(*World, Where); };
	auto SpriteOf = [](const UAcFireplaceFireComponent& Fire) { return Fire.Source->Emitters[1].Component.Get(); };
	auto ShowKit = [](UAcAuthoredPropComponent& Kit, bool bShown)
	{
		Kit.bApplied = bShown;
		Kit.Parts[0]->SetVisibility(bShown);
	};
	const FVector Stack(4000, -3000, 500);
	UAcAuthoredPropComponent* Logs = PlaceKit(0x0200010A, Stack, FRotator(0, 37, 0));
	if (!TestNotNull(TEXT("The log stack loads"), Logs)) { return false; }
	UAcFireplaceFireComponent* Beside = PlaceFire(Stack + FVector(150, 0, 0));
	if (TestNotNull(TEXT("A fire beside the stack attaches"), Beside))
	{
		TestFalse(TEXT("A stack 1.5 m away does not take a fire"), Beside->LoadPresentation());
	}
	UAcFireplaceFireComponent* LogFire = PlaceFire(Stack);
	if (!TestNotNull(TEXT("The stack's fire attaches"), LogFire)) { return false; }
	if (TestTrue(TEXT("The stack holds the fire at its origin"), LogFire->LoadPresentation()))
	{
		TestTrue(TEXT("As a kit host"), LogFire->Host == UAcFireplaceFireComponent::EHost::Kit);
		TestEqual(TEXT("One fire on the logs"), FiresOn(*LogFire->StandIn).Num(), 1);
		TestTrue(TEXT("In the stack's own frame"),
			LogFire->StandIn->GetComponentTransform().Equals(Logs->Source->GetComponentTransform(), 1e-3));
		// Only a stack drawn Remastered takes the fire from its sprite.
		const UMeshComponent& Shown = *LogFire->Fireplace;
		ShowKit(*Logs, false);
		TestFalse(TEXT("A Classic stack keeps the retail sprite"), LogFire->IsHostDrawn(Shown));
		ShowKit(*Logs, true);
		TestTrue(TEXT("A Remastered stack is drawn"), LogFire->IsHostDrawn(Shown));
		// Lit, the kit's fire burns with its light and the sprite gives way; out, both hand back.
		LogFire->ApplyPresentation(true, true);
		TestTrue(TEXT("The log fire burns"), LogFire->StandIn->IsVisible());
		TestTrue(TEXT("The sprite gives way to it"), SpriteOf(*LogFire)->bPresentationReplaced);
		if (TestEqual(TEXT("A log fire carries its light"), LogFire->HearthLights.Num(), 1))
		{
			TestTrue(TEXT("Lit while it burns"), LogFire->HearthLights[0]->IsVisible());
		}
		LogFire->ApplyPresentation(true, false);
		TestFalse(TEXT("A fire gone out shows no log fire"), LogFire->StandIn->IsVisible());
		TestFalse(TEXT("And hands its sprite back"), SpriteOf(*LogFire)->bPresentationReplaced);
		TestFalse(TEXT("Its light goes out with it"), LogFire->HearthLights[0]->IsVisible());
	}

	// The stone brazier burns its own kit fire: the game's fire in its bowl stands no fire of its
	// own, and only gives its sprite way.
	const FVector Bowl(-4000, 3000, 500);
	UAcAuthoredPropComponent* Brazier = PlaceKit(0x02000285, Bowl, FRotator::ZeroRotator);
	if (TestNotNull(TEXT("The brazier loads"), Brazier))
	{
		UAcFireplaceFireComponent* BrazierFire = PlaceFire(Bowl + FVector(0, 0, 220));
		if (TestNotNull(TEXT("The brazier's fire attaches"), BrazierFire) &&
			TestTrue(TEXT("The brazier holds the fire in its bowl"), BrazierFire->LoadPresentation()))
		{
			TestNull(TEXT("It stands no fire of its own"), BrazierFire->StandIn.Get());
			TestTrue(TEXT("Yet it presents there"), BrazierFire->HasPresentation());
			ShowKit(*Brazier, true);
			TestTrue(TEXT("A Remastered brazier is drawn"), BrazierFire->IsHostDrawn(*BrazierFire->Fireplace));
			BrazierFire->ApplyPresentation(true, true);
			TestTrue(TEXT("Lit, its sprite gives way to the brazier's own fire"), SpriteOf(*BrazierFire)->bPresentationReplaced);
			TestTrue(TEXT("Without lights of its own"), BrazierFire->HearthLights.IsEmpty());
			BrazierFire->ApplyPresentation(true, false);
			TestFalse(TEXT("Out, the sprite comes back"), SpriteOf(*BrazierFire)->bPresentationReplaced);
		}
	}

	// The bare setup on the brazier's model (0x02000104, #3668) has no light: the game's fire in its
	// bowl is its fire. The kit burns one fire while that one is lit, and none once it goes out.
	const FVector BareBowl(-4000, 6000, 500);
	UAcAuthoredPropComponent* Bare = PlaceKit(0x02000104, BareBowl, FRotator(0, 45, 0));
	if (TestNotNull(TEXT("The bare brazier takes the stone brazier kit"), Bare))
	{
		UAcFireplaceFireComponent* BareFire = PlaceFire(BareBowl + FVector(0, 0, 227));
		if (TestNotNull(TEXT("The bare brazier's game fire attaches"), BareFire) &&
			TestTrue(TEXT("The bare brazier holds it"), BareFire->LoadPresentation()))
		{
			TestNull(TEXT("The game's fire stands no fire of its own there"), BareFire->StandIn.Get());
			ShowKit(*Bare, true);
			Bare->UpdateStoneBrazier(true, true);
			TestTrue(TEXT("Unlit by the game, the bare brazier burns nothing"),
				Bare->Fires.IsEmpty() || !Bare->Fires[0]->IsLit());
			BareFire->ApplyPresentation(true, true);
			Bare->UpdateStoneBrazier(true, true);
			TestTrue(TEXT("Lit, the game's sprite gives way"), SpriteOf(*BareFire)->bPresentationReplaced);
			TestEqual(TEXT("And the kit burns exactly one fire in the bowl"), Bare->Fires.Num(), 1);
			TestTrue(TEXT("Which burns"), Bare->Fires.Num() == 1 && Bare->Fires[0]->IsLit());
			BareFire->ApplyPresentation(true, false);
			Bare->UpdateStoneBrazier(true, true);
			TestFalse(TEXT("Out, the sprite comes back"), SpriteOf(*BareFire)->bPresentationReplaced);
			TestTrue(TEXT("And the kit's fire goes out with it"), Bare->Fires.Num() == 1 && !Bare->Fires[0]->IsLit());
			BareFire->ApplyPresentation(true, true);
			BareFire->DestroyComponent();
			Bare->UpdateStoneBrazier(true, true);
			TestTrue(TEXT("A game fire that goes away puts the kit's fire out"), Bare->Fires.Num() == 1 && !Bare->Fires[0]->IsLit());
		}
	}

	// The stone fire ring holds the game's fire over its centre, up to half a metre up, and burns
	// the kit's fire on its heap in the ring's own frame.
	const FVector Ring(0, 6000, 500);
	UAcAuthoredPropComponent* FireRing = PlaceKit(0x02000354, Ring, FRotator(0, -20, 0));
	if (TestNotNull(TEXT("The fire ring loads"), FireRing))
	{
		UAcFireplaceFireComponent* RingFire = PlaceFire(Ring + FVector(0, 0, 50));
		if (TestNotNull(TEXT("The ring's fire attaches"), RingFire) &&
			TestTrue(TEXT("The ring holds the fire over its centre"), RingFire->LoadPresentation()))
		{
			TestEqual(TEXT("One fire on the ring's heap"), FiresOn(*RingFire->StandIn).Num(), 1);
			TestTrue(TEXT("In the ring's own frame"),
				RingFire->StandIn->GetComponentTransform().Equals(FireRing->Source->GetComponentTransform(), 1e-3));
			// The flat fire some rings hold (0x020005AE, the 0567 huts) gives way to the ring's kit
			// fire while it burns, as it does in an oven.
			AActor* FlatFire = World->SpawnActor<AActor>();
			UStaticMeshComponent* FlatBed = NewObject<UStaticMeshComponent>(FlatFire);
			FlatFire->SetRootComponent(FlatBed);
			FlatBed->RegisterComponent();
			UPointLightComponent* FlatLight = NewObject<UPointLightComponent>(FlatFire);
			FlatFire->AddInstanceComponent(FlatLight);
			FlatLight->SetupAttachment(FlatBed);
			FlatLight->RegisterComponent();
			RingFire->FireStandIns.Add(FlatFire);
			RingFire->ApplyPresentation(true, true);
			TestFalse(TEXT("The ring's flat retail fire gives way while the kit's fire burns"), FlatLight->IsVisible());
			RingFire->ApplyPresentation(true, false);
			TestTrue(TEXT("And comes back when it goes out"), FlatLight->IsVisible());
		}
		// The cooking tripod and pot that usually stand over it are the kit's too; they hold no fire.
		UAcAuthoredPropComponent* Tripod = PlaceKit(0x02000345, Ring, FRotator(0, -20, 0));
		if (TestNotNull(TEXT("The cooking tripod over the ring loads"), Tripod))
		{
			TestEqual(TEXT("Its poles and lashing, and what hangs: rope and sling, rings, lip, kettle and stew"), Tripod->Parts.Num(), 7);
			uint32 Identity = 0;
			UAcAuthoredPropComponent::FindFireHostNear(*RingFire->Source, Identity);
			TestEqual(TEXT("The ring, not the tripod, holds the fire"), Identity, 0x02000354u);
			// A kettle that streams in after the ring's fire burns is found on the next look: the
			// fire is let go, and built again under it.
			if (IsValid(RingFire->StandIn))
			{
				RingFire->RecheckUnderPot(2.5f);
				TestNull(TEXT("A kettle hung after the fire lit lets the ring's fire go"), RingFire->StandIn.Get());
				TestTrue(TEXT("And it burns again under the kettle"), RingFire->LoadPresentation() && RingFire->bUnderPot);
			}
			// Under its pot the ring's fire burns low, its flame volume under the pot's belly, and the
			// ring's own light, retail's a hand under the pot, sits down in the coals.
			RingFire->DestroyComponent();
			UPointLightComponent* RingLight = NewObject<UPointLightComponent>(FireRing->GetOwner());
			RingLight->SetupAttachment(FireRing->Source);
			RingLight->RegisterComponent();
			RingLight->SetWorldLocation(Ring + FVector(0, 0, 63));
			const FVector RetailLightPoint = RingLight->GetRelativeLocation();
			UAcFireplaceFireComponent* PotFire = PlaceFire(Ring + FVector(0, 0, 50));
			if (TestNotNull(TEXT("A fire under the pot attaches"), PotFire) &&
				TestTrue(TEXT("The ring holds it"), PotFire->LoadPresentation()))
			{
				// The flame volume is the fire's box: its top stays under the kettle's point, 70 cm up.
				const TArray<UAcFireComponent*> Fires = FiresOn(*PotFire->StandIn);
				double Top = TNumericLimits<double>::Max();
				if (Fires.Num() == 1)
				{
					for (USceneComponent* Piece : Fires[0]->GetAttachChildren())
					{
						const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Piece);
						if (Mesh && Mesh->GetStaticMesh() && Mesh->GetStaticMesh()->GetName() == TEXT("Cube"))
						{
							Top = Mesh->Bounds.GetBox().Max.Z - Ring.Z;
						}
					}
				}
				TestTrue(TEXT("Its flame volume stays under the kettle"), Top < 70.);
				TestEqual(TEXT("The ring's light glows from its coals"), RingLight->GetComponentLocation().Z - Ring.Z, 20., .1);
				PotFire->ReleaseHost();
				TestTrue(TEXT("And goes back to retail's point when the fire lets the ring go"),
					RingLight->GetRelativeLocation().Equals(RetailLightPoint, .1));
			}
		}
	}
	return true;
}

// A stone vat standing in a 0364 hearth's bed holds the hearth's lights in its stone (#4779): while the hearth holds its
// fire the vat casts no shadow, and it gets its shadow back when the fire lets the hearth go.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHearthVatShadowTest,
	"Mattekar.Rendering.AuthoredProps.HearthVatShadow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHearthVatShadowTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto PlaceKit = [&](uint32 Identity, const FVector& Where, const FRotator& Turn)
	{
		return FAcFireKitTestFixture::SpawnKit(*World, Identity, Where, Turn);
	};
	auto PlaceFire = [&](const FVector& Where) { return FAcFireKitTestFixture::SpawnGameFire(*World, Where); };
	const FVector Hearth(8000, -6000, 500);
	UAcAuthoredPropComponent* Vat = PlaceKit(0x0200043C, Hearth + FVector(10, -15, 0), FRotator(0, -95, 0));
	if (TestNotNull(TEXT("The stone vat loads"), Vat) && TestTrue(TEXT("With parts"), !Vat->Parts.IsEmpty()))
	{
		auto VatShadows = [&] { return Vat->Parts.ContainsByPredicate([](const UStaticMeshComponent* Part) { return Part->CastShadow; }); };
		TestTrue(TEXT("A vat casts its shadow"), VatShadows());
		auto HoldHearth = [&](const FVector& Bed)
		{
			UAcFireplaceFireComponent* Fire = PlaceFire(Bed);
			if (!Fire) { return Fire; }
			Fire->Host = UAcFireplaceFireComponent::EHost::Hearth;
			Fire->StandIn = NewObject<UStaticMeshComponent>(Fire->GetOwner());
			Fire->StandIn->RegisterComponent();
			Fire->StandIn->SetWorldLocation(Bed);
			return Fire;
		};
		UAcFireplaceFireComponent* Far = HoldHearth(Hearth + FVector(0, 300, 0));
		if (TestNotNull(TEXT("A hearth 3 m off holds its fire"), Far))
		{
			Far->RecheckHearthVat(2.5f);
			TestFalse(TEXT("A vat outside its bed is not the hearth's"), Far->HearthVat.IsValid());
			TestTrue(TEXT("And keeps its shadow"), VatShadows());
			Far->DestroyComponent();
		}
		UAcFireplaceFireComponent* VatHearth = HoldHearth(Hearth);
		if (TestNotNull(TEXT("The hearth holds its fire"), VatHearth))
		{
			VatHearth->RecheckHearthVat(2.5f);
			TestTrue(TEXT("It finds the vat in its bed"), VatHearth->HearthVat.Get() == Vat->Source.Get());
			TestFalse(TEXT("Which casts no shadow while the hearth holds its fire"), VatShadows());
			// Parts the vat draws again (a rendition swap) are kept shadowless on the next tick.
			Vat->Parts[0]->SetCastShadow(true);
			VatHearth->RecheckHearthVat(.1f);
			TestFalse(TEXT("A part drawn again loses its shadow too"), VatShadows());
			VatHearth->ReleaseHost();
			TestTrue(TEXT("Let go, the vat casts its shadow again"), VatShadows());
			TestFalse(TEXT("And the fire forgets it"), VatHearth->HearthVat.IsValid());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCookingStoveFireTest,
	"Mattekar.Rendering.AuthoredProps.CookingStoveFire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCookingStoveFireTest::RunTest(const FString& Parameters)
{
	// #3665: the cooking stove holds the game's fire in its pit beside the pot and burns the kit's
	// coal fire round it; retail's flat fire in the oven it stands in gives way while it burns.
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths()) { Path.TryLoad(); }
	const FVector StovePit(0, 9000, 500);
	UAcAuthoredPropComponent* Stove = FAcFireKitTestFixture::SpawnKit(*World, 0x02000351, StovePit, FRotator(0, 115, 0));
	if (!TestNotNull(TEXT("The stove loads"), Stove)) { return false; }
	UAcFireplaceFireComponent* StoveFire = FAcFireKitTestFixture::SpawnGameFire(*World, StovePit + FVector(0, 26, 0));
	if (!TestNotNull(TEXT("The stove's fire attaches"), StoveFire) ||
		!TestTrue(TEXT("The stove holds the fire in its pit"), StoveFire->LoadPresentation()))
	{
		return false;
	}
	TestEqual(TEXT("One coal fire round the pot"), FiresOn(*StoveFire->StandIn).Num(), 1);
	AActor* FlatFire = World->SpawnActor<AActor>();
	UStaticMeshComponent* FlatBed = NewObject<UStaticMeshComponent>(FlatFire);
	FlatFire->SetRootComponent(FlatBed);
	FlatBed->RegisterComponent();
	UPointLightComponent* FlatLight = NewObject<UPointLightComponent>(FlatFire);
	FlatFire->AddInstanceComponent(FlatLight);
	FlatLight->SetupAttachment(FlatBed);
	FlatLight->RegisterComponent();
	StoveFire->FireStandIns.Add(FlatFire);
	StoveFire->ApplyPresentation(true, true);
	TestFalse(TEXT("The oven's flat retail fire gives way while the stove's fire burns"), FlatLight->IsVisible());
	StoveFire->ApplyPresentation(true, false);
	TestTrue(TEXT("And comes back when it goes out"), FlatLight->IsVisible());
	return true;
}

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
		TestEqual(TEXT("One fire on the frame"), FiresOn(*FrameFire->StandIn).Num(), 1);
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
			TestEqual(TEXT("One fire in the bowl"), FiresOn(*BrazierFire->StandIn).Num(), 1);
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
			TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/GuardianPillars/SM_guardian.SM_guardian")));
		Stone->ComponentTags.Add(TEXT("CragstoneAuthored"));
		Stone->RegisterComponent();
		TestTrue(TEXT("saved stepped stone admits the beacon"), Guardian->IsHostDrawn(*Guardian->Fireplace));
		UPointLightComponent* NativeLight = NewObject<UPointLightComponent>(Guardian->GetOwner());
		NativeLight->SetupAttachment(Guardian->Fireplace.Get());
		NativeLight->SetIntensity(123.f);
		NativeLight->RegisterComponent();
		Guardian->ApplyPresentation(true, true);
		TestEqual(TEXT("one fire per pillar guardian"), FiresOn(*Guardian->StandIn).Num(), 1);
		TestTrue(TEXT("native sprite gives way while the kit burns"), SpriteOf(*Guardian)->bPresentationReplaced);
		TestTrue(TEXT("the fire sits on the front ledge"), FiresOn(*Guardian->StandIn)[0]->GetComponentLocation().Equals(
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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFixtureFireTest,
	"Mattekar.Rendering.AuthoredProps.DungeonFixtureFire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFixtureFireTest::RunTest(const FString& Parameters)
{
	// #3668: the game's fire set on a retail dungeon fixture's top burns the kit's fire there.
	const FTransform Column(FRotator(0, 37, 0), FVector(1000, -2000, 300));
	FTransform Bed = FTransform::Identity;
	const FVector OnTop = Column.TransformPosition(FVector(0, 0, 575));
	TestTrue(TEXT("A fire a hand over a column's bowl burns on it"),
		UAcFireplaceFireComponent::FitFixtureFire(0x020003C7, Column, OnTop, Bed) == &AcFire::ColumnBowl());
	TestEqual(TEXT("Seated on the rim"), Bed.GetLocation().Z, Column.GetLocation().Z + 555., 1e-3);
	TestEqual(TEXT("Where the game set it across the top"), FVector::Dist2D(Bed.GetLocation(), OnTop), 0., 1e-3);
	TestEqual(TEXT("Turned with the column"), Bed.Rotator().Yaw, 37., 1e-3);
	TestNull(TEXT("A fire partway up the column is not on its top"),
		UAcFireplaceFireComponent::FitFixtureFire(0x020003C7, Column, Column.TransformPosition(FVector(0, 0, 274)), Bed));
	TestNull(TEXT("Nor one beside it"),
		UAcFireplaceFireComponent::FitFixtureFire(0x020003C7, Column, OnTop + FVector(120, 0, 0), Bed));
	const FTransform Pedestal(FVector(0, 0, 100));
	TestTrue(TEXT("A fire in a smoking pedestal's bowl burns in it"),
		UAcFireplaceFireComponent::FitFixtureFire(0x02000242, Pedestal, FVector(0, 0, 130), Bed) == &AcFire::PedestalBowl());
	// Its 4-placement twin on the same model holds the same fire (#4561).
	TestTrue(TEXT("So does the pedestal's twin setup"),
		UAcFireplaceFireComponent::FitFixtureFire(0x02000273, Pedestal, FVector(0, 0, 130), Bed) == &AcFire::PedestalBowl());
	TestNull(TEXT("Another setup holds no fire"),
		UAcFireplaceFireComponent::FitFixtureFire(0x02000243, Pedestal, FVector(0, 0, 130), Bed));
	TestNull(TEXT("And has no profile"), UAcFireplaceFireComponent::FixtureProfile(0x02000243));

	// While the kit's fire burns there, the fixture's own sprites (a pedestal's smoke) give way, and they
	// come back when it goes out or lets the fixture go.
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths()) { Path.TryLoad(); }
	AActor* Fixture = World->SpawnActor<AActor>();
	UStaticMeshComponent* Stone = NewObject<UStaticMeshComponent>(Fixture);
	Fixture->SetRootComponent(Stone);
	Stone->RegisterComponent();
	UAcParticleComponent* Smoke = NewObject<UAcParticleComponent>(Fixture);
	Fixture->AddInstanceComponent(Smoke);
	Smoke->SetupAttachment(Stone);
	Smoke->RegisterComponent();
	UAcFireplaceFireComponent* Fire = FAcFireKitTestFixture::SpawnGameFire(*World, FVector(0, 0, 130));
	if (!TestNotNull(TEXT("The game's fire attaches"), Fire)) { return false; }
	// The emitter that burns the fixture's fire, as LoadPresentation leaves it.
	auto HostOn = [&](UAcFireplaceFireComponent& Emitter, bool bBurnsIt)
	{
		Emitter.Host = UAcFireplaceFireComponent::EHost::Fixture;
		Emitter.HostIdentity = 0x02000242;
		Emitter.Fireplace = Stone;
		if (bBurnsIt)
		{
			Emitter.StandIn = NewObject<UStaticMeshComponent>(Emitter.GetOwner());
			Emitter.StandIn->RegisterComponent();
		}
	};
	HostOn(*Fire, true);
	TestTrue(TEXT("The retail fixture is drawn"), Fire->IsHostDrawn(*Stone));
	Fire->ApplyPresentation(true, true);
	TestTrue(TEXT("Lit, the fire's sprite gives way"), Fire->GetOwner()->FindComponentByClass<UAcParticleComponent>()->bPresentationReplaced);
	TestTrue(TEXT("And the fixture's own"), Smoke->bPresentationReplaced);
	Fire->ApplyPresentation(true, false);
	TestFalse(TEXT("Out, the fixture's sprites come back"), Smoke->bPresentationReplaced);
	Fire->ApplyPresentation(true, true);
	// A second emitter on the same top shares that fire: letting go, it leaves the fixture's sprites to it.
	UAcFireplaceFireComponent* Sharer = FAcFireKitTestFixture::SpawnGameFire(*World, FVector(10, 0, 130));
	if (TestNotNull(TEXT("A second fire attaches"), Sharer))
	{
		HostOn(*Sharer, false);
		Sharer->SharedFire = Fire;
		Sharer->ReleaseHost();
		TestTrue(TEXT("A sharing emitter letting go leaves them replaced"), Smoke->bPresentationReplaced);
	}
	Fire->ReleaseHost();
	TestFalse(TEXT("The burning one letting go hands them back"), Smoke->bPresentationReplaced);

	// The meeting halls set retail's flat fire (0x020005AE) on their square pillars' tops instead. It takes the
	// kit's fire only there; in a fire ring its sprites are the ring's fire's to hide, so it leaves them alone.
	UAcFireplaceFireComponent* FlatFire = FAcFireKitTestFixture::SpawnGameFire(*World, FVector(500, 0, 528), AcBurning::FlatFire);
	if (!TestNotNull(TEXT("The flat fire attaches"), FlatFire)) { return false; }
	TestTrue(TEXT("Only for a fixture's top"), FlatFire->bFixtureOnly);
	UAcParticleComponent* FlatSprite = FlatFire->GetOwner()->FindComponentByClass<UAcParticleComponent>();
	// The flat fire's own cards, its program set on them as a placement's program is on its setup's mesh.
	UStaticMeshComponent* FlatCards = NewObject<UStaticMeshComponent>(FlatFire->GetOwner());
	FlatFire->GetOwner()->AddInstanceComponent(FlatCards);
	FlatCards->SetupAttachment(FlatFire->GetOwner()->GetRootComponent());
	FlatCards->RegisterComponent();
	FlatFire->Source->AttachToComponent(FlatCards, FAttachmentTransformRules::KeepRelativeTransform);
	// And its own light, at the flames' foot where retail put it.
	const FVector RetailLight(0, 0, 25.8);
	UPointLightComponent* FlatLight = NewObject<UPointLightComponent>(FlatFire->GetOwner());
	FlatFire->GetOwner()->AddInstanceComponent(FlatLight);
	FlatLight->SetupAttachment(FlatCards);
	FlatLight->SetMobility(EComponentMobility::Movable);
	FlatLight->RegisterComponent();
	FlatLight->SetRelativeLocation(RetailLight);
	FlatSprite->SetPresentationReplaced(true);
	FlatFire->TickComponent(.1f, LEVELTICK_All, nullptr);
	TestTrue(TEXT("Held by nothing, it leaves its sprites as a ring's fire left them"), FlatSprite->bPresentationReplaced);
	TestTrue(TEXT("And its cards"), FlatCards->IsVisible());
	AActor* Pillar = World->SpawnActor<AActor>();
	UStaticMeshComponent* PillarStone = NewObject<UStaticMeshComponent>(Pillar);
	Pillar->SetRootComponent(PillarStone);
	PillarStone->RegisterComponent();
	FlatFire->Host = UAcFireplaceFireComponent::EHost::Fixture;
	FlatFire->HostIdentity = 0x02000415;
	FlatFire->Fireplace = PillarStone;
	FlatFire->StandIn = NewObject<UStaticMeshComponent>(FlatFire->GetOwner());
	FlatFire->StandIn->RegisterComponent();
	FlatFire->StandIn->SetWorldLocation(FVector(500, 0, 542));
	// As a tick on the pillar leaves it (a tick there samples the player's camera, which a test world has none of).
	FlatFire->bFixturePresented = true;
	FlatFire->ApplyPresentation(true, true);
	TestTrue(TEXT("On the pillar's top its sprites give way to the kit's fire"), FlatSprite->bPresentationReplaced);
	TestTrue(TEXT("Its own light stays the fire's: it adds none"), FlatFire->HearthLights.IsEmpty());
	TestFalse(TEXT("Its cards, which stick through the pillar's top, give way"), FlatCards->IsVisible());
	TestTrue(TEXT("Its light stands in the flames, well over the top"),
		FlatLight->GetComponentLocation().Z > FlatFire->StandIn->GetComponentLocation().Z + 40.);
	FlatFire->ApplyPresentation(false, false);
	TestTrue(TEXT("Back to retail, the cards come back"), FlatCards->IsVisible());
	TestTrue(TEXT("And the light goes back where retail had it"), FlatLight->GetRelativeLocation().Equals(RetailLight, .01));
	FlatFire->ApplyPresentation(true, true);
	FlatFire->Fireplace.Reset();
	FlatFire->TickComponent(.1f, LEVELTICK_All, nullptr);
	TestFalse(TEXT("The pillar streaming out hands its sprites back"), FlatSprite->bPresentationReplaced);
	TestTrue(TEXT("And its cards"), FlatCards->IsVisible());
	TestTrue(TEXT("And its light"), FlatLight->GetRelativeLocation().Equals(RetailLight, .01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHearthHeldFireTest,
	"Mattekar.Rendering.AuthoredProps.HearthHeldFire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The game's fire set in a remastered hearth (dungeon 0163's two hearths, #4088) gives way to the
// hearth's own kit fire while it burns, so one fire burns there; one beside the hearth is not its.
bool FAcHearthHeldFireTest::RunTest(const FString& Parameters)
{
	TArray<FSoftObjectPath> Paths = AcFurnishedChamber::HearthAssetPaths();
	Paths.Append(UAcFireComponent::AssetPaths());
	for (const FSoftObjectPath& Path : Paths)
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	// The fixture, with a mesh to give it bounds, and its own fire program.
	AActor* Fixture = World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Fixture);
	Fixture->SetRootComponent(Mesh);
	Mesh->SetStaticMesh(Cast<UStaticMesh>(Paths[0].ResolveObject()));
	Mesh->RegisterComponent();
	Mesh->SetWorldLocationAndRotation(FVector(100, 200, 300), FRotator(0, 90, 0));
	UAcStaticParticleComponent* HearthProgram = NewObject<UAcStaticParticleComponent>(Fixture);
	Fixture->AddInstanceComponent(HearthProgram);
	HearthProgram->SetupAttachment(Mesh);
	HearthProgram->RegisterComponent();
	HearthProgram->bExamination = true;
	const FBox Bounds = Mesh->GetStaticMesh()->GetBoundingBox();
	const FVector InHearth = Mesh->GetComponentTransform().TransformPosition(Bounds.GetCenter());
	// A fire that streamed in first and found another host (here a stand-in on a loose fire's bed).
	UAcFireplaceFireComponent* Early = FAcFireKitTestFixture::SpawnGameFire(*World, InHearth);
	if (!TestNotNull(TEXT("The early fire attaches"), Early)) { return false; }
	Early->StandIn = NewObject<UStaticMeshComponent>(Early->GetOwner());
	Early->StandIn->RegisterComponent();
	Early->Fireplace = Mesh;
	Early->Host = UAcFireplaceFireComponent::EHost::Loose;
	const UStaticMeshComponent* EarlyStandIn = Early->StandIn;
	UAcFurnishedChamberHearthComponent::Attach(*HearthProgram, AcFurnishedChamber::HearthId);
	UAcFurnishedChamberHearthComponent* Hearth = Fixture->FindComponentByClass<UAcFurnishedChamberHearthComponent>();
	if (!TestNotNull(TEXT("The hearth attaches to its fixture"), Hearth) ||
		!TestTrue(TEXT("The hearth loads"), Hearth->LoadPresentation()))
	{
		return false;
	}
	// The hearth streaming in later takes that fire over: it lets its host go and gives way to the hearth.
	TestTrue(TEXT("A hearth streaming in later holds the early fire"), Early->HoldingHearth.Get() == Hearth);
	TestFalse(TEXT("The early fire's own stand-in is gone"), IsValid(EarlyStandIn) && EarlyStandIn->IsRegistered());
	TestFalse(TEXT("The early fire let its host go"), Early->Fireplace.IsValid());
	UAcFireplaceFireComponent* Fire = FAcFireKitTestFixture::SpawnGameFire(*World, InHearth);
	UAcFireplaceFireComponent* Beside = FAcFireKitTestFixture::SpawnGameFire(*World,
		Mesh->GetComponentTransform().TransformPosition(FVector(Bounds.Max.X + 150., Bounds.GetCenter().Y, Bounds.Min.Z)));
	if (!TestNotNull(TEXT("The fire attaches"), Fire) || !TestNotNull(TEXT("The other fire attaches"), Beside))
	{
		return false;
	}
	TestTrue(TEXT("The fire in the hearth finds it"), Fire->LoadPresentation());
	TestTrue(TEXT("It is held by the hearth"), Fire->HoldingHearth.Get() == Hearth);
	TestNull(TEXT("It burns no kit fire of its own"), Fire->StandIn.Get());
	TestNull(TEXT("A fire beside the hearth is not its"), UAcFurnishedChamberHearthComponent::FindHolding(*Beside->Source));
	UAcParticleComponent* Sprite = Fire->Source->Emitters.FindChecked(1).Component;

	// Remastered World Art and Effects: the hearth's kit fire burns, and the game's sprite gives way.
	Hearth->UpdatePresentation(true, true);
	TestTrue(TEXT("The hearth burns its kit fire"), Hearth->IsBurningKitFire());
	TestTrue(TEXT("The fire yields to the hearth"), Fire->YieldToHearth(true));
	TestTrue(TEXT("Its sprite gives way"), Sprite->bPresentationReplaced);
	// Classic effects in the remastered hearth keep the native flames: the sprite comes back too.
	Hearth->UpdatePresentation(true, false);
	TestFalse(TEXT("No kit fire under Classic effects"), Hearth->IsBurningKitFire());
	Fire->YieldToHearth(true);
	TestFalse(TEXT("The sprite shows with the native flames"), Sprite->bPresentationReplaced);
	// The fire's own presentation off (Classic): the sprite shows whatever the hearth does.
	Hearth->UpdatePresentation(true, true);
	Fire->YieldToHearth(false);
	TestFalse(TEXT("A disabled fire keeps its sprite"), Sprite->bPresentationReplaced);

	// The hearth going away hands the fire back to its own search.
	Fire->YieldToHearth(true);
	Hearth->DestroyComponent();
	TestFalse(TEXT("A removed hearth burns no kit fire"), Hearth->IsBurningKitFire());
	TestFalse(TEXT("Nothing holds the fire once the hearth is gone"), Fire->YieldToHearth(true));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerGameFireTest,
	"Mattekar.Rendering.AuthoredProps.ServerGameFire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The server's Flames HotSpot (#4660) is the game's fire as an object: on its mirror it finds the stone fire ring it
// burns in as a placed game fire does (the campfires of 0147 and 00F1), and its native rows give way while it burns.
bool FAcServerGameFireTest::RunTest(const FString& Parameters)
{
	AcObject Object{};
	Object.object_id = 0x7A000456;
	Object.weenie_class_id = 5148;
	Object.setup_id = 0x02000485;
	Object.cell_id = 0x01470141;
	TestTrue(TEXT("The Flames HotSpot is the game's fire"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.flags = AC_OBJ_IS_CREATURE;
	TestFalse(TEXT("A creature wearing its setup is not"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.flags = 0;
	Object.weenie_class_id = 5400;
	TestTrue(TEXT("So is Boiling Magma, the same fire scaled up over a lava floor"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.weenie_class_id = 3644;
	TestFalse(TEXT("But not another weenie on the setup"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.weenie_class_id = 5148;
	Object.setup_id = 0x020006F9;
	TestFalse(TEXT("Nor the HotSpot on a setup it is not"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.setup_id = 0x02000485;

	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const FVector Ring(0, 6000, 500);
	UAcAuthoredPropComponent* FireRing = FAcFireKitTestFixture::SpawnKit(*World, 0x02000354, Ring, FRotator(0, -20, 0));
	if (!TestNotNull(TEXT("The fire ring loads"), FireRing)) { return false; }
	AActor* Mirror = World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Mirror);
	Mirror->SetRootComponent(Mesh);
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->RegisterComponent();
	Mesh->SetWorldLocation(Ring + FVector(0, 0, 50));

	UAcFireplaceFireComponent::ReconcileMirror(*Mesh, Object, false, nullptr);
	TestNull(TEXT("A held or pending object keeps retail's"), Mirror->FindComponentByClass<UAcFireplaceFireComponent>());
	UAcFireplaceFireComponent::ReconcileMirror(*Mesh, Object, true, nullptr);
	UAcFireplaceFireComponent* Fire = Mirror->FindComponentByClass<UAcFireplaceFireComponent>();
	if (!TestNotNull(TEXT("A resting HotSpot takes the fire owner"), Fire)) { return false; }
	UAcFireplaceFireComponent::ReconcileMirror(*Mesh, Object, true, nullptr);
	TInlineComponentArray<UAcFireplaceFireComponent*> Owners(Mirror);
	TestEqual(TEXT("Repeated reconciles keep one owner"), Owners.Num(), 1);
	TestEqual(TEXT("It stands in the object's cell"), Fire->GetFireCellId(), 0x01470141u);
	TestEqual(TEXT("And is the game's fire"), Fire->GetFireSetupId(), 0x02000485u);

	if (TestTrue(TEXT("The ring holds the server's fire as it holds a placed one"), Fire->LoadPresentation()) &&
		TestNotNull(TEXT("And burns the ring's fire"), Fire->StandIn.Get()))
	{
		TestEqual(TEXT("One fire on the ring's heap"), FiresOn(*Fire->StandIn).Num(), 1);
		TestTrue(TEXT("In the ring's own frame"),
			Fire->StandIn->GetComponentTransform().Equals(FireRing->GetOwner()->GetRootComponent()->GetComponentTransform(), 1e-3));
		Fire->ApplyPresentation(true, true);
		TestTrue(TEXT("The kit's fire shows while retail's flame would"), Fire->StandIn->IsVisible());
		TestTrue(TEXT("And retail's native rows give way to it"), AcRetailFlame::IsPresented(*Mirror));
		Fire->ApplyPresentation(true, false);
		TestFalse(TEXT("It goes out with retail's"), Fire->StandIn->IsVisible());
		TestFalse(TEXT("And hands the rows back"), AcRetailFlame::IsPresented(*Mirror));
		Fire->ApplyPresentation(true, true);
	}
	// It may have been standing in a remastered hearth that stays behind when the server moves it.
	UAcFurnishedChamberHearthComponent* OldHearth = NewObject<UAcFurnishedChamberHearthComponent>(World->SpawnActor<AActor>());
	Fire->HoldingHearth = OldHearth;
	Object.cell_id = 0x01470148;
	UAcFireplaceFireComponent::ReconcileMirror(*Mesh, Object, true, nullptr);
	TestNull(TEXT("A fire the server moves to another cell lets its host go, to be fitted again"), Fire->StandIn.Get());
	TestFalse(TEXT("Including a hearth it stood in"), Fire->HoldingHearth.IsValid());
	TestFalse(TEXT("And hands its rows back meanwhile"), AcRetailFlame::IsPresented(*Mirror));
	Fire->ApplyPresentation(true, true);
	Object.flags = AC_OBJ_IS_CREATURE;
	UAcFireplaceFireComponent::ReconcileMirror(*Mesh, Object, true, nullptr);
	TestNull(TEXT("An object that turns out a creature loses the owner"), Mirror->FindComponentByClass<UAcFireplaceFireComponent>());
	TestFalse(TEXT("And claims no rows"), AcRetailFlame::IsPresented(*Mirror));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerBonfireTest,
	"Mattekar.Rendering.AuthoredProps.ServerBonfire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The Drudge Bonfire (#4777) is the burning A-frame as a server object, mirrored on a rig: it burns the A-frame's own fire
// on its mirror, as a placed A-frame burns on its program's parent, and claims its native rows while it does. The Keh Fire,
// the same standing A-frame as a creature weenie, burns it too; no other creature or player on the frame does.
bool FAcServerBonfireTest::RunTest(const FString& Parameters)
{
	AcObject Object{};
	Object.object_id = 0x80029331;
	Object.weenie_class_id = 35464;
	Object.setup_id = AcBurning::FrameSetup;
	Object.cell_id = 0x00EE018F;
	TestTrue(TEXT("The Drudge Bonfire is a server fire"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.flags = AC_OBJ_IS_CREATURE;
	TestFalse(TEXT("A creature with the bonfire's weenie is not"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.weenie_class_id = 36114;
	TestTrue(TEXT("The Keh Fire creature on its A-frame is"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.flags = AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE;
	TestFalse(TEXT("A player wearing the frame is not"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.flags = 0;
	TestFalse(TEXT("Nor the Keh Fire's weenie as no creature"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.flags = AC_OBJ_IS_CREATURE;
	Object.weenie_class_id = 5148;
	TestFalse(TEXT("Nor another creature on the A-frame"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.setup_id = AcBurning::OutdoorFire;
	TestFalse(TEXT("Nor a creature on the game's fire"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.setup_id = AcBurning::FrameSetup;
	Object.flags = 0;
	Object.weenie_class_id = 35464;
	Object.setup_id = AcBurning::OutdoorFire;
	TestFalse(TEXT("Nor the bonfire's weenie on the game's fire"), UAcFireplaceFireComponent::IsServerFire(Object));
	Object.setup_id = AcBurning::FrameSetup;

	for (const FSoftObjectPath& Path : UAcFireComponent::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Mirror = World->SpawnActor<AActor>();
	USkeletalMeshComponent* Rig = NewObject<USkeletalMeshComponent>(Mirror);
	Mirror->SetRootComponent(Rig);
	Rig->SetMobility(EComponentMobility::Movable);
	Rig->RegisterComponent();
	const FVector Where(1600, -2000, -600);
	Rig->SetWorldLocationAndRotation(Where, FRotator(0, 15, 0));
	Rig->SetWorldScale3D(FVector(1.2));

	UAcFireplaceFireComponent::ReconcileMirror(*Rig, Object, true, nullptr);
	UAcFireplaceFireComponent* Fire = Mirror->FindComponentByClass<UAcFireplaceFireComponent>();
	if (!TestNotNull(TEXT("A resting bonfire on its rig takes the fire owner"), Fire)) { return false; }
	TestTrue(TEXT("It burns the A-frame's own fire"), Fire->bOwnFire);
	TestEqual(TEXT("Keyed by its own setup"), Fire->GetFireSetupId(), AcBurning::FrameSetup);
	if (TestTrue(TEXT("It burns on its mirror"), Fire->LoadPresentation()) &&
		TestNotNull(TEXT("And draws the A-frame's fire"), Fire->StandIn.Get()))
	{
		TestTrue(TEXT("A loose fire"), Fire->Host == UAcFireplaceFireComponent::EHost::Loose);
		TestTrue(TEXT("On the mirror's mesh"), Fire->Fireplace.Get() == Rig);
		TestTrue(TEXT("Where the A-frame stands"), Fire->StandIn->GetComponentLocation().Equals(Where, 1e-3));
		Fire->ApplyPresentation(true, true);
		TestTrue(TEXT("Retail's native rows give way while it burns"), AcRetailFlame::IsPresented(*Mirror));
		Fire->ApplyPresentation(true, false);
		TestFalse(TEXT("And come back when it goes out"), AcRetailFlame::IsPresented(*Mirror));
	}
	Object.flags = AC_OBJ_IS_CREATURE;
	UAcFireplaceFireComponent::ReconcileMirror(*Rig, Object, true, nullptr);
	TestNull(TEXT("A creature on the A-frame loses the owner"), Mirror->FindComponentByClass<UAcFireplaceFireComponent>());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloorHotSpotClusterTest,
	"Mattekar.Rendering.AuthoredProps.FloorHotSpotClusters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The HotSpots carpeting a dungeon floor (0095, #4660) burn a kit fire each but share a light per cluster: one fire
// within reach of a cluster's leader joins it, and only the leader carries the light, over the cluster's centre.
bool FAcFloorHotSpotClusterTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto PlaceFloorFire = [World](uint32 ObjectId, const FVector& Where)
	{
		AActor* Mirror = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Mirror);
		Mirror->SetRootComponent(Mesh);
		Mesh->RegisterComponent();
		Mesh->SetWorldLocation(Where);
		UAcFireplaceFireComponent* Fire = NewObject<UAcFireplaceFireComponent>(Mirror);
		Fire->ObjectId = ObjectId;
		Fire->MirrorMesh = Mesh;
		Mirror->AddInstanceComponent(Fire);
		Fire->RegisterComponent();
		Fire->StandIn = NewObject<UStaticMeshComponent>(Mirror);
		Fire->StandIn->SetupAttachment(Mesh);
		Fire->StandIn->RegisterComponent();
		Fire->StandIn->SetWorldLocation(Where);
		Fire->bFloorHotSpot = true;
		return Fire;
	};
	// Three flames a metre apart, and one across the room.
	UAcFireplaceFireComponent* First = PlaceFloorFire(0x70095051, FVector(0, 0, 0));
	UAcFireplaceFireComponent* Second = PlaceFloorFire(0x70095050, FVector(100, 0, 0));
	UAcFireplaceFireComponent* Third = PlaceFloorFire(0x70095052, FVector(200, 0, 0));
	UAcFireplaceFireComponent* Far = PlaceFloorFire(0x70095060, FVector(2000, 0, 0));
	UAcFireplaceFireComponent::ClusterFloorLights(*World);
	TestTrue(TEXT("The lowest object id leads its cluster"), Second->ClusterLeader.Get() == Second);
	TestTrue(TEXT("Flames within reach join it"), First->ClusterLeader.Get() == Second && Third->ClusterLeader.Get() == Second);
	TestEqual(TEXT("The cluster counts its flames"), Second->ClusterCount, 3);
	TestTrue(TEXT("Over their centre"), Second->ClusterCentre.Equals(FVector(100, 0, 0), .01));
	TestTrue(TEXT("A flame across the room leads its own"), Far->ClusterLeader.Get() == Far && Far->ClusterCount == 1);

	for (UAcFireplaceFireComponent* Fire : {First, Second, Third, Far}) { Fire->UpdateClusterLight(true); }
	TestEqual(TEXT("The leader carries the cluster's one light"), Second->HearthLights.Num(), 1);
	TestEqual(TEXT("Its followers carry none"), First->HearthLights.Num() + Third->HearthLights.Num(), 0);
	TestEqual(TEXT("A lone flame lights itself"), Far->HearthLights.Num(), 1);
	if (Second->HearthLights.Num() == 1 && Far->HearthLights.Num() == 1)
	{
		TestTrue(TEXT("A bigger cluster's light is brighter"),
			Second->HearthLights[0]->Intensity > Far->HearthLights[0]->Intensity);
		TestEqual(TEXT("Over the cluster's centre"), Second->HearthLights[0]->GetComponentLocation().X, 100., 1.);
	}
	// The leader goes out: another of its flames leads, and the old leader's light goes.
	Second->StandIn->SetVisibility(false);
	Second->UpdateClusterLight(false);
	TestEqual(TEXT("A leader gone out drops its light"), Second->HearthLights.Num(), 0);
	UAcFireplaceFireComponent::ClusterFloorLights(*World);
	TestTrue(TEXT("The next flame leads"), First->ClusterLeader.Get() == First && Third->ClusterLeader.Get() == First);
	TestEqual(TEXT("Over two flames now"), First->ClusterCount, 2);
	TestFalse(TEXT("The flame gone out is in no cluster"), Second->ClusterLeader.IsValid());
	return true;
}
#endif
