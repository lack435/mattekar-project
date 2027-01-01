#include "AcAuthoredPropPolicy.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcAuthoredPropCatalog.h"
#include "AcAuthoredPropComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcFurnishedChamber.h"
#include "AcFireComponent.h"
#include "AcFireLightLook.h"
#include "AcFireProfiles.h"
#include "AcFixtureLight.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "AcGroundItemSettle.h"
#include "AcHoltburgTradeProps.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcPrefabLightSlots.h"
#include "AcSetupLightService.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldSet.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Util/AcMeshGeometry.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Util/AcMeshCollision.h"
#include "AcParticleTestWorld.h"
#include "AcPrimitiveDataSlots.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredPropPolicyTest,
	"Mattekar.Rendering.AuthoredProps.Policy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredPropPolicyTest::RunTest(const FString& Parameters)
{
	using namespace AcAuthoredProp;
	TestTrue(TEXT("Setup and Gfx share the global replacement"), Role(0x020000F3) == Role(0x0100067B));
	TestTrue(TEXT("Unknown identity retains original"), Role(0x0100067C) == ERole::None);
	// A kit mounts on any placement of its model through the Setup it was fitted to (#4467): its role's first Setup.
	TestEqual(TEXT("A bare part's kit is fitted to its role's first Setup"), FittedSetup(0x0100067B), 0x020000F3u);
	TestEqual(TEXT("A twin Setup's kit is fitted to its role's first Setup"), FittedSetup(0x020009AB), 0x0200111Du);
	TestEqual(TEXT("The fitted Setup is its own"), FittedSetup(0x0200111D), 0x0200111Du);
	TestEqual(TEXT("A wall weapon's kit is fitted to its item Setup, which has no role"), FittedSetup(0x010002E9), 0x02000065u);
	TestEqual(TEXT("A model with no kit has no fitted Setup"), FittedSetup(0x0100067C), 0u);
	TestTrue(TEXT("Connector is distinct from the lit hearth"), Role(0x01000BC8) != Role(0x01000A2F));
	TestTrue(TEXT("Dynamic keg setup and scenery Gfx use the same replacement"),
		Role(0x02000975) == ERole::TappedKeg && Role(0x01001EFA) == ERole::TappedKeg);
	// A model placed under several setups: each twin is its remaster, fire and light included.
	TestTrue(TEXT("a fort brazier twin takes the brazier's fire light"),
		Role(0x02000346) == ERole::FortBrazier && AcFire::FindLightLook(0x02000346) == AcFire::FindLightLook(0x0200034C));
	TestTrue(TEXT("a chandelier twin pools the chandelier's dungeon light"),
		Role(0x02001208) == ERole::Chandelier && AcFixtureLight::FindLamp(0x02001208, true) == AcFixtureLight::FindLamp(0x02000081, true) &&
		AcFixtureLight::FindLamp(0x02001208, true) != nullptr);
	TestTrue(TEXT("Chandelier identity is exact"), Role(0x02000081) == ERole::Chandelier && Role(0x02000082) == ERole::None);
	// Every Setup alias of an outdoor mushroom resolves to a fungus, which wears no roof-snow slab (#8937); a
	// lamp and a model with no role (any building shell) are not fungi.
	for (const uint32 Mushroom : {0x02001411u, 0x02000175u, 0x02001138u, 0x0200114Bu, 0x02001139u, 0x02001135u})
	{
		TestTrue(FString::Printf(TEXT("0x%08X is a fungus"), Mushroom), IsFungus(Role(Mushroom)));
	}
	TestFalse(TEXT("a chandelier is not a fungus"), IsFungus(Role(0x02000081)));
	TestFalse(TEXT("an unknown model is not a fungus"), IsFungus(Role(0x0100067C)));
	TestTrue(TEXT("The hall post (its GfxObj and the setup round the same slab) and its upper piece route by identity; the castle platform that lays the post on its side does not"),
		Role(0x010000DE) == ERole::HallPost && Role(0x02000382) == ERole::HallBrace && Role(0x010000DF) == ERole::HallBrace &&
		Role(0x02000201) == ERole::HallCorner && Role(0x02000200) == ERole::HallCorner && Role(0x0200088D) == ERole::None && Role(0x02000202) == ERole::HallPost);
	TestTrue(TEXT("Forge setup and scenery route globally, unrelated ovens do not"),
		Role(0x0200124B) == ERole::CookingForge && Role(0x01003651) == ERole::CookingForge &&
		Role(0x0200124D) == ERole::None && Role(0x01003653) == ERole::None);
	TestTrue(TEXT("Small table supports tableware"), IsTable(Role(0x02000185)) && IsTableware(Role(0x020000EC)));
	TestTrue(TEXT("Desk supports the loose book in both identity forms"),
		IsTable(Role(0x02000272)) && Role(0x02000272) == Role(0x01000C13) && IsTableware(Role(0x02000153)));
	TestTrue(TEXT("Crate variants retain distinct geometry"),
		Role(0x02000266) == ERole::TripleCrates && Role(0x02000267) == ERole::StackedCrates);
	TestTrue(TEXT("Chest parts keep separate placement transforms"),
		Role(0x0100058F) == ERole::ChestBody && Role(0x01000592) == ERole::ChestLid);
	TestTrue(TEXT("Both wall lantern setups and their shared mesh route globally"),
		Role(0x020001BC) == ERole::WallLantern && Role(0x020001BD) == ERole::WallLantern &&
		Role(0x01000621) == ERole::WallLantern);
	TestTrue(TEXT("Hanging lantern reuses the approved forged lantern"), Role(0x020001BE) == ERole::WallLantern);
	TestTrue(TEXT("Open well identity does not select other wells"),
		Role(0x02000118) == ERole::OpenWell && Role(0x010005F9) == ERole::OpenWell && Role(0x02000119) == ERole::None);
	TestTrue(TEXT("Both produce pieces settle on the remastered table"),
		IsTableware(Role(0x020000ED)) && IsTableware(Role(0x020000F5)));
	TestTrue(TEXT("Pewter cup and green bottle keep distinct global replacements"),
		Role(0x020000E6) == ERole::PewterCup && Role(0x02001288) == ERole::GreenBottle &&
		Role(0x020000E7) == ERole::Goblet && Role(0x020000AA) == ERole::TallBottle);
	TestTrue(TEXT("New vessels receive table support"),
		IsTableware(Role(0x020000E6)) && IsTableware(Role(0x02001288)));
	TestTrue(TEXT("Lockpick forge setup and scenery share their own replacement"),
		Role(0x02001248) == ERole::LockpickForge && Role(0x0100364E) == ERole::LockpickForge &&
		Role(0x0200124B) == ERole::CookingForge && Role(0x02001249) == ERole::FletchingForge);
	TestTrue(TEXT("Both live skeletal forges reach the authored shell owner"),
		IsSkeletalForge(0x02001248) && IsSkeletalForge(0x0200124B) &&
		IsSkeletalForge(0x02001249) && !IsSkeletalForge(0x020000E6));
	TestTrue(TEXT("Railing parts keep their distinct shared identities"),
		Role(0x0200022C) == ERole::RailingPost && Role(0x010007C4) == ERole::RailingOpen &&
		Role(0x01000A44) == ERole::RailingPanel);
	TestTrue(TEXT("Water tub setup and scenery keep their shared floor-standing replacement"),
		Role(0x0200016C) == ERole::WaterTub && Role(0x010005EA) == ERole::WaterTub &&
		Role(0x020000A4) == ERole::OpenBarrel && !IsTableware(Role(0x0200016C)));
	TestTrue(TEXT("Salvaging forge shares exact setup/scenery routing and heat support"),
		Role(0x0200124A) == ERole::SalvagingForge && Role(0x01003650) == ERole::SalvagingForge &&
		IsSkeletalForge(0x0200124A) && HasForgeHeat(Role(0x0200124A)) &&
		HasForgeHeat(Role(0x0200124B)) && !HasForgeHeat(Role(0x02001248)));
	TestTrue(TEXT("Alchemy forge shares setup/scenery routing and controlled brew glow"),
		Role(0x0200124C) == ERole::AlchemyForge && Role(0x01003652) == ERole::AlchemyForge &&
		IsSkeletalForge(0x0200124C) && HasForgeHeat(Role(0x0200124C)));
	// #8402: crimson and black static sacks reuse ERole::Sack's mesh with palette-shifted materials.
	TestTrue(TEXT("Colour-variant sacks route Setup and bare part to distinct roles without touching standard Sack"),
		Role(0x02000181) == ERole::Sack && Role(0x0100029A) == ERole::Sack &&
		Role(0x02000F82) == ERole::CrimsonSack && Role(0x01002EE8) == ERole::CrimsonSack &&
		Role(0x02000F7E) == ERole::BlackSack && Role(0x01002EE4) == ERole::BlackSack);
	TestEqual(TEXT("Crimson bare sack mounts against its own Setup"), FittedSetup(0x01002EE8), 0x02000F82u);
	TestEqual(TEXT("Black bare sack mounts against its own Setup"), FittedSetup(0x01002EE4), 0x02000F7Eu);
	const FString SackMeshPath = AcAuthoredPropCatalog::PropAsset(ERole::Sack, TEXT("sack"));
	TestEqual(TEXT("Crimson sack reuses the existing Sack mesh"),
		AcAuthoredPropCatalog::PropAsset(ERole::CrimsonSack, TEXT("sack")), SackMeshPath);
	TestEqual(TEXT("Black sack reuses the existing Sack mesh"),
		AcAuthoredPropCatalog::PropAsset(ERole::BlackSack, TEXT("sack")), SackMeshPath);
	TestTrue(TEXT("Standard brown sack keeps its default mesh material"),
		AcAuthoredPropCatalog::RoleMaterialOverridePath(ERole::Sack).IsEmpty());
	const FString CrimsonMatPath = AcAuthoredPropCatalog::RoleMaterialOverridePath(ERole::CrimsonSack);
	const FString BlackMatPath = AcAuthoredPropCatalog::RoleMaterialOverridePath(ERole::BlackSack);
	TestTrue(TEXT("Crimson and black sacks resolve to distinct saved override materials"),
		!CrimsonMatPath.IsEmpty() && !BlackMatPath.IsEmpty() && CrimsonMatPath != BlackMatPath);
	TestNotNull(TEXT("Crimson sack override material loads"),
		Cast<UMaterialInterface>(AcTownDecorationAssets::ObjectPath(CrimsonMatPath).TryLoad()));
	TestNotNull(TEXT("Black sack override material loads"),
		Cast<UMaterialInterface>(AcTownDecorationAssets::ObjectPath(BlackMatPath).TryLoad()));
	double Min = 2;
	double Max = 0;
	for (int32 I = -100; I < 1000; ++I)
	{
		const double Time = I / 30.;
		const double Value = Flicker(Time);
		if (Value < Min) { Min = Value; }
		if (Value > Max) { Max = Value; }
		TestTrue(TEXT("Light stays within approved brightness envelope"), Value >= .6 && Value <= 1.42);
		TestTrue(TEXT("Continuous across noise-cell boundaries"), std::abs(Flicker(Time + .00001) - Value) < .001);
	}
	TestTrue(TEXT("Smoulder varies visibly"), Max - Min > .4);
	TestTrue(TEXT("Different fireplace phases do not synchronize"), std::abs(Flicker(5) - Flicker(17)) > .01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFletchingForgePresentationTest,
	"Mattekar.Rendering.AuthoredProps.FletchingForgeGlobal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFletchingForgePresentationTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Native mesh stand-in"), Original)) { return false; }
	// DA55 is outside the former Holtburg-only rectangle. Repeat after origin rebasing.
	const FVector Absolute(4186823.8, -1647161.4, 2000.);
	for (const FIntVector& Origin : {FIntVector::ZeroValue, FIntVector(4185600, -1632000, 0)})
	{
		World->OriginLocation = Origin;
		for (const uint32 Identity : {0x02001249U, 0x0100364FU})
		{
			AActor* Actor = World->SpawnActor<AActor>();
			UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
			Actor->SetRootComponent(Source);
			Source->SetStaticMesh(Original);
			Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Source->SetWorldLocation(Absolute - FVector(Origin));
			Source->RegisterComponent();
			const FTransform NativeTransform = Source->GetComponentTransform();
			const UBodySetup* NativeBody = Source->GetBodySetup();
			UAcAuthoredPropComponent::Attach(*Source, Identity);
			UAcAuthoredPropComponent* Owner = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
			if (!TestNotNull(TEXT("Fletching identity has its global owner"), Owner)) { return false; }
			Owner->PrepareAssets();
			FlushAsyncLoading();
			Owner->Present(.25f, true, false);
			TestTrue(TEXT("Remastered applies outside Holtburg"), Owner->bApplied);
			if (!TestEqual(TEXT("One saved workbench visual"), Owner->Parts.Num(), 1)) { return false; }
			UStaticMeshComponent* Visual = Owner->Parts[0];
			TestEqual(TEXT("Uses the accepted workbench"), Visual->GetStaticMesh()->GetName(), FString(TEXT("SM_fletching_forge")));
			TestTrue(TEXT("Workbench is visible"), Visual->IsVisible());
			TestFalse(TEXT("Retail shell is hidden"), Source->IsVisible());
			TestTrue(TEXT("Native placement retained"), Source->GetComponentTransform().Equals(NativeTransform));
			TestTrue(TEXT("Visual follows native placement"), Visual->GetComponentTransform().Equals(NativeTransform));
			TestEqual(TEXT("Visual adds no collision"), Visual->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			TestEqual(TEXT("Visual takes the prop dungeon ambient, not the cell shells' fill"),
				uint32(GetLightingChannelMaskForStruct(Visual->LightingChannels)), AcDungeonAmbientChannels::PropExact);
			TestTrue(TEXT("Native body retained"), Source->GetBodySetup() == NativeBody);
			TestEqual(TEXT("Native query mode retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
			Owner->Present(.25f, false, false);
			TestTrue(TEXT("Classic restores retail shell"), Source->IsVisible());
			TestFalse(TEXT("Classic hides workbench"), Visual->IsVisible());
			Owner->Present(.25f, true, false);
			UAcAuthoredPropComponent::Attach(*Source, Identity, false);
			TestTrue(TEXT("Held pose restores retail shell"), Source->IsVisible());
			TestFalse(TEXT("Held pose hides workbench"), Visual->IsVisible());
			Actor->Destroy();
		}
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredFlamePresentationTest,
	"Mattekar.Rendering.AuthoredProps.FlameRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredFlamePresentationTest::RunTest(const FString& Parameters)
{
	AcParticleComponentTestPrivate::FScopedParticleWorld World;
	FAcParticleVisual Visual;
	Visual.Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	FAcParticleSurfaceMaterials Surface;
	Surface.FullOpacity = NewObject<UMaterial>();
	Surface.Fading = NewObject<UMaterial>();
	Visual.Surfaces.Add(Surface);
	UAcParticlePrimitive* Particle = World.CreatePrimitive(Visual);
	if (!TestNotNull(TEXT("Particle created"), Particle)) { return false; }
	UMaterial* Override = NewObject<UMaterial>();
	Particle->SetPresentationMaterial(Override);
	Particle->Present(FTransform::Identity, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, .5f);
	TestTrue(TEXT("Native life fade preserves fixture override"), Particle->GetMaterial(0) == Override);
	Particle->SetPresentationMaterial(nullptr);
	TestTrue(TEXT("Effects off restores current fading surface"), Particle->GetMaterial(0) == Surface.Fading);
	Particle->Present(FTransform::Identity, FVector::ZeroVector, EAcParticleFacingMode::Fixed, nullptr, 1.f);
	TestTrue(TEXT("Restored particle returns to full opacity"), Particle->GetMaterial(0) == Surface.FullOpacity);
	Particle->SetPresentationMaterial(Override);
	Particle->SetVisual(Visual);
	TestTrue(TEXT("Recycled visual clears old override"), Particle->GetMaterial(0) == Surface.FullOpacity);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredPropVisibilityTest,
	"Mattekar.Rendering.AuthoredProps.SourceVisibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredPropVisibilityTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* Actor = World->SpawnActor<AActor>();
	auto* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->RegisterComponent();
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	UAcAuthoredPropComponent::Attach(*Source, 0x020000F3);
	auto* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	TestNotNull(TEXT("Supported identity attaches an overlay"), Overlay);
	if (Overlay)
	{
		// Model an applied overlay, then exercise the real mirror no-draw/restore path.
		Overlay->bApplied = true;
		Source->SetVisibility(false);
		Source->ComponentTags.Add(AcUtil::CameraProxyTag);
		FHitResult Hit;
		Hit.Component = Source;
		TestTrue(TEXT("Hidden source still blocks camera and audio"), AcUtil::IsOpaqueCameraBlocker(Hit));
		UAcAuthoredPropComponent::Attach(*Source, 0x020000F3, true, true);
		TestFalse(TEXT("No-draw source is not resurrected by restore"), Source->IsVisible());
		TestFalse(TEXT("No-draw removes the camera proxy exemption"), AcUtil::IsOpaqueCameraBlocker(Hit));
		TestEqual(TEXT("Collision setting is unchanged"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		Source->SetVisibility(true); // the mirror clears NODRAW before Attach
		UAcAuthoredPropComponent::Attach(*Source, 0x020000F3, true, false);
		auto* Part = NewObject<UStaticMeshComponent>(Actor);
		Part->RegisterComponent();
		Overlay->Parts.Add(Part);
		Overlay->bApplied = true;
		Source->SetVisibility(false);
		Part->SetVisibility(true);
		UAcAuthoredPropComponent::Attach(*Source, 0x020000F3, false, false);
		TestTrue(TEXT("Held pose restores source before another tick"), Source->IsVisible());
		TestFalse(TEXT("Held pose hides replacement before another tick"), Part->IsVisible());
		TestFalse(TEXT("Held pose clears applied state immediately"), Overlay->bApplied);
		UAcAuthoredPropComponent::Attach(*Source, 0x020000F3, true, false);
		Overlay->bApplied = true;
		Source->SetVisibility(false);
		Overlay->DestroyComponent();
		TestTrue(TEXT("Destroying overlay restores latest draw state"), Source->IsVisible());
	}
	World->DestroyWorld(false);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCookingForgeVisibilityTest,
	"Mattekar.Rendering.AuthoredProps.CookingForgeRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCookingForgeVisibilityTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* Actor = World->SpawnActor<AActor>();
	auto* Source = NewObject<USkeletalMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->RegisterComponent();
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	auto* Smoke = NewObject<UStaticMeshComponent>(Actor);
	Smoke->SetupAttachment(Source);
	Smoke->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Source, 0x0200124B);
	UAcAuthoredPropComponent::Attach(*Source, 0x0200124B);
	TInlineComponentArray<UAcAuthoredPropComponent*> Overlays(Actor);
	TestEqual(TEXT("Repeated skeletal binding has one owner"), Overlays.Num(), 1);
	if (!Overlays.IsEmpty())
	{
		auto* Overlay = Overlays[0];
		Overlay->PrepareAssets();
		FlushAsyncLoading();
		TestTrue(TEXT("Promoted forge assets prepared"), Overlay->PrepareAssets());
		TestTrue(TEXT("Promoted forge parts load"), Overlay->LoadParts());
		for (UStaticMeshComponent* Part : Overlay->Parts)
		{
			TestEqual(TEXT("Replacement adds no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		}
		Overlay->bApplied = true;
		Source->SetHiddenInGame(true, false);
		Source->SetVisibility(true); // native skeletal composition refreshes this every frame
		TestFalse(TEXT("Shell hiding leaves smoke visible"), Smoke->bHiddenInGame);
		Overlay->Restore();
		TestFalse(TEXT("Original restores shell hidden flag"), Source->bHiddenInGame);
		TestTrue(TEXT("Original restores visibility"), Source->IsVisible());
		Overlay->bApplied = true;
		Source->SetHiddenInGame(true, false);
		UAcAuthoredPropComponent::Attach(*Source, 0x0200124B, true, true);
		TestFalse(TEXT("No-draw does not resurrect source"), Source->IsVisible());
		TestFalse(TEXT("No-draw releases presentation-only hidden flag"), Source->bHiddenInGame);
		TestEqual(TEXT("Retained collision unchanged"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		Overlay->DestroyComponent();
	}
	World->DestroyWorld(false);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCrucibleForgePresentationTest,
	"Mattekar.Rendering.AuthoredProps.CrucibleForgePresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCrucibleForgePresentationTest::RunTest(const FString& Parameters)
{
	for (uint32 Identity : {0x0200124AU, 0x0200124CU})
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		AActor* Actor = World->SpawnActor<AActor>();
		auto* Source = NewObject<USkeletalMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->RegisterComponent();
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		auto* Smoke = NewObject<UStaticMeshComponent>(Actor);
		Smoke->SetupAttachment(Source);
		Smoke->RegisterComponent();
		UAcAuthoredPropComponent::Attach(*Source, Identity);
		auto* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
		Overlay->PrepareAssets();
		FlushAsyncLoading();
		TestTrue(TEXT("Saved crucible forge assets resolve"), Overlay->PrepareAssets() && Overlay->LoadParts());
		TestEqual(TEXT("Crucible contents get one controlled material"), Overlay->HeatMaterials.Num(), 1);
		for (bool bEnabled : {false, true, false})
		{
			Overlay->UpdateHeat(bEnabled);
			for (UMaterialInstanceDynamic* Material : Overlay->HeatMaterials)
			{
				float Heat = -1;
				TestTrue(TEXT("Charge exposes heat control"), Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("HeatEnabled")), Heat));
				TestEqual(TEXT("Charge follows the effects switch"), Heat, bEnabled ? 1.f : 0.f);
			}
		}
		for (UStaticMeshComponent* Part : Overlay->Parts)
		{
			TestEqual(TEXT("Added crucible visuals have no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		}
		Overlay->bApplied = true;
		Source->SetHiddenInGame(true, false);
		TestFalse(TEXT("Crucible shell hiding preserves smoke"), Smoke->bHiddenInGame);
		Overlay->Restore();
		TestFalse(TEXT("Crucible original becomes visible again"), Source->bHiddenInGame);
		TestEqual(TEXT("Crucible source collision is retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		Overlay->DestroyComponent();
		World->DestroyWorld(false);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredStoreSupportTest,
	"Mattekar.Rendering.AuthoredProps.StoreSupport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredStoreSupportTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	auto MakeSource = [World, Cube](uint32 Identity, FVector Position)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Cube);
		Source->RegisterComponent();
		Source->SetWorldLocation(Position);
		UAcAuthoredPropComponent::Attach(*Source, Identity);
		UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Actor);
		Part->SetupAttachment(Source);
		Part->SetStaticMesh(Cube);
		Part->RegisterComponent();
		Overlay->Parts.Add(Part);
		return Overlay;
	};
	UAcAuthoredPropComponent* Desk = MakeSource(0x02000272, FVector::ZeroVector);
	UAcAuthoredPropComponent* Book = MakeSource(0x02000153, FVector(0, 0, 53));
	Book->SettleOnTable();
	TestTrue(TEXT("Book binding rests on the authored desk"),
		FMath::IsNearlyEqual(Book->Parts[0]->GetRelativeLocation().Z, -3.275, .001));
	TestEqual(TEXT("Support never moves the source"), Book->Source->GetComponentLocation().Z, 53.);
	UAcAuthoredPropComponent* LoweredBook = MakeSource(0x02000153, FVector(0, 0, 53));
	LoweredBook->GetOwner()->Tags.Add(AcGroundItemSettle::LoweredItemTag);
	LoweredBook->SettleOnTable();
	TestEqual(TEXT("A dropped book the mirror already lowered is not moved twice"),
		LoweredBook->Parts[0]->GetRelativeLocation().Z, 0.);
	// A bare GfxObj book's origin sits its setup's Resting lift (2.5) above the setup origin.
	UAcAuthoredPropComponent* BareBook = MakeSource(0x01000620, FVector(0, 0, 55.5));
	BareBook->SettleOnTable();
	TestTrue(TEXT("A bare GfxObj book rests where its setup does"),
		FMath::IsNearlyEqual(BareBook->Parts[0]->GetComponentLocation().Z, 53. - 3.275, .001));
	UAcAuthoredPropComponent* Goblet = MakeSource(0x020000E7, FVector(0, 0, 67));
	Goblet->SettleOnTable();
	TestTrue(TEXT("Raised retail vessel settles on the nearest tabletop"),
		FMath::IsNearlyEqual(Goblet->Parts[0]->GetRelativeLocation().Z, -17.17, .001));
	Goblet->Source->SetWorldLocation(FVector(70, 0, 67));
	Goblet->SettleOnTable();
	TestEqual(TEXT("Leaving the tabletop clears the presentation offset"), Goblet->Parts[0]->GetRelativeLocation().Z, 0.);
	UAcAuthoredPropComponent* Pan = MakeSource(0x02000608, FVector(0, 0, 50));
	UStaticMesh* PanMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_pavilion_pan_pavilion_pan.SM_pavilion_pan_pavilion_pan"));
	if (TestNotNull(TEXT("Authored pan"), PanMesh))
	{
		Pan->Parts[0]->SetStaticMesh(PanMesh);
		Pan->SettleOnTable();
		// The pan's own bottom, not its origin, rests on the desk cube's top (50): never sunk into it.
		const double Settled = Pan->Parts[0]->GetRelativeLocation().Z;
		const double PanBottom = AcUtil::DrawnGeometryBox(*Pan->Parts[0]).Min.Z;
		TestTrue(FString::Printf(TEXT("Pan bottom %.3f rests on the tabletop"), PanBottom),
			PanBottom > 49.95 && PanBottom < 50.5);
		Pan->SettleOnTable();
		TestTrue(TEXT("Pan support does not accumulate"),
			FMath::IsNearlyEqual(Pan->Parts[0]->GetRelativeLocation().Z, Settled, .001));
		TestEqual(TEXT("Pan source retains native height"), Pan->Source->GetComponentLocation().Z, 50.);
	}
	// Retail hangs the tavern's steins 9.8 above the table top (0x7ACA0110): the batch-13 kitchen goods reach that far.
	UAcAuthoredPropComponent* Stein = MakeSource(0x02000976, FVector(0, 0, 59.8));
	UStaticMesh* SteinMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_beer_stein_beer_stein.SM_beer_stein_beer_stein"));
	if (TestNotNull(TEXT("Authored beer stein"), SteinMesh))
	{
		Stein->Parts[0]->SetStaticMesh(SteinMesh);
		Stein->SettleOnTable();
		const double SteinBottom = AcUtil::DrawnGeometryBox(*Stein->Parts[0]).Min.Z;
		TestTrue(FString::Printf(TEXT("Stein bottom %.3f rests on the tabletop"), SteinBottom),
			SteinBottom > 49.95 && SteinBottom < 50.5);
		Stein->Source->SetWorldLocation(FVector(0, 0, 70));
		Stein->SettleOnTable();
		TestEqual(TEXT("A stein well above the table keeps its place"), Stein->Parts[0]->GetRelativeLocation().Z,
			Stein->PartMount().GetLocation().Z);
		// The rectangular table's planks lie 3.3 below the battens across its ends (the cube stands in: top 50).
		MakeSource(0x0200011F, FVector(300, 0, 0));
		Stein->Source->SetWorldLocation(FVector(300, 0, 59.8));
		Stein->SettleOnTable();
		const double OnPlanks = AcUtil::DrawnGeometryBox(*Stein->Parts[0]).Min.Z;
		TestTrue(FString::Printf(TEXT("Stein bottom %.3f rests on the planks"), OnPlanks), OnPlanks > 46.65 && OnPlanks < 47.2);
		Stein->Source->SetWorldLocation(FVector(345, 0, 59.8));
		Stein->SettleOnTable();
		const double OnBatten = AcUtil::DrawnGeometryBox(*Stein->Parts[0]).Min.Z;
		TestTrue(FString::Printf(TEXT("Stein bottom %.3f rests on an end batten"), OnBatten), OnBatten > 49.95 && OnBatten < 50.5);
	}
	// Retail sets the studded tankard 5 into a round table (0x7202032B): its mesh bottom lifts it onto the top.
	UAcAuthoredPropComponent* SunkTankard = MakeSource(0x02000EE7, FVector(0, 0, 45));
	UStaticMesh* TankardMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_tall_urn_tall_urn.SM_tall_urn_tall_urn"));
	if (TestNotNull(TEXT("Authored studded tankard"), TankardMesh))
	{
		SunkTankard->Parts[0]->SetStaticMesh(TankardMesh);
		SunkTankard->SettleOnTable();
		const double TankardBottom = AcUtil::DrawnGeometryBox(*SunkTankard->Parts[0]).Min.Z;
		TestTrue(FString::Printf(TEXT("Tankard bottom %.3f rises onto the tabletop"), TankardBottom),
			TankardBottom > 49.95 && TankardBottom < 50.5);
	}
	// Retail sets the umbrella drinks 6 into a large table (0x005F0164): their mesh bottom lifts them onto its top,
	// which lies 1.6 below the box top.
	MakeSource(0x020002FB, FVector(900, 0, 0));
	UAcAuthoredPropComponent* Drink = MakeSource(0x02000E59, FVector(900, 0, 44));
	UStaticMesh* DrinkMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_umbrella_drink_umbrella_drink.SM_umbrella_drink_umbrella_drink"));
	if (TestNotNull(TEXT("Authored umbrella drink"), DrinkMesh))
	{
		Drink->Parts[0]->SetStaticMesh(DrinkMesh);
		Drink->SettleOnTable();
		const double DrinkBottom = AcUtil::DrawnGeometryBox(*Drink->Parts[0]).Min.Z;
		TestTrue(FString::Printf(TEXT("Drink bottom %.3f rises onto the tabletop"), DrinkBottom),
			DrinkBottom > 48.35 && DrinkBottom < 48.9);
	}
	// Any other kitchen good below a table's top rests on something lower (a shelf): it is never lifted onto the table.
	UAcAuthoredPropComponent* ShelfStein = MakeSource(0x02000976, FVector(0, 0, 45));
	if (SteinMesh)
	{
		ShelfStein->Parts[0]->SetStaticMesh(SteinMesh);
		ShelfStein->SettleOnTable();
		TestEqual(TEXT("A stein on a shelf under the table keeps its place"), ShelfStein->Parts[0]->GetRelativeLocation().Z,
			ShelfStein->PartMount().GetLocation().Z);
	}
	// Retail lays the fried egg on a pewter plate on a table (0x8A0301A3): it stays on the plate, never drops through it.
	MakeSource(0x0200011F, FVector(600, 0, 0));
	UAcAuthoredPropComponent* Plate = MakeSource(0x020001F0, FVector(600, 0, 50));
	Plate->Parts[0]->SetRelativeScale3D(FVector(.3, .3, .01));
	UAcAuthoredPropComponent* Egg = MakeSource(0x02000607, FVector(600, 0, 52));
	UStaticMesh* EggMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_fried_egg_fried_egg.SM_fried_egg_fried_egg"));
	if (TestNotNull(TEXT("Authored fried egg"), EggMesh))
	{
		Egg->Parts[0]->SetStaticMesh(EggMesh);
		Egg->SettleOnTable();
		TestEqual(TEXT("An egg on a plate keeps its place"), Egg->Parts[0]->GetRelativeLocation().Z,
			Egg->PartMount().GetLocation().Z);
		Plate->DestroyComponent();
		Egg->SettleOnTable();
		const double EggBottom = AcUtil::DrawnGeometryBox(*Egg->Parts[0]).Min.Z;
		TestTrue(FString::Printf(TEXT("Egg bottom %.3f without a plate rests on the planks"), EggBottom),
			EggBottom > 46.65 && EggBottom < 47.2);
	}
	Desk->DestroyComponent();
	Book->SettleOnTable();
	TestEqual(TEXT("Unloaded support clears the presentation offset"), Book->Parts[0]->GetRelativeLocation().Z, 0.);
	// The smith alcove's layout (#7845): the basin 104.75 above and 47.5 beside its small table.
	const FVector BasinPosition(5000, 5000, 200);
	const FVector BasinCorrection(2.5, -47.5, -12.97);
	UAcAuthoredPropComponent* AlcoveTable = MakeSource(0x02000185, BasinPosition + FVector(2.5, -47.5, -104.75));
	UAcAuthoredPropComponent* Basin = MakeSource(0x020000AC, BasinPosition);
	auto* BasinSource = CastChecked<UStaticMeshComponent>(Basin->Source);
	BasinSource->SetWorldRotation(FRotator(0, 90, 0));
	BasinSource->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	BasinSource->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
	const FTransform OriginalTransform = BasinSource->GetComponentTransform();
	const auto* OriginalBody = BasinSource->GetBodySetup();
	Basin->SettleOnTable();
	TestTrue(TEXT("Smith basin centres on its table at the corrected height"),
		Basin->Parts[0]->GetComponentLocation().Equals(BasinPosition + BasinCorrection, .001));
	Basin->SettleOnTable();
	TestTrue(TEXT("Repeated settling does not accumulate the instance correction"),
		Basin->Parts[0]->GetComponentLocation().Equals(BasinPosition + BasinCorrection, .001));
	TestTrue(TEXT("Basin correction preserves the original transform"),
		BasinSource->GetComponentTransform().Equals(OriginalTransform));
	TestTrue(TEXT("Basin correction preserves the collision body"), BasinSource->GetBodySetup() == OriginalBody);
	TestEqual(TEXT("Basin camera collision remains enabled"),
		BasinSource->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	const FVector Elsewhere(-90000, 40000, -300);
	AlcoveTable->Source->AddWorldOffset(Elsewhere);
	BasinSource->AddWorldOffset(Elsewhere);
	Basin->SettleOnTable();
	TestTrue(TEXT("The same alcove elsewhere receives the same correction"),
		Basin->Parts[0]->GetComponentLocation().Equals(BasinPosition + Elsewhere + BasinCorrection, .001));
	BasinSource->AddWorldOffset(FVector(70, 0, 0));
	Basin->SettleOnTable();
	TestTrue(TEXT("A basin away from the table keeps its own placement"),
		Basin->Parts[0]->GetRelativeLocation().IsNearlyZero());
	AlcoveTable->GetOwner()->Destroy();
	const FVector JarPosition(3099955.45, -3157142.25, 5600.0);
	UAcAuthoredPropComponent* Jar = MakeSource(0x010017DC, JarPosition);
	Jar->Source->SetWorldRotation(FRotator(0, 177.57, 0));
	const FTransform JarSourceTransform = Jar->Source->GetComponentTransform();
	Jar->SettleOnTable();
	Jar->SettleOnTable();
	TestTrue(TEXT("Only the floating Glenden jar receives a non-accumulating floor correction"),
		Jar->Parts[0]->GetComponentLocation().Equals(JarPosition + FVector(0, 0, -29), .001));
	TestTrue(TEXT("Jar correction preserves the authoritative source transform"),
		Jar->Source->GetComponentTransform().Equals(JarSourceTransform));
	World->OriginLocation = FIntVector(3081526, -3160785, 0);
	Jar->Source->SetWorldLocation(JarPosition - FVector(World->OriginLocation));
	Jar->SettleOnTable();
	TestTrue(TEXT("Jar correction survives origin rebasing"),
		(Jar->Parts[0]->GetComponentLocation() + FVector(World->OriginLocation)).Equals(
			JarPosition + FVector(0, 0, -29), .001));
	Jar->Source->AddWorldOffset(FVector(10, 0, 0));
	Jar->SettleOnTable();
	TestTrue(TEXT("Another nearby jar retains its own placement"),
		Jar->Parts[0]->GetRelativeLocation().Equals(Jar->PartMount().GetLocation()));
	World->OriginLocation = FIntVector::ZeroValue;
	// Retail sets what stands on the stone dais at 1.00 m (667 daises: the stacked fountains' top tiers, candelabras),
	// over a retail top at 99.75: the drawn dais's top stands at 100 so they rest on it.
	UAcAuthoredPropComponent* Dais = MakeSource(0x02000275, FVector(1200, 0, 0));
	UStaticMesh* DaisMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_stone_dais_stone.SM_stone_dais_stone"));
	if (TestNotNull(TEXT("Authored stone dais"), DaisMesh))
	{
		Dais->Parts[0]->SetStaticMesh(DaisMesh);
		Dais->Parts[0]->SetRelativeTransform(Dais->PartMount());
		const double DaisTop = AcUtil::DrawnGeometryBox(*Dais->Parts[0]).Max.Z;
		TestTrue(FString::Printf(TEXT("Dais top %.3f stands where retail sets its goods"), DaisTop),
			DaisTop > 99.9 && DaisTop < 100.1);
	}
	// The candelabra on the dais (0x01D20104) floated 3 cm: the dais collides only through its hidden retail source,
	// whose top need not be the drawn one. It lands on the drawn top under its foot.
	Dais->Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Dais->Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
	Dais->Source->SetVisibility(false);
	Dais->Parts[0]->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Dais->Source->SetWorldLocation(FVector(1200, 0, 51));
	Dais->Parts[0]->SetStaticMesh(Cube);
	Dais->Parts[0]->SetRelativeTransform(FTransform(FVector(0, 0, -2)));
	UAcAuthoredPropComponent* Candelabra = MakeSource(0x02000105, FVector(1200, 0, 153));
	Candelabra->SettleOnTable();
	const double FootBottom = AcUtil::DrawnGeometryBox(*Candelabra->Parts[0]).Min.Z;
	TestTrue(FString::Printf(TEXT("Candelabra foot %.3f rests on the drawn dais, not its hidden source"), FootBottom),
		FootBottom > 98.95 && FootBottom < 99.2);
	Candelabra->SettleOnTable();
	TestTrue(TEXT("Candelabra support does not accumulate"),
		FMath::IsNearlyEqual(AcUtil::DrawnGeometryBox(*Candelabra->Parts[0]).Min.Z, FootBottom, .001));
	// Nothing drawn under the foot: it never lands on the hidden source alone.
	Dais->Parts[0]->SetVisibility(false);
	Candelabra->SettleOnTable();
	TestEqual(TEXT("Candelabra keeps its place over an undrawn hidden support"),
		Candelabra->Parts[0]->GetRelativeLocation().Z, Candelabra->PartMount().GetLocation().Z);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredBareGfxMountTest,
	"Mattekar.Rendering.AuthoredProps.BareGfxMount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Kits are fitted to their setup's Resting bake; a bare GfxObj placement draws in the GfxObj's
// own frame, where the retail grape bunch hangs from its stem (#3664).
bool FAcAuthoredBareGfxMountTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	auto Load = [World, Cube](uint32 Identity, const FVector& Position) -> UAcAuthoredPropComponent*
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Cube);
		Source->RegisterComponent();
		Source->SetWorldLocation(Position);
		UAcAuthoredPropComponent::Attach(*Source, Identity);
		UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
		Overlay->PrepareAssets();
		FlushAsyncLoading();
		return Overlay->PrepareAssets() && Overlay->LoadParts() ? Overlay : nullptr;
	};
	auto Bounds = [](const UAcAuthoredPropComponent& Overlay)
	{
		FBox Box(ForceInit);
		for (const UStaticMeshComponent* Part : Overlay.Parts)
		{
			Box += AcUtil::Lod0GeometryBox(*Part->GetStaticMesh()).TransformBy(Part->GetComponentTransform());
		}
		return Box;
	};
	// The closed book's kit (fitted lying, 0x02000153) stands up on a shelf as retail's 0x02000EEF does.
	UAcAuthoredPropComponent* LyingBook = Load(0x02000153, FVector(1000, 0, 0));
	UAcAuthoredPropComponent* StandingBook = Load(0x02000EEF, FVector(1500, 0, 0));
	if (TestNotNull(TEXT("The book kit loads lying"), LyingBook) &&
		TestNotNull(TEXT("The book kit loads standing"), StandingBook))
	{
		const FBox Lying = Bounds(*LyingBook);
		const FBox Standing = Bounds(*StandingBook);
		TestTrue(TEXT("The lying book is flat"), Lying.GetSize().Z < 10);
		TestTrue(FString::Printf(TEXT("The standing book is upright (%.1f tall)"), Standing.GetSize().Z),
			Standing.GetSize().Z > 30 && Standing.GetSize().Y < 10);
		TestTrue(FString::Printf(TEXT("The standing book stands on its origin (bottom %.2f)"), Standing.Min.Z),
			FMath::IsNearlyZero(Standing.Min.Z, 1.5));
	}
	// A dungeon hangs a long sword on its wall as the bare part (0x010002E9, Glenden Wood): the accepted item, baked
	// lying in its Setup's Resting frame, stands back up blade-up from the part's own origin, as retail draws it.
	UAcAuthoredPropComponent* WallSword = Load(0x010002E9, FVector(2000, 0, 150));
	if (TestNotNull(TEXT("The wall sword draws its accepted item"), WallSword))
	{
		const FBox Hung = Bounds(*WallSword);
		TestTrue(FString::Printf(TEXT("The wall sword hangs upright (%.1f tall)"), Hung.GetSize().Z),
			Hung.GetSize().Z > 70 && Hung.GetSize().X < 30 && Hung.GetSize().Y < 30);
		TestTrue(FString::Printf(TEXT("The wall sword rises from its part origin (bottom %.1f)"), Hung.Min.Z),
			Hung.Min.Z > 150 - 25 && Hung.Max.Z > 150 + 50);
	}
	UAcAuthoredPropComponent* Tabletop = Load(0x020000F3, FVector::ZeroVector);
	UAcAuthoredPropComponent* Hanging = Load(0x0100067B, FVector(500, 0, 200));
	if (TestNotNull(TEXT("Saved grapes load on their setup"), Tabletop) &&
		TestNotNull(TEXT("Saved grapes load on the bare GfxObj"), Hanging))
	{
		const FBox Lying = Bounds(*Tabletop);
		TestTrue(TEXT("The setup's bunch lies on its side from its origin"),
			Lying.GetSize().Y > 2 * Lying.GetSize().Z && FMath::IsNearlyZero(Lying.Min.Z, 1.));
		// Support must add to the mount, not replace it.
		Hanging->SettleOnTable();
		const FBox Hung = Bounds(*Hanging);
		// Its length is the vertical (the Meshy bunch's leaves make it broader than the old kit's 2:1).
		TestTrue(TEXT("The bare bunch hangs with its long axis down"),
			Hung.GetSize().Z > Hung.GetSize().Y && Hung.GetSize().Z > Hung.GetSize().X);
		TestTrue(TEXT("The bare bunch hangs below its stem at the GfxObj origin"),
			Hung.Min.Z < 200 - 35 && Hung.Max.Z < 200 + 30);
	}
	// The coffin lid's kit is fitted standing (0x0200111D); retail lays the same lid flat as 0x020009AB and as its bare
	// part, in the part's own frame (#4427).
	UAcAuthoredPropComponent* StandingLid = Load(0x0200111D, FVector(3000, 0, 0));
	UAcAuthoredPropComponent* LyingLid = Load(0x020009AB, FVector(3500, 0, 0));
	UAcAuthoredPropComponent* BareLid = Load(0x01002001, FVector(4000, 0, 0));
	if (TestNotNull(TEXT("The lid loads standing"), StandingLid) && TestNotNull(TEXT("The lid loads lying"), LyingLid) &&
		TestNotNull(TEXT("The lid loads on its bare part"), BareLid))
	{
		TestTrue(FString::Printf(TEXT("The fitted lid stands (%.1f tall)"), Bounds(*StandingLid).GetSize().Z),
			Bounds(*StandingLid).GetSize().Z > 200);
		for (const UAcAuthoredPropComponent* Lid : {LyingLid, BareLid})
		{
			const FBox Lying = Bounds(*Lid);
			TestTrue(FString::Printf(TEXT("0x%08X lies flat (%.1f tall, %.1f long)"), Lid->Identity, Lying.GetSize().Z,
				Lying.GetSize().GetMax()), Lying.GetSize().Z < 80 && Lying.GetSize().GetMax() > 200);
		}
	}
	// Retail's toppled bookcase 0x02000BAF places a copy of the bookcase's GfxObj under another id (0x0100281A, its
	// collision stripped) on its back (#4882): the kit lies down with it, as a twin on the same part would.
	UAcAuthoredPropComponent* Upright = Load(0x02000183, FVector(5000, 0, 0));
	UAcAuthoredPropComponent* Toppled = Load(0x02000BAF, FVector(5500, 0, 0));
	if (TestNotNull(TEXT("The bookcase loads upright"), Upright) && TestNotNull(TEXT("The bookcase loads toppled"), Toppled))
	{
		TestTrue(FString::Printf(TEXT("The fitted bookcase stands (%.1f tall)"), Bounds(*Upright).GetSize().Z),
			Bounds(*Upright).GetSize().Z > 150);
		const FBox Lying = Bounds(*Toppled);
		TestTrue(FString::Printf(TEXT("The toppled bookcase lies on its back (%.1f tall, %.1f long)"), Lying.GetSize().Z,
			Lying.GetSize().GetMax()), Lying.GetSize().Z < 60 && Lying.GetSize().GetMax() > 150);
	}
	// A twin Setup scales its part: 0x02000EE8 lays the Gharu'ndim rug's part at 1.5x, and the kit follows (#4882).
	UAcAuthoredPropComponent* Rug = Load(0x02000E8A, FVector(6000, 0, 0));
	UAcAuthoredPropComponent* LargeRug = Load(0x02000EE8, FVector(7000, 0, 0));
	if (TestNotNull(TEXT("The rug loads"), Rug) && TestNotNull(TEXT("The larger rug loads"), LargeRug))
	{
		const double Ratio = Bounds(*LargeRug).GetSize().GetMax() / Bounds(*Rug).GetSize().GetMax();
		TestTrue(FString::Printf(TEXT("The larger rug is 1.5x the rug (%.2f)"), Ratio), FMath::IsNearlyEqual(Ratio, 1.5, .02));
	}
	// The open railing's kit was fitted to its bare part (0x010007C4); its twin Setup 0x020003B3 lifts that part 0.5 m in
	// its own frame (#4283). The twin's kit rises with it and the bare railing stays where it stood: a kit fitted to a
	// role's bare part is not re-fitted to a twin Setup listed after it.
	UAcAuthoredPropComponent* BareRailing = Load(0x010007C4, FVector(8000, 0, 0));
	UAcAuthoredPropComponent* TwinRailing = Load(0x020003B3, FVector(9000, 0, 0));
	if (TestNotNull(TEXT("The railing loads on its bare part"), BareRailing) &&
		TestNotNull(TEXT("The railing loads on its twin Setup"), TwinRailing))
	{
		const double Lift = Bounds(*TwinRailing).Min.Z - Bounds(*BareRailing).Min.Z;
		TestTrue(FString::Printf(TEXT("The twin railing stands 50 cm above the bare one (%.1f)"), Lift),
			FMath::IsNearlyEqual(Lift, 50., 1.));
		TestTrue(TEXT("The bare railing keeps its own frame"),
			UAcAuthoredPropComponent::RestingMount(0x010007C4).Equals(FTransform::Identity, 0.01));
		TestTrue(TEXT("The twin railing mounts on its Setup's part frame, 50 cm up"),
			UAcAuthoredPropComponent::RestingMount(0x020003B3).GetTranslation().Equals(FVector(0, 0, 50), 0.5));
	}
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBareFixtureLightTest,
	"Mattekar.Rendering.AuthoredProps.BareFixtureLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A chandelier placed as its bare part (0x01000622) hangs it 1.77 m above where its setup's origin would stand; it
// takes that setup's light (AcAuthoredProp::EffectsSetup), set where the setup would put it (#4427).
bool FAcBareFixtureLightTest::RunTest(const FString& Parameters)
{
	constexpr uint32 BarePart = 0x01000622;
	const uint32 Setup = AcAuthoredProp::EffectsSetup(BarePart);
	TestEqual(TEXT("The bare chandelier is lit as its setup"), Setup, 0x02000081u);
	TestEqual(TEXT("Any other placement keeps its own"), AcAuthoredProp::EffectsSetup(0x02000081), 0x02000081u);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->RegisterComponent();
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	FAcLight Native{};
	Native.AcOffset = FVector(.1, .2, 1.5);
	Native.Color = FLinearColor(1, .6f, .3f);
	Native.Intensity = 100;
	Native.FalloffM = 6;
	Assets->SetupLightDefs.Add(Setup, {Native});
	UAcSetupLightService* Service = NewObject<UAcSetupLightService>();
	Service->Initialize(Assets);
	TArray<TWeakObjectPtr<ULightComponent>> Lights;
	Service->AttachSetupLights(Actor, Setup, true, &Lights, false, true, false, 0, BarePart);
	if (!TestEqual(TEXT("The setup's light"), Lights.Num(), 1)) { return false; }
	TestEqual(TEXT("Its remastered replacement is looked up under the bare part"),
		Service->SpawnedLights.Last().ReplacementModelId(), BarePart);
	const FVector Location = Lights[0]->GetRelativeLocation();
	TestTrue(FString::Printf(TEXT("It burns 1.77 m below the setup's place, under the bare part (%s)"), *Location.ToString()),
		Location.Equals(FVector(10, -20, 150 - 177), .5));
	Service->UpdateSpawnedLights();
	TestTrue(TEXT("A policy pass keeps it there"), Lights[0]->GetRelativeLocation().Equals(Location, .5));
	// Drawn remastered, it takes the chandelier's own light (AcFixtureLight::WarmHexChandelier), whose emitter among
	// the flames is set from the setup's origin: 58 cm over it, so 119 cm under the bare part.
	UAcAuthoredPropComponent::Attach(*Source, BarePart);
	UAcAuthoredPropComponent* Chandelier = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("The bare chandelier takes the kit"), Chandelier)) { return false; }
	Chandelier->PrepareAssets();
	FlushAsyncLoading();
	if (!TestTrue(TEXT("The chandelier kit loads"), Chandelier->PrepareAssets() && Chandelier->LoadParts())) { return false; }
	Chandelier->bApplied = true;
	Chandelier->Parts[0]->SetVisibility(true);
	Actor->Tags.Add(AcFixtureLight::WarmChandelierTag);
	Service->UpdateSpawnedLights();
	TestTrue(FString::Printf(TEXT("Its profiled light hangs among the flames (%s)"), *Lights[0]->GetRelativeLocation().ToString()),
		Lights[0]->GetRelativeLocation().Equals(FVector(0, 0, 58 - 177), .5));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWallLanternLightTest,
	"Mattekar.Rendering.AuthoredProps.WallLanternLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWallLanternLightTest::RunTest(const FString& Parameters)
{
	const AcWorldSet::FScopedRetailWorldForTest RetailWorld;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* Actor = World->SpawnActor<AActor>();
	auto* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
	Source->RegisterComponent();
	const auto* OriginalBody = Source->GetBodySetup();
	AcHoltburgTradeProps::Attach(*Source, 0x020001BE);
	TestNull(TEXT("Hanging lantern has no competing town replacement"),
		Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	UAcAuthoredPropComponent::Attach(*Source, 0x020001BE);
	auto* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Hanging lantern uses the shared authored owner"), Overlay))
	{ World->DestroyWorld(false); return false; }
	Overlay->PrepareAssets();
	FlushAsyncLoading();
	TestTrue(TEXT("Saved lantern assets prepared"), Overlay->PrepareAssets());
	TestTrue(TEXT("Saved lantern parts load"), Overlay->LoadParts());
	TestEqual(TEXT("Approved lantern assembly is reused"), Overlay->Parts.Num(), 5);
	TestTrue(TEXT("Original collision body preserved"), Source->GetBodySetup() == OriginalBody);
	TestEqual(TEXT("Original collision mode preserved"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	TestEqual(TEXT("Original camera response preserved"), Source->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	TestEqual(TEXT("Lamp follows each lighting frame"), Overlay->GetComponentTickInterval(), 0.f);
	auto* Light = NewObject<UPointLightComponent>(Actor);
	Actor->AddInstanceComponent(Light);
	// Retail's light point: the top of the lantern, above the authored flame.
	const FVector NativeLightLocation(-10.f, 0.f, 31.f);
	Light->SetupAttachment(Source);
	Light->SetRelativeLocation(NativeLightLocation);
	Light->RegisterComponent();
	Light->SetIntensity(180.f);
	Overlay->UpdateLamp();
	const FVector FlameCentre = AcUtil::DrawnGeometryBox(*Overlay->Parts[4]).GetCenter();
	const FRotator NativeRotation = Light->GetRelativeRotation();
	Overlay->ApplyLightProfile(true);
	TestNotNull(TEXT("The housing shades its light"), Light->IESTexture.Get());
	TestTrue(TEXT("The shaded light looks straight down its lamp"), Light->GetForwardVector().Equals(FVector::DownVector, .001));
	TestTrue(TEXT("Fixture light comes from the authored flame"), Light->GetComponentLocation().Equals(FlameCentre, 0.1));
	TestTrue(TEXT("The flame is not at retail's light point"),
		!FlameCentre.Equals(Source->GetComponentTransform().TransformPosition(NativeLightLocation), 1.0));
	for (UStaticMeshComponent* Part : Overlay->Parts)
	{
		TestEqual(TEXT("Glow follows source light"), Part->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::LampGlow], .5f);
		TestFalse(TEXT("Housing does not shadow its own emitter"), Part->CastShadow);
		TestEqual(TEXT("Replacement adds no collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestTrue(TEXT("Lantern stays at the source placement"),
			Part->GetAttachParent() == Source && Part->GetRelativeTransform().Equals(FTransform::Identity));
	}
	// The setup-light service reapplies fixture treatment after component ticks,
	// including during exposure transitions. It must not overwrite LampGlow or
	// restore shadows on the authored housing, but must still treat the source.
	IConsoleVariable* Emissive = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LightFixtureEmissive"));
	IConsoleVariable* ShadowGate = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.LightFixtureShadowMaxBoundsM"));
	const float OldEmissive = Emissive->GetFloat(), OldShadowGate = ShadowGate->GetFloat();
	const EConsoleVariableFlags OldEmissiveFlags = Emissive->GetFlags(), OldShadowFlags = ShadowGate->GetFlags();
	ON_SCOPE_EXIT
	{
		Emissive->Set(OldEmissive, ECVF_SetByConsole);
		Emissive->SetFlags(OldEmissiveFlags);
		ShadowGate->Set(OldShadowGate, ECVF_SetByConsole);
		ShadowGate->SetFlags(OldShadowFlags);
	};
	Emissive->Set(200.f, ECVF_SetByConsole);
	ShadowGate->Set(1.5f, ECVF_SetByConsole);
	// A housing-scale part its prop keeps shadowless (a glowing mushroom's cap, #4283) carries no LampGlow tag:
	// the pass must not hand it a shadow on restore.
	auto* Shadowless = NewObject<UStaticMeshComponent>(Actor);
	Actor->AddInstanceComponent(Shadowless);
	Shadowless->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Shadowless->SetupAttachment(Source);
	Shadowless->RegisterComponent();
	Shadowless->SetCastShadow(false);
	auto* SetupLights = NewObject<UAcSetupLightService>();
	for (bool bActive : {true, false, true})
	{
		SetupLights->ApplyFixtureHousingTreatment(Actor, bActive);
		for (UStaticMeshComponent* Part : Overlay->Parts)
		{
			TestEqual(TEXT("Fixture apply/restore preserves sampled glow"), Part->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::LampGlow], .5f);
			TestFalse(TEXT("Fixture apply/restore preserves authored shadow policy"), Part->CastShadow);
		}
		TestFalse(TEXT("Fixture apply/restore keeps a shadowless part shadowless"), Shadowless->CastShadow);
		TestEqual(TEXT("Source housing keeps normal shadow treatment"), bool(Source->CastShadow), !bActive);
		TestEqual(TEXT("Source housing keeps normal glow treatment"), Source->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::FixtureGlow] > 0.f, bActive);
	}
	Light->SetIntensity(720.f);
	Overlay->UpdateLamp();
	for (UStaticMeshComponent* Part : Overlay->Parts)
	{ TestEqual(TEXT("Bright flicker peaks are not flattened"), Part->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::LampGlow], 2.f); }
	Light->SetVisibility(false);
	Overlay->UpdateLamp();
	for (UStaticMeshComponent* Part : Overlay->Parts)
	{ TestEqual(TEXT("Hidden light extinguishes glass and flame"), Part->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::LampGlow], 0.f); }
	TestEqual(TEXT("Source intensity remains authoritative"), Light->Intensity, 720.f);
	TInlineComponentArray<UPointLightComponent*> Lights(Actor);
	TestEqual(TEXT("No new fixture lights"), Lights.Num(), 1);
	Overlay->Restore();
	TestNull(TEXT("Retail lantern is lit all round again"), Light->IESTexture.Get());
	TestTrue(TEXT("Retail light turns back"), Light->GetRelativeRotation().Equals(NativeRotation, .01));
	TestTrue(TEXT("Retail lantern lights from its own light point again"),
		Light->GetRelativeLocation().Equals(NativeLightLocation, 0.01));
	Overlay->DestroyComponent();
	// Held on ironwork (#10209), the lantern draws at its hold with its light in its flame; retail's keeps its place.
	const FTransform Native = Source->GetComponentTransform();
	const FTransform Held(FRotator(0., 180., 0.), Native.GetLocation() + FVector(0., 30., -35.));
	UAcAuthoredPropComponent::Attach(*Source, 0x020001BD);
	UAcAuthoredPropComponent::HoldLantern(*Source, EAcLanternFixing::Bracket, Held);
	auto* HeldLantern = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	Light->SetVisibility(true);
	HeldLantern->PrepareAssets();
	FlushAsyncLoading();
	HeldLantern->Present(0.f, true, true);
	if (TestEqual(TEXT("A held lantern draws its bracket"), HeldLantern->LanternIronwork.Num(), 1) && HeldLantern->Parts.Num() == 5)
	{
		TestTrue(TEXT("The lantern stands at its hold"), HeldLantern->Parts[0]->GetComponentTransform().Equals(Held, 0.1));
		TestTrue(TEXT("Its bracket too"), HeldLantern->LanternIronwork[0]->GetComponentTransform().Equals(Held, 0.1) &&
			HeldLantern->LanternIronwork[0]->IsVisible());
		TestTrue(TEXT("Its light burns in its flame"),
			Light->GetComponentLocation().Equals(AcUtil::DrawnGeometryBox(*HeldLantern->Parts[4]).GetCenter(), 0.1));
		HeldLantern->Restore();
		TestTrue(TEXT("Retail's lantern has not moved"), Source->GetComponentTransform().Equals(Native) &&
			Light->GetRelativeLocation().Equals(NativeLightLocation, 0.01));
		TestFalse(TEXT("Retail's lantern has no bracket"), HeldLantern->LanternIronwork[0]->IsVisible());
	}
	UAcAuthoredPropComponent::Attach(*Source, 0x02000355);
	TestFalse(TEXT("Dressed as another prop, it is no longer held"), HeldLantern->LanternHeld.IsSet());
	HeldLantern->DestroyComponent();
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChandelierFireTest,
	"Mattekar.Rendering.AuthoredProps.ChandelierFire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChandelierFireTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->RegisterComponent();
	Source->SetWorldLocation(FVector(100, 200, 300));
	UAcAuthoredPropComponent* Prop = NewObject<UAcAuthoredPropComponent>(Actor);
	Actor->AddInstanceComponent(Prop);
	Prop->RegisterComponent();
	Prop->Source = Source;
	Prop->Identity = 0x02000081;
	Prop->PrepareAssets();
	FlushAsyncLoading();
	TestTrue(TEXT("The chandelier's assets resolve"), Prop->PrepareAssets());
	TestTrue(TEXT("The chandelier loads"), Prop->LoadParts());
	// One kit fire stands on the fuel of each of the six cups.
	TArray<UAcFireComponent*> Fires;
	if (TestNotNull(TEXT("The cups carry the fires"), Prop->FlameCups.Get()))
	{
		for (USceneComponent* Child : Prop->FlameCups->GetAttachChildren())
		{
			if (UAcFireComponent* Fire = Cast<UAcFireComponent>(Child)) { Fires.Add(Fire); }
		}
		if (TestEqual(TEXT("A fire per cup"), Fires.Num(), 6))
		{
			for (const auto& Cup : AcFire::ChandelierCups)
			{
				const FVector Fuel = Source->GetComponentTransform().TransformPosition(
					FVector(Cup[0], Cup[1], 0) + AcFire::Chandelier().Base);
				TestTrue(*FString::Printf(TEXT("A fire on the cup at %.0f, %.0f"), Cup[0], Cup[1]),
					Fires.ContainsByPredicate([&Fuel](const UAcFireComponent* Fire)
					{
						return Fire->GetComponentLocation().Equals(Fuel, .01);
					}));
			}
		}
		// Without its own lit emitters (none here) the cups stay dark.
		Prop->UpdateFlames(true);
		TestFalse(TEXT("No lit flame, no fire"), Prop->FlameCups->IsVisible());
	}
	Prop->ClearParts();
	TestNull(TEXT("Clearing the parts drops the cups"), Prop->FlameCups.Get());
	for (const UAcFireComponent* Fire : Fires)
	{
		TestFalse(TEXT("Clearing the parts retires each fire"), IsValid(Fire) && Fire->IsRegistered());
	}
	// Instanced scenery's emitters are not tied to its instances: it keeps the retail flame.
	AActor* Scenery = World->SpawnActor<AActor>();
	UInstancedStaticMeshComponent* Instanced = NewObject<UInstancedStaticMeshComponent>(Scenery);
	Scenery->SetRootComponent(Instanced);
	Instanced->RegisterComponent();
	Instanced->AddInstance(FTransform(FVector(0, 0, 400)), false);
	UAcAuthoredPropComponent* SceneryProp = NewObject<UAcAuthoredPropComponent>(Scenery);
	Scenery->AddInstanceComponent(SceneryProp);
	SceneryProp->RegisterComponent();
	SceneryProp->Source = Instanced;
	SceneryProp->Identity = 0x02000081;
	TestTrue(TEXT("Instanced chandeliers load"), SceneryProp->LoadParts());
	TestNull(TEXT("Instanced chandeliers carry no kit fire"), SceneryProp->FlameCups.Get());
	SceneryProp->ClearParts();
	World->DestroyWorld(false);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredFloorDecorationLiftTest,
	"Mattekar.Rendering.AuthoredProps.FloorDecorationLift",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredFloorDecorationLiftTest::RunTest(const FString& Parameters)
{
	// The Gharu'ndim rug (0x02000E8A) in a furnished chamber: retail draws it as a flat plane on the native floor, so
	// the chamber lifts flat decorations onto its kit floor. A retail copy lifted over the thin authored rug showed
	// through it; the placed prop rises instead, now and when its parts load later.
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Rug = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Rug);
	Rug->SetStaticMesh(Plane);
	Rug->RegisterComponent();
	Rug->SetWorldTransform(FTransform(FRotator(0, 37, 0), FVector(300, 200, 1)));
	UAcAuthoredPropComponent::Attach(*Rug, 0x02000E8A);
	UAcAuthoredPropComponent* Overlay = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("The rug has a placed prop"), Overlay))
	{
		World->DestroyWorld(false);
		return false;
	}
	UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Actor);
	Part->SetupAttachment(Rug);
	Part->SetStaticMesh(Plane);
	Part->RegisterComponent();
	Overlay->Parts.Add(Part);
	const double Before = Part->GetComponentLocation().Z;
	TArray<UStaticMeshComponent*> Components;
	Actor->GetComponents(Components);
	const int32 Drawn = Components.Num();
	TestTrue(TEXT("The claimed rug is taken by the chamber"), AcFurnishedChamber::AttachFloorDecoration(*Rug, 0.0));
	Actor->GetComponents(Components);
	TestEqual(TEXT("No retail copy is drawn over the placed rug"), Components.Num(), Drawn);
	TestTrue(TEXT("The placed rug rises a centimetre onto the kit floor"),
		FMath::IsNearlyEqual(Part->GetComponentLocation().Z, Before + 1.0, .001));
	TestFalse(TEXT("A second pass lifts it no further"), AcFurnishedChamber::AttachFloorDecoration(*Rug, 0.0));
	TestTrue(TEXT("Still a centimetre up"), FMath::IsNearlyEqual(Part->GetComponentLocation().Z, Before + 1.0, .001));
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredPropClaimsRestingSourceTest,
	"Mattekar.Rendering.AuthoredProps.ClaimsRestingSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredPropClaimsRestingSourceTest::RunTest(const FString& Parameters)
{
	// A placed prop owns a resting object and a Remastered item draws it once held (AcItemReplacementComponent).
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* Actor = World->SpawnActor<AActor>();
	auto* Mug = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Mug);
	Mug->RegisterComponent();
	auto* Other = NewObject<UStaticMeshComponent>(Actor);
	Other->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Mug, 0x020000E9);
	UAcAuthoredPropComponent::Attach(*Other, 0x02000001);
	TestTrue(TEXT("A resting mug is the placed prop's"), UAcAuthoredPropComponent::ClaimsRestingSource(*Mug));
	TestFalse(TEXT("A model with no placed prop is not claimed"), UAcAuthoredPropComponent::ClaimsRestingSource(*Other));
	UAcAuthoredPropComponent::Attach(*Mug, 0x020000E9, false);
	TestFalse(TEXT("A held mug is the item's"), UAcAuthoredPropComponent::ClaimsRestingSource(*Mug));
	UAcAuthoredPropComponent::Attach(*Mug, 0x020000E9, true, true);
	TestFalse(TEXT("A no-draw mug is nobody's"), UAcAuthoredPropComponent::ClaimsRestingSource(*Mug));
	UAcAuthoredPropComponent::Attach(*Mug, 0x020000E9, true, false);
	TestTrue(TEXT("Set down again, it is the placed prop's"), UAcAuthoredPropComponent::ClaimsRestingSource(*Mug));
	// A room-scoped remaster (the Gharu'ndim rooms' amphora and bench) takes the source back from the placed prop.
	UAcAuthoredPropComponent::Release(*Mug);
	TestFalse(TEXT("A released source is nobody's"), UAcAuthoredPropComponent::ClaimsRestingSource(*Mug));
	TestTrue(TEXT("A released source draws again"), Mug->IsVisible());
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLibraryCaseTest,
	"Mattekar.Rendering.AuthoredProps.LibraryCases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLibraryCaseTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->RegisterComponent();
	const auto CheckBank = [&](uint32 Setup, uint32 Model, double Spacing)
	{
		const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(Setup);
		TestTrue(TEXT("Placed and spawned cases share a role"),
			Role == AcAuthoredProp::ERole::Bookcase && Role == AcAuthoredProp::Role(Model));
		TSet<FString> Stacks;
		const FRotator Rotation(0.0, 45.0, 0.0);
		for (int32 Index = -2; Index <= 1; ++Index)
		{
			Source->SetWorldLocationAndRotation(Rotation.RotateVector(FVector(Spacing * Index, 0, 0)), Rotation);
			const TArray<FString> Parts = AcAuthoredPropCatalog::PropParts(Setup, nullptr, *Source);
			if (!TestTrue(TEXT("Same shelves from setup or bare model"),
				!Parts.IsEmpty() && Parts == AcAuthoredPropCatalog::PropParts(Model, nullptr, *Source)))
			{
				return;
			}
			Stacks.Add(Parts.Last());
			for (const FString& Part : Parts)
			{
				const FString Path = AcAuthoredPropCatalog::PropAsset(Role, Part);
				TestNotNull(*Path, LoadObject<UStaticMesh>(nullptr, *Path));
			}
		}
		TestEqual(TEXT("Four adjacent cases in a rotated bank look distinct"), Stacks.Num(), 4);
	};
	CheckBank(0x0200096C, 0x01001EE3, 165.0);
	CheckBank(0x02001205, 0x0100357A, 198.0);
	TestTrue(TEXT("History Shelf takes the same kit on a server rig"), AcAuthoredProp::HasSkeletalSource(0x0200096C));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredToppledBookcaseTest,
	"Mattekar.Rendering.AuthoredProps.ToppledBookcases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredToppledBookcaseTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* Actor = World->SpawnActor<AActor>();
	auto MakeSource = [&](const FVector& Location)
	{
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Source->SetWorldLocation(Location);
		Source->RegisterComponent();
		return Source;
	};

	// Upright bookcase keeps its four-variant frame + four-shelf split untouched.
	UStaticMeshComponent* Upright = MakeSource(FVector(5000, 0, 0));
	const TArray<FString> UprightParts = AcAuthoredPropCatalog::PropParts(0x02000183, nullptr, *Upright);
	TestEqual(TEXT("Upright bookcase keeps 5 handmade parts"), UprightParts.Num(), 5);
	TestTrue(TEXT("Upright frame uses Handmade_*_Frame"), UprightParts.Num() > 0 && UprightParts[0].StartsWith(TEXT("Handmade_")) && UprightParts[0].EndsWith(TEXT("_Frame")));

	// Leaning (02000BB0) and on-its-side (02000BB1) reuse Handmade_0_Frame + pose-matched baked books.
	const TArray<FString> Bb0Parts = AcAuthoredPropCatalog::PropParts(0x02000BB0, nullptr, *Upright);
	TestEqual(TEXT("BB0 returns 2 parts"), Bb0Parts.Num(), 2);
	TestEqual(TEXT("BB0 reuses Handmade_0_Frame"), Bb0Parts[0], FString(TEXT("Handmade_0_Frame")));
	TestEqual(TEXT("BB0 uses Handmade_BB0"), Bb0Parts[1], FString(TEXT("Handmade_BB0")));

	const TArray<FString> Bb1Parts = AcAuthoredPropCatalog::PropParts(0x02000BB1, nullptr, *Upright);
	TestEqual(TEXT("BB1 returns 2 parts"), Bb1Parts.Num(), 2);
	TestEqual(TEXT("BB1 reuses Handmade_0_Frame"), Bb1Parts[0], FString(TEXT("Handmade_0_Frame")));
	TestEqual(TEXT("BB1 uses Handmade_BB1"), Bb1Parts[1], FString(TEXT("Handmade_BB1")));

	// Fallen (02000BAF) picks two distinct layouts for shared room 02C2's paired placements, invariant to world-origin shift.
	UStaticMeshComponent* Room02C2A = MakeSource(FVector(2200542.0, -25680.5, 0.5));
	UStaticMeshComponent* Room02C2B = MakeSource(FVector(2200446.5, -25156.1, 0.5));
	const TArray<FString> BafA = AcAuthoredPropCatalog::PropParts(0x02000BAF, nullptr, *Room02C2A);
	const TArray<FString> BafB = AcAuthoredPropCatalog::PropParts(0x02000BAF, nullptr, *Room02C2B);
	TestEqual(TEXT("BAF A returns 2 parts"), BafA.Num(), 2);
	TestEqual(TEXT("BAF B returns 2 parts"), BafB.Num(), 2);
	TestEqual(TEXT("BAF A reuses Handmade_0_Frame"), BafA[0], FString(TEXT("Handmade_0_Frame")));
	TestNotEqual(TEXT("Shared room 02C2 paired BAF cases pick different layouts"), BafA[1], BafB[1]);

	// Shifting OriginLocation + component location by equal/opposite amounts keeps the exact same choice.
	const FIntVector Shift(19200, -38400, 0);
	World->OriginLocation = Shift;
	Room02C2A->SetWorldLocation(FVector(2200542.0, -25680.5, 0.5) - FVector(Shift));
	const TArray<FString> BafAShifted = AcAuthoredPropCatalog::PropParts(0x02000BAF, nullptr, *Room02C2A);
	TestEqual(TEXT("BAF layout choice is invariant to world-origin shift"), BafAShifted[1], BafA[1]);

	// All four new meshes resolve and load cleanly from Bookcase4174.
	for (const TCHAR* Part : {TEXT("Handmade_BAF_0"), TEXT("Handmade_BAF_1"), TEXT("Handmade_BB0"), TEXT("Handmade_BB1")})
	{
		const FString AssetPath = AcAuthoredPropCatalog::PropAsset(AcAuthoredProp::ERole::Bookcase, Part);
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *AssetPath);
		TestNotNull(*FString::Printf(TEXT("Mesh %s loads"), *AssetPath), Mesh);
		if (Mesh)
		{
			TestTrue(*FString::Printf(TEXT("Mesh %s has 4 LODs"), *AssetPath), Mesh->GetNumLODs() >= 4);
		}
	}

	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFixtureGlowEffectsOriginalTest,
	"Mattekar.Rendering.AuthoredProps.FixtureGlowEffectsOriginal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFixtureGlowEffectsOriginalTest::RunTest(const FString& Parameters)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Basic cube mesh"), Cube)) { return false; }

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }

	auto SpawnProp = [&](uint32 Identity) -> UAcAuthoredPropComponent*
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Cube);
		Source->RegisterComponent();
		UAcAuthoredPropComponent::Attach(*Source, Identity);
		UAcAuthoredPropComponent* Prop = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
		if (Prop)
		{
			Prop->PrepareAssets();
			FlushAsyncLoading();
		}
		return Prop;
	};

	auto ReadHeat = [&](const UAcAuthoredPropComponent& Prop) -> float
	{
		if (Prop.HeatMaterials.IsEmpty() || !Prop.HeatMaterials[0]) { return -1.f; }
		float Value = -1.f;
		Prop.HeatMaterials[0]->GetScalarParameterValue(FMaterialParameterInfo(TEXT("HeatEnabled")), Value);
		return Value;
	};

	// Gharu'ndim Smith Furnace: coal glow stays lit with Effects Original, clears in Classic (#10587).
	if (UAcAuthoredPropComponent* Furnace = SpawnProp(0x0200033C))
	{
		Furnace->Present(0.f, true, true);
		TestEqual(TEXT("Furnace glows with Effects Remastered"), ReadHeat(*Furnace), 1.f);
		TestFalse(TEXT("Furnace hides source in World Art Remastered"), Furnace->Source->IsVisible());
		Furnace->Present(0.f, true, false);
		TestEqual(TEXT("Furnace keeps glowing with Effects Original (#10587)"), ReadHeat(*Furnace), 1.f);
		Furnace->Present(0.f, false, false);
		TestEqual(TEXT("Furnace clears glow in World Art Classic"), ReadHeat(*Furnace), 0.f);
		TestTrue(TEXT("Furnace restores source in World Art Classic"), Furnace->Source->IsVisible());
		Furnace->DestroyComponent();
	}

	// Sho Forge: per-primitive coal glow stays lit with Effects Original, clears in Classic (#10587).
	if (UAcAuthoredPropComponent* ShoForge = SpawnProp(0x010009CD))
	{
		auto ReadPrimHeat = [&]() -> float
		{
			if (ShoForge->Parts.IsEmpty()) { return -1.f; }
			const TArray<float>& Data = ShoForge->Parts[0]->GetCustomPrimitiveData().Data;
			return Data.IsValidIndex(AcPrimitiveDataSlots::HeatEnabled) ? Data[AcPrimitiveDataSlots::HeatEnabled] : -1.f;
		};
		ShoForge->Present(0.f, true, true);
		TestEqual(TEXT("Sho forge glows with Effects Remastered"), ReadPrimHeat(), 1.f);
		ShoForge->Present(0.f, true, false);
		TestEqual(TEXT("Sho forge keeps glowing with Effects Original (#10587)"), ReadPrimHeat(), 1.f);
		ShoForge->Present(0.f, false, false);
		TestEqual(TEXT("Sho forge clears glow in World Art Classic"), ReadPrimHeat(), 0.f);
		TestTrue(TEXT("Sho forge restores source in World Art Classic"), ShoForge->Source->IsVisible());
		ShoForge->DestroyComponent();
	}

	// Swamp Fireplace hearth: embers keep glowing with Effects Original while added HearthFire hides (#10587).
	if (UAcAuthoredPropComponent* Hearth = SpawnProp(0x02000344))
	{
		Hearth->Present(0.f, true, true);
		TestTrue(TEXT("Swamp hearth embers glow with Effects Remastered"), FMath::IsNearlyEqual(ReadHeat(*Hearth), 0.2f, 0.01f));
		Hearth->Present(0.f, true, false);
		TestTrue(TEXT("Swamp hearth embers keep glowing with Effects Original (#10587)"), FMath::IsNearlyEqual(ReadHeat(*Hearth), 0.2f, 0.01f));
		if (Hearth->HearthFire)
		{
			TestFalse(TEXT("Swamp hearth hides added HearthFire under Effects Original (no double flames)"),
				Hearth->HearthFire->IsVisible());
		}
		Hearth->Present(0.f, false, false);
		TestEqual(TEXT("Swamp hearth clears glow in World Art Classic"), ReadHeat(*Hearth), 0.f);
		TestTrue(TEXT("Swamp hearth restores source in World Art Classic"), Hearth->Source->IsVisible());
		Hearth->DestroyComponent();
	}

	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredUndeadSlabTest,
	"Mattekar.Rendering.AuthoredProps.UndeadSlab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredUndeadSlabTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("0x0200037B routes to UndeadSlab"),
		AcAuthoredProp::Role(0x0200037Bu), AcAuthoredProp::ERole::UndeadSlab);
	TestEqual(TEXT("0x0200088B exact duplicate routes to UndeadSlab"),
		AcAuthoredProp::Role(0x0200088Bu), AcAuthoredProp::ERole::UndeadSlab);
	TestEqual(TEXT("0x0200037C routes to UndeadProne2"),
		AcAuthoredProp::Role(0x0200037Cu), AcAuthoredProp::ERole::UndeadProne2);
	TestEqual(TEXT("0x0200088C exact duplicate routes to UndeadProne2"),
		AcAuthoredProp::Role(0x0200088Cu), AcAuthoredProp::ERole::UndeadProne2);
	TestEqual(TEXT("0x0200037A routes to UndeadSupine1"),
		AcAuthoredProp::Role(0x0200037Au), AcAuthoredProp::ERole::UndeadSupine1);
	TestEqual(TEXT("0x0200088A exact duplicate routes to UndeadSupine1"),
		AcAuthoredProp::Role(0x0200088Au), AcAuthoredProp::ERole::UndeadSupine1);
	TestEqual(TEXT("0x02000379 routes to UndeadSupine2"),
		AcAuthoredProp::Role(0x02000379u), AcAuthoredProp::ERole::UndeadSupine2);
	TestEqual(TEXT("0x02000889 exact duplicate routes to UndeadSupine2"),
		AcAuthoredProp::Role(0x02000889u), AcAuthoredProp::ERole::UndeadSupine2);

	const TPair<AcAuthoredProp::ERole, const TCHAR*> CorpseMeshes[] = {
		{AcAuthoredProp::ERole::UndeadSlab, TEXT("undead_slab")},
		{AcAuthoredProp::ERole::UndeadProne2, TEXT("undead_prone_2")},
		{AcAuthoredProp::ERole::UndeadSupine1, TEXT("undead_supine_1")},
		{AcAuthoredProp::ERole::UndeadSupine2, TEXT("undead_supine_2")},
	};
	for (const auto& Entry : CorpseMeshes)
	{
		const FString AssetPath = AcAuthoredPropCatalog::PropAsset(Entry.Key, Entry.Value);
		UStaticMesh* BakedMesh = LoadObject<UStaticMesh>(nullptr, *AssetPath);
		if (!TestNotNull(*FString::Printf(TEXT("Saved undead mesh loads: %s"), *AssetPath), BakedMesh)) { return false; }
	}

	const AcAuthoredPropCatalog::FCreaturePayloadMaterialSpec Spec =
		AcAuthoredPropCatalog::CreaturePayloadMaterial(AcAuthoredProp::ERole::UndeadSlab);
	TestTrue(TEXT("Undead slab binds undead creature payload"), Spec.Directory && FCString::Strcmp(Spec.Directory, TEXT("undead")) == 0);
	TestTrue(TEXT("Undead slab enables dead-eye darkening"), Spec.bDarkenEyes);

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	// Plain static placement (dungeon floor / outdoor landblock object).
	AActor* FloorActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* FloorSource = NewObject<UStaticMeshComponent>(FloorActor);
	FloorActor->SetRootComponent(FloorSource);
	FloorSource->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	FloorSource->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*FloorSource, 0x0200037Bu);
	UAcAuthoredPropComponent* FloorOverlay = FloorActor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Floor overlay attaches"), FloorOverlay)) { return false; }
	FloorOverlay->PrepareAssets();
	FlushAsyncLoading();
	if (!TestTrue(TEXT("Floor overlay loads parts"), FloorOverlay->PrepareAssets() && FloorOverlay->LoadParts())) { return false; }
	if (!TestEqual(TEXT("Floor overlay owns one static part"), FloorOverlay->Parts.Num(), 1)) { return false; }
	TestFalse(TEXT("Floor part is a plain static mesh"), FloorOverlay->Parts[0]->IsA<UInstancedStaticMeshComponent>());
	TestTrue(TEXT("Floor part uses Prop ambient lighting channels (0 and 2)"),
		FloorOverlay->Parts[0]->LightingChannels.bChannel0 && !FloorOverlay->Parts[0]->LightingChannels.bChannel1 &&
		FloorOverlay->Parts[0]->LightingChannels.bChannel2);
	UMaterialInstanceDynamic* SharedMid = Cast<UMaterialInstanceDynamic>(FloorOverlay->Parts[0]->GetMaterial(0));
	if (TestNotNull(TEXT("Floor part wears shared creature MID"), SharedMid))
	{
		float DeadEye = 0.f;
		TestTrue(TEXT("Shared MID sets DeadEyeDarken"), SharedMid->GetScalarParameterValue(TEXT("DeadEyeDarken"), DeadEye));
		TestEqual(TEXT("DeadEyeDarken is active"), DeadEye, 1.0f);
		UTexture* BaseTex = nullptr;
		UTexture* NormTex = nullptr;
		TestTrue(TEXT("Shared MID binds corpse BaseColor"), SharedMid->GetTextureParameterValue(TEXT("BaseColor"), BaseTex));
		TestTrue(TEXT("Shared MID binds corpse NormalMap"), SharedMid->GetTextureParameterValue(TEXT("NormalMap"), NormTex));
		if (TestNotNull(TEXT("Corpse BaseColor texture is non-null"), BaseTex))
		{
			TestEqual(TEXT("Corpse BaseColor uses corpse-only override"), BaseTex->GetName(), FString(TEXT("T_undead_corpse_BaseColor")));
		}
		if (TestNotNull(TEXT("Corpse NormalMap texture is non-null"), NormTex))
		{
			TestEqual(TEXT("Corpse NormalMap uses corpse-only override"), NormTex->GetName(), FString(TEXT("T_undead_corpse_Normal")));
		}
		UMaterial* BaseMaster = SharedMid->GetBaseMaterial();
		if (TestNotNull(TEXT("Shared MID resolves M_CreaturePilotPbr"), BaseMaster))
		{
			TestEqual(TEXT("Master is M_CreaturePilotPbr"), BaseMaster->GetName(), FString(TEXT("M_CreaturePilotPbr")));
			TestFalse(TEXT("M_CreaturePilotPbr keeps instanced static mesh flag off"),
				BaseMaster->bUsedWithInstancedStaticMeshes != 0);
		}
	}

	// Instanced source expands to plain static mesh components per instance so M_CreaturePilotPbr needs no ISM permutations.
	AActor* InstActor = World->SpawnActor<AActor>();
	UInstancedStaticMeshComponent* InstSource = NewObject<UInstancedStaticMeshComponent>(InstActor);
	InstActor->SetRootComponent(InstSource);
	InstSource->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	InstSource->RegisterComponent();
	InstSource->AddInstance(FTransform(FVector(0.0, 0.0, 0.0)));
	InstSource->AddInstance(FTransform(FVector(300.0, 0.0, 0.0)));
	UAcAuthoredPropComponent::Attach(*InstSource, 0x0200037Bu);
	UAcAuthoredPropComponent* InstOverlay = InstActor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (TestNotNull(TEXT("Instanced overlay attaches"), InstOverlay))
	{
		InstOverlay->PrepareAssets();
		FlushAsyncLoading();
		if (TestTrue(TEXT("Instanced overlay loads"), InstOverlay->PrepareAssets() && InstOverlay->LoadParts()) &&
			TestEqual(TEXT("Instanced overlay expands 2 instances to 2 plain static meshes"), InstOverlay->Parts.Num(), 2))
		{
			TestFalse(TEXT("Expanded copy 0 is plain UStaticMeshComponent"),
				InstOverlay->Parts[0]->IsA<UInstancedStaticMeshComponent>());
			TestFalse(TEXT("Expanded copy 1 is plain UStaticMeshComponent"),
				InstOverlay->Parts[1]->IsA<UInstancedStaticMeshComponent>());
			TestEqual(TEXT("Both copies reuse the exact same per-world creature MID"),
				InstOverlay->Parts[0]->GetMaterial(0), InstOverlay->Parts[1]->GetMaterial(0));
			TestEqual(TEXT("Instanced and plain placements share the same MID"),
				InstOverlay->Parts[0]->GetMaterial(0), FloorOverlay->Parts[0]->GetMaterial(0));

			// Each expanded instanced copy settles independently onto its own support height (slab vs flat floor).
			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			auto AddSupport = [&](double CenterX, double TopZ)
			{
				AActor* SupportActor = World->SpawnActor<AActor>();
				UStaticMeshComponent* SupportMesh = NewObject<UStaticMeshComponent>(SupportActor);
				SupportActor->SetRootComponent(SupportMesh);
				SupportMesh->SetStaticMesh(Cube);
				SupportMesh->SetWorldScale3D(FVector(2.0, 2.0, 0.2));
				SupportMesh->SetWorldLocation(FVector(CenterX, 0.0, TopZ - 10.0));
				SupportMesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
				SupportMesh->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
				SupportMesh->RegisterComponent();
			};
			AddSupport(0.0, -3.4);
			AddSupport(300.0, -0.5);
			InstOverlay->SettleOnTable();
			TestTrue(TEXT("Instanced undead overlay settles both copies"), InstOverlay->bSupportSettled);
			TestNearlyEqual(TEXT("Instanced copy 0 settles onto -3.4 cm slab"),
				InstOverlay->Parts[0]->GetRelativeLocation().Z, -3.35, 0.15);
			TestNearlyEqual(TEXT("Instanced copy 1 settles onto -0.5 cm floor"),
				InstOverlay->Parts[1]->GetRelativeLocation().Z, -0.45, 0.15);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAuthoredEmpyreanTableBrokenTest,
	"Mattekar.Rendering.AuthoredProps.EmpyreanTableBroken",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAuthoredEmpyreanTableBrokenTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("0x0200094E routes to EmpyreanTableBroken"),
		AcAuthoredProp::Role(0x0200094Eu), AcAuthoredProp::ERole::EmpyreanTableBroken);
	TestTrue(TEXT("EmpyreanTableBroken acts as a support surface"),
		AcAuthoredProp::IsSupportSurface(AcAuthoredProp::ERole::EmpyreanTableBroken));

	const FString SkinPath = AcAuthoredPropCatalog::PropAsset(
		AcAuthoredProp::ERole::EmpyreanTableBroken, TEXT("skin"));
	const FString CorePath = AcAuthoredPropCatalog::PropAsset(
		AcAuthoredProp::ERole::EmpyreanTableBroken, TEXT("core"));
	UStaticMesh* SkinMesh = LoadObject<UStaticMesh>(nullptr, *SkinPath);
	UStaticMesh* CoreMesh = LoadObject<UStaticMesh>(nullptr, *CorePath);
	if (!TestNotNull(TEXT("Saved broken table skin mesh loads"), SkinMesh)) { return false; }
	if (!TestNotNull(TEXT("Saved broken table core mesh loads"), CoreMesh)) { return false; }
	TestEqual(TEXT("Skin mesh has 4 LODs"), SkinMesh->GetNumLODs(), 4);
	TestEqual(TEXT("Core mesh has 4 LODs"), CoreMesh->GetNumLODs(), 4);

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	AActor* TableActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(TableActor);
	TableActor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Source, 0x0200094Eu);
	UAcAuthoredPropComponent* Overlay = TableActor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (!TestNotNull(TEXT("Broken table overlay attaches"), Overlay)) { return false; }
	Overlay->PrepareAssets();
	FlushAsyncLoading();
	if (!TestTrue(TEXT("Broken table overlay loads parts"), Overlay->PrepareAssets() && Overlay->LoadParts())) { return false; }
	if (!TestEqual(TEXT("Broken table owns two parts (skin and core)"), Overlay->Parts.Num(), 2)) { return false; }

	for (int32 i = 0; i < Overlay->Parts.Num(); ++i)
	{
		TestTrue(FString::Printf(TEXT("Part %d uses Prop ambient lighting channels (0 and 2)"), i),
			Overlay->Parts[i]->LightingChannels.bChannel0 && !Overlay->Parts[i]->LightingChannels.bChannel1 &&
			Overlay->Parts[i]->LightingChannels.bChannel2);
	}
	if (UMaterialInterface* SkinMat = Overlay->Parts[0]->GetMaterial(0))
	{
		TestEqual(TEXT("Skin part reuses intact M_baked_empyrean_table"),
			SkinMat->GetName(), FString(TEXT("M_baked_empyrean_table")));
	}
	if (UMaterialInterface* CoreMat = Overlay->Parts[1]->GetMaterial(0))
	{
		TestEqual(TEXT("Core part wears M_baked_empyrean_table_broken_core"),
			CoreMat->GetName(), FString(TEXT("M_baked_empyrean_table_broken_core")));
	}
	return !HasAnyErrors();
}
#endif
