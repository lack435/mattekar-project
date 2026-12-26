#include "AcFireplaceFireComponent.h"

#include "AcAssetLibrary.h"
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcBridgeReaderTypes.h"
#include "AcBridgeSubsystem.h"
#include "AcDryreachCottage.h"
#include "AcEffectsDomain.h"
#include "AcFireBurstComponent.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcFurnishedChamberHearthComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcLavaRunComponent.h"
#include "AcLightingController.h"
#include "AcParticlePresentation.h"
#include "AcParticles.h"
#include "AcRetailFlame.h"
#include "AcSetupLightService.h"
#include "AcStaticParticles.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldTeardownHelpers.h"
#include "Algo/Find.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcMeshCollision.h"

UAcFireplaceFireComponent::UAcFireplaceFireComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = 0.1f;
}

bool AcBurning::IsBurningDungeonFire(uint32 SetupId)
{
	return SetupId == 0x020017DF || SetupId == 0x02001806 || SetupId == 0x020016F9 || SetupId == 0x020005AE;
}

bool AcBurning::HasOwnFireLight(uint32 SetupId)
{
	return SetupId == 0x020017DF || SetupId == 0x020016F9 || SetupId == 0x020005AE;
}

void UAcFireplaceFireComponent::Attach(UAcStaticParticleComponent& Program, uint32 SetupId)
{
	AActor* Actor = Program.GetOwner();
	const bool bOwnFire = SetupId == AcBurning::FrameSetup || SetupId == AcBurning::SmallBrazier ||
		SetupId == AcBurning::PedestalBrazier || SetupId == AcBurning::RatStake || SetupId == AcBurning::PillarGuardian;
	// In the burning dungeon (#3668) retail's own fire setups burn as the game's fires there do: the kit's
	// fire on what they stand on, in place of their sprites.
	const bool bDungeonFire = AcBurning::IsBurningDungeonFire(SetupId) && (Program.ParentCellId >> 16) == AcBurning::BurningDungeon;
	// Anywhere else the flat fire burns the kit's fire only on a dungeon fixture's top: the meeting halls' pillars.
	const bool bFixtureOnly = SetupId == AcBurning::FlatFire && !bDungeonFire;
	if ((SetupId != 0x02000485 && !AcBurning::IsLooseFireVariant(SetupId) && !bOwnFire && !bDungeonFire && !bFixtureOnly) || !Actor ||
		Actor->FindComponentByClass<UAcFireplaceFireComponent>())
	{
		return;
	}
	UAcFireplaceFireComponent* Component = NewObject<UAcFireplaceFireComponent>(Actor);
	Component->Source = &Program;
	Component->bArmoryForge = Program.ParentCellId == 0x00EA0119 && SetupId == AcBurning::ColumnFire;
	if (Component->bArmoryForge)
	{
		Component->PrimaryComponentTick.TickInterval = 0.f;
	}
	Component->bOwnFire = bOwnFire;
	Component->OwnFireSetup = bOwnFire ? SetupId : 0;
	Component->bFixtureOnly = bFixtureOnly;
	// The flat fire carries a light of its own, which stays the fire's.
	Component->bKeepsOwnLight = (bDungeonFire && AcBurning::HasOwnFireLight(SetupId)) || bFixtureOnly;
	Component->DungeonFireSetup = bDungeonFire ? SetupId : 0;
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Program);
}

bool UAcFireplaceFireComponent::IsServerFire(const AcObject& Object)
{
	// The Flames HotSpot (wcid 5148) and the Boiling Magma (5400-5402, the same fire at scale 4-8: the low flames over a
	// lava room's floor) on the game's fire. Fire Wisps and other creatures wear fire setups: never fitted here.
	static constexpr uint32 ServerFires[] = {5148, 5400, 5401, 5402};
	// The Drudge Bonfire (#4777): the burning A-frame the server keeps alight. The Keh Fire is the same standing A-frame
	// as a creature weenie (it never walks): it burns the same fire, and no other creature on the frame does.
	static constexpr uint32 DrudgeBonfire = 35464;
	static constexpr uint32 KehFire = 36114;
	if (Object.flags & AC_OBJ_IS_PLAYER) { return false; }
	if (Object.setup_id == AcBurning::FrameSetup)
	{
		return Object.weenie_class_id == ((Object.flags & AC_OBJ_IS_CREATURE) ? KehFire : DrudgeBonfire);
	}
	if (Object.flags & AC_OBJ_IS_CREATURE) { return false; }
	return Object.setup_id == AcBurning::OutdoorFire && Algo::Find(ServerFires, Object.weenie_class_id) != nullptr;
}

void UAcFireplaceFireComponent::ReconcileMirror(UMeshComponent& Mesh, const AcObject& Object, bool bResting,
	const UAcAssetLibrary* Assets)
{
	AActor* Actor = Mesh.GetOwner();
	if (!Actor) { return; }
	// A held or pending object keeps retail's, as a placed prop's does (CanPresentAuthoredFixture).
	const bool bWanted = bResting && Actor->GetRootComponent() == &Mesh && IsServerFire(Object);
	UAcFireplaceFireComponent* Fire = Actor->FindComponentByClass<UAcFireplaceFireComponent>();
	if (Fire && (!bWanted || Fire->Source || Fire->MirrorMesh.Get() != &Mesh || Fire->ObjectId != Object.object_id))
	{
		Fire->DestroyComponent();
		Fire = nullptr;
	}
	if (!bWanted) { return; }
	if (!Fire)
	{
		Fire = NewObject<UAcFireplaceFireComponent>(Actor);
		Fire->ObjectId = Object.object_id;
		Fire->MirrorMesh = &Mesh;
		Fire->MirrorSetupId = Object.setup_id;
		// The bonfire's A-frame burns its own fire, as a placed one's program does.
		Fire->bOwnFire = Object.setup_id == AcBurning::FrameSetup;
		Fire->OwnFireSetup = Fire->bOwnFire ? Object.setup_id : 0;
		Fire->MirrorAssets = Assets;
		Actor->AddInstanceComponent(Fire);
		Fire->RegisterComponent();
	}
	// A fire the server moved hands retail's flame back and is fitted again where it now stands.
	if (Fire->MirrorCellId != Object.cell_id && Fire->MirrorCellId != 0)
	{
		Fire->ApplyPresentation(false, false);
		Fire->DropHost();
		// A hearth it stood in is not where it stands now.
		Fire->HoldingHearth.Reset();
		Fire->SearchCooldown = 0.f;
	}
	Fire->MirrorCellId = Object.cell_id;
}

USceneComponent* UAcFireplaceFireComponent::GetFireAnchor() const
{
	return IsValid(Source) ? static_cast<USceneComponent*>(Source) : static_cast<USceneComponent*>(MirrorMesh.Get());
}

uint32 UAcFireplaceFireComponent::GetFireCellId() const
{
	return IsValid(Source) ? Source->ParentCellId : MirrorCellId;
}

uint32 UAcFireplaceFireComponent::GetFireSetupId() const
{
	return IsValid(Source) ? Source->GetSetupId() : MirrorSetupId;
}

const UAcAssetLibrary* UAcFireplaceFireComponent::GetAssets() const
{
	return IsValid(Source) ? Source->Assets.Get() : MirrorAssets.Get();
}

bool UAcFireplaceFireComponent::IsRetailFlameDrawn() const
{
	FVector Camera = FVector::ZeroVector;
	bool bCamera = false;
	bool bDrawn = false;
	const auto IsDrawn = [&](const UAcParticleComponent& Emitter)
	{
		if (!Emitter.IsLit()) { return false; }
		if (!bCamera) { bCamera = UAcParticleComponent::SampleViewCamera(GetWorld(), Camera); }
		return bCamera && !Emitter.IsBeyondViewDistance(Camera);
	};
	if (IsValid(Source))
	{
		for (const auto& Pair : Source->Emitters)
		{
			if (const UAcParticleComponent* Emitter = Pair.Value.Component; IsValid(Emitter)) { bDrawn |= IsDrawn(*Emitter); }
		}
		return bDrawn;
	}
	// A server fire: the mirror's own emitters until the client's census owns them, then its native rows only.
	TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
	for (const UAcParticleComponent* Emitter : Emitters) { bDrawn |= IsDrawn(*Emitter); }
	const UAcEffectsDomain* Effects = UAcEffectsDomain::Find(*this);
	return bDrawn || (Effects && Effects->DrawsNativeRows(ObjectId));
}

void UAcFireplaceFireComponent::SetRetailFlameReplaced(bool bReplaced)
{
	if (IsValid(Source))
	{
		for (const auto& Pair : Source->Emitters)
		{
			if (IsValid(Pair.Value.Component)) { Pair.Value.Component->SetPresentationReplaced(bReplaced); }
		}
		return;
	}
	if (!ObjectId) { return; }
	TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
	for (UAcParticleComponent* Emitter : Emitters) { Emitter->SetPresentationReplaced(bReplaced); }
	AcRetailFlame::SetPresenting(*this, bReplaced);
}

// The Dryreach cottage's oven (#3655): one alcove shape in its three families, 2.24 m wide, 2 m deep
// and 1.8 m tall, open on its -Y side to the room. The fireplace profile's frame in the oven cell's:
// the mouth (the profile's -X) faces the room and the bed lies on the oven floor, 10 cm behind its
// centre.
static TOptional<FTransform> OvenFrame(uint32 Shape)
{
	if (Shape != 0x03DE0003 && Shape != 0x04020003 && Shape != 0x04370003) { return {}; }
	return FTransform(FRotator(0, 90, 0), FVector(248, 230, 46));
}

// The large built-in hearth of the 0364 room (#3657): a firebox about 3 m wide at the room's -Y
// end, its floor 50 cm under the cell origin, open on its +Y side to the room, with log stacks
// laid along it. The game places two to six fires in it (14 copies of the room, 5 lit). The
// built-in hearth profile's frame in the cell's: the mouth (the profile's -X) faces the room and
// the bed lies on the firebox floor, centred on the logs.
static TOptional<FTransform> HearthFrame(uint32 CellId, uint32 Shape)
{
	if (Shape != 0x03640004) { return {}; }
	return FTransform(FRotator(0, -90, 0), FVector(12, -788, 76));
}

// The 03F2 cave entrance at the foot of the volcano, in 1455 (one of its 14 copies; the pool is
// fitted to this copy's fires): the game scatters thirteen fires on its floor among the rocks,
// round the fire geyser (0x020006A7, which keeps erupting). Remastered, a magma pool lies there
// (SM_magma_pool, authored in this frame: its centre on the floor) with one low fire licking over
// it. The pool's frame in the cell's.
static TOptional<FTransform> PoolFrame(uint32 CellId, uint32 Shape)
{
	if (CellId != 0x14550100 || Shape != 0x03F20000) { return {}; }
	return FTransform(FVector(-31, -1362, -520));
}

static FSoftObjectPath MagmaPoolPath()
{
	return FSoftObjectPath(TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_magma_pool.SM_magma_pool"));
}

// What else stands in some of these ovens. A stove (0x02000351) carries its own coal pit: the
// stove's kit takes the game's fire (KitFire, found before the oven), and where it is not drawn
// (Classic) the oven's fire stands down and the game's sprites burn under it, as retail's.
// Retail's other fire pieces there give way to the kit's fire while it burns: a flat
// fire with its own light and sprites, and two bare lights. 0x020006A7, which bursts up one oven's
// chimney now and then, keeps drawing.
static constexpr uint32 OvenStove = AcBurning::Stove;
// The cell family 0506 room's octagonal coal pit, built into its geometry; its light (0x02000830)
// stays as the fire's, and retail's smoke over it (0x02000B32) gives way to the kit fire's own.
static constexpr uint32 CoalPitShape = 0x05060005;
static constexpr uint32 CoalPitStandInModels[] = {0x02000B32};
// Fires with no bed: the game sets the emitter straight on what burns. The burning tent (04D2)
// holds fourteen on its floor, benches, table and crates and twelve more on its roof outside
// (round the tent building, 0x01002294); 045C one on an anvil. Each burns across the object it
// stands on (FitLooseFire), or where it stands on a floor or roof. The burning A-frame (setup
// 0x020006FA, three in the tent and more in dungeons) carries its own fire program instead: the
// kit's fire burns on the frame, in its frame. Keyed by the cell's shape, the building's setup
// or the A-frame's: the fire where nothing fits it. An outdoor fire nothing else holds burns the same,
// and so does every fire in the burning dungeon (5860, #3668), keyed by its landblock.
static const AcFire::FProfile* LooseFire(uint32 Identity)
{
	switch (Identity)
	{
	case 0x04D20001:
	case 0x045C0001:
	case AcBurning::BurningDungeon:
	case AcBurning::BuildingSetup:
	case AcBurning::OutdoorFire:
	case AcBurning::VentFire: return &AcFire::BurningWreckage();
	case AcBurning::FrameSetup: return &AcFire::BurningFrame();
	default: return nullptr;
	}
}
// A loose fire's profile by what it is keyed by (LooseFire), or by the bedless setup it is (#4566), kept apart from the
// cell shapes LooseFire also reads as hosts.
static const AcFire::FProfile* LooseFireFor(uint32 Identity, bool bVariantKey)
{
	if (!bVariantKey) { return LooseFire(Identity); }
	return Identity == AcBurning::FireWallFire ? &AcFire::FireWallRow() :
		Identity == AcBurning::AlcoveFire ? &AcFire::FireWall() :
		Identity == AcBurning::ColumnFire ? &AcFire::FireColumn() : &AcFire::BurningWreckage();
}
// The small dungeon brazier's fire in its bowl (#3723), the pedestal brazier's in its dish and the
// rat stake's on its spike (#3727); the fire stands in the fixture's frame.
static const AcFire::FProfile* BrazierFire(uint32 Setup)
{
	return Setup == AcBurning::SmallBrazier ? &AcFire::SmallBrazier() :
		Setup == AcBurning::PedestalBrazier ? &AcFire::PedestalBrazier() :
		Setup == AcBurning::PillarGuardian ? &AcFire::PillarGuardian() :
		Setup == AcBurning::RatStake ? &AcFire::RatStake() : nullptr;
}
// Under a hung pot a fire ring's light glows from the top of its coals, not a hand under the pot.
static constexpr double UnderPotLightCm = 20.;
// The same flat fire (0x020005AE) also stands inside some stone fire rings (the 0567 huts); there
// only the pieces within reach of the ring give way, since the room may hold others.
static constexpr uint32 FireStandInModels[] = {0x020005AE, 0x0200027E, 0x02000362};
static constexpr double StandInReachCm = 100.;
// In one 0364 hearth (DD50) the game hangs two broad glow sprites over the logs (0x0200069D,
// 0x020006A0) that wash the fireback flat orange. They glow lamps and fires all over the world,
// so only those inside the firebox give way.
static constexpr uint32 HearthStandInModels[] = {0x0200069D, 0x020006A0};
static constexpr double HearthReachCm = 160.;
// Two of the same family's broad glow cards lie on the floor where the magma pool lies (0x0200069E,
// 0x0200069F); they give way to the pool, as the hearth's do.
static constexpr uint32 PoolStandInModels[] = {0x0200069E, 0x0200069F};
static constexpr double PoolReachCm = 300.;

static const UAcWorldStreamer* FindStreamer(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
}

// A hearth light in the fire's frame: the oven's as the authored fireplace's
// (UAcAuthoredPropComponent::UpdateHeat), a core over the bed and a broad spill out of the mouth
// that swells less; a log fire's one light over the logs. A forge's kit lights its own coal.
struct FHearthLight
{
	float Lumens = 0.f;
	FVector Offset{FVector::ZeroVector};
	float RadiusCm = 0.f;
	float SourceRadiusCm = 0.f;
	bool bSpill = false;
	bool bShadows = true;
	FLinearColor Color{1.f, .24f, .055f};
};
static const FHearthLight OvenLights[] = {{1600.f, FVector(-43, 0, -98), 400.f, 24.f, false},
	{2200.f, FVector(-130, 0, -65), 900.f, 85.f, true}};
static const FHearthLight LogFireLights[] = {{1400.f, FVector(0, 0, 45), 700.f, 30.f, false}};
// The 0364 hearth's fire is twice the oven's width: a core over each half of its logs.
static const FHearthLight BuiltInHearthLights[] = {{1100.f, FVector(-43, -70, -98), 400.f, 24.f, false},
	{1100.f, FVector(-43, 70, -98), 400.f, 24.f, false}, {2600.f, FVector(-130, 0, -65), 1000.f, 120.f, true}};
// A loose fire's one light over its flames. The tent burns fourteen at once: shadowless, they
// stay affordable. The A-frame's larger fire throws shadows.
static const FHearthLight LooseFireLights[] = {{700.f, FVector(0, 0, 35), 450.f, 20.f, false, false}};
// The corridor's row of fire walls (0x02000BD9): half a loose fire's light each, as their flames are half as intense.
static const FHearthLight FireWallRowLights[] = {{350.f, FVector(0, 0, 35), 450.f, 20.f, false, false}};
// It stands inside the frame's own logs, which would swallow it if it cast shadows.
static const FHearthLight BurningFrameLights[] = {{1800.f, FVector(0, 0, 80), 800.f, 45.f, false, false}};
// A blazing pile's faces glow as retail's did under its sheet of flame: shadowless lights low round it
// (set out from its sides by UpdateHearthLights, BlazeExtent), the first also over it where retail gave the
// setup no light of its own.
static const FHearthLight BlazeFaceLights[] = {{900.f, FVector(1, 0, -.5), 350.f, 40.f, false, false},
	{900.f, FVector(-1, 0, -.5), 350.f, 40.f, false, false}, {900.f, FVector(0, 1, -.5), 350.f, 40.f, false, false},
	{900.f, FVector(0, -1, -.5), 350.f, 40.f, false, false}};
static const FHearthLight BlazeLights[] = {{1800.f, FVector(0, 0, 80), 800.f, 45.f, false, false},
	{900.f, FVector(1, 0, -.5), 350.f, 40.f, false, false}, {900.f, FVector(-1, 0, -.5), 350.f, 40.f, false, false},
	{900.f, FVector(0, 1, -.5), 350.f, 40.f, false, false}, {900.f, FVector(0, -1, -.5), 350.f, 40.f, false, false}};
// How far out from a blazing pile's side its face lights stand.
static constexpr double BlazeFaceOutCm = 70.;
// The bed sits 45 cm under the pile's top (FitBlaze), so this keeps a face light 50 cm over the floor.
static constexpr double BlazeFaceFloorCm = 95.;
// The pedestal brazier has no light of its own (the small one does): one over its dish.
static const FHearthLight PedestalBrazierLights[] = {{1600.f, FVector(0, 0, 135), 800.f, 25.f, true}};
// The rat stake has none either: one over its spike. Thirteen stand in one 5952 room, so it is
// shadowless; a torch's paler orange, since the hearths' deep one turns the rat under it peach. Dim
// for a fire light (the dungeon scale makes it about 8,000 lm): brighter, it washed out the pillar the
// 5952 stakes stand by and the flames were lost against it.
static const FHearthLight RatStakeLights[] = {{270.f, FVector(0, 50, 370), 700.f, 15.f, false, false, FLinearColor(1.f, .59f, .31f)}};
// The burning frame's and the brazier's lights were tuned in rooms (the burning tent). A dungeon is lit
// for its far darker exposure (the dungeon light policy, AcSetupLightService): there these fires, and
// the burning dungeon's loose fires (#3668), burn this much brighter, or they light nothing round them.
static constexpr double OwnFireDungeonScale = 30.;
// The magma pool's glow: one broad light low over its middle, out to the cave's walls.
static const FHearthLight MagmaPoolLights[] = {{2000.f, FVector(0, 0, 60), 1200.f, 140.f, false}};

// The fire a kit host holds for the game's, or null where the kit burns its own (the brazier).
static const AcFire::FProfile* KitFire(AcAuthoredProp::ERole Role)
{
	switch (Role)
	{
	case AcAuthoredProp::ERole::GharundimSmithFurnace: return &AcFire::FurnaceMouth();
	case AcAuthoredProp::ERole::ShoForge: return &AcFire::ShoForge();
	case AcAuthoredProp::ERole::LogStack: return &AcFire::LogFire();
	case AcAuthoredProp::ERole::FireRing: return &AcFire::FireRing();
	case AcAuthoredProp::ERole::CookingStove: return &AcFire::CookingStove();
	case AcAuthoredProp::ERole::StoneVat: return &AcFire::VatFire();
	default: return nullptr;
	}
}

UMeshComponent* UAcFireplaceFireComponent::FindOven(FTransform& OutBed) const
{
	const UAcWorldStreamer* Streamer = FindStreamer(GetWorld());
	const FAcEnvCell* Cell = Streamer ? Streamer->FindEnvCellData(GetFireCellId()) : nullptr;
	const bool bStove = Cell && Cell->Statics.ContainsByPredicate([](const FAcScenePlacement& Static)
	{
		return Static.ModelId == OvenStove;
	});
	const TOptional<FTransform> Frame = Cell && !bStove ? OvenFrame(Cell->ShapeKey) : TOptional<FTransform>();
	AActor* Shell = Frame ? Streamer->FindEnvCellShellActor(GetFireCellId()) : nullptr;
	UStaticMeshComponent* Mesh = Shell ? Shell->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	if (!Mesh) { return nullptr; }
	OutBed = Frame.GetValue() * Mesh->GetComponentTransform();
	OutBed.SetScale3D(FVector::OneVector);
	return Mesh;
}

UMeshComponent* UAcFireplaceFireComponent::FindInCell(TOptional<FTransform> (*FrameOf)(uint32, uint32), FTransform& OutBed) const
{
	const UAcWorldStreamer* Streamer = FindStreamer(GetWorld());
	const FAcEnvCell* Cell = Streamer ? Streamer->FindEnvCellData(GetFireCellId()) : nullptr;
	const TOptional<FTransform> Frame = Cell ? FrameOf(GetFireCellId(), Cell->ShapeKey) : TOptional<FTransform>();
	AActor* Shell = Frame ? Streamer->FindEnvCellShellActor(GetFireCellId()) : nullptr;
	UStaticMeshComponent* Mesh = Shell ? Shell->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	if (!Mesh) { return nullptr; }
	OutBed = Frame.GetValue() * Mesh->GetComponentTransform();
	OutBed.SetScale3D(FVector::OneVector);
	return Mesh;
}

UMeshComponent* UAcFireplaceFireComponent::FindFireInPlace(uint32& OutShape, FTransform& OutBed, bool& bOutVariantKey) const
{
	const UAcWorldStreamer* Streamer = FindStreamer(GetWorld());
	const FAcEnvCell* Cell = Streamer ? Streamer->FindEnvCellData(GetFireCellId()) : nullptr;
	// The burning dungeon's cells are many shapes, each also used elsewhere: it is known by its landblock.
	const bool bBurningDungeon = Cell && (GetFireCellId() >> 16) == AcBurning::BurningDungeon;
	// The alcove fire burns where it stands in any room (#4566), keyed by its own setup. The furnace fire only in a furnace
	// (FindFireHostNear) or outdoors: anywhere else indoors it is the chaos rooms' effect, which keeps retail's.
	const bool bVariant = Cell && AcBurning::BurnsInPlace(GetFireSetupId());
	const bool bInPlace = Cell && (Cell->ShapeKey == CoalPitShape || LooseFire(Cell->ShapeKey) || bBurningDungeon || bVariant);
	AActor* Shell = bInPlace ? Streamer->FindEnvCellShellActor(GetFireCellId()) : nullptr;
	UStaticMeshComponent* Mesh = Shell ? Shell->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	if (!Mesh) { return nullptr; }
	// The game places the fire on what burns: the pit's coals at its centre, or a crate's top.
	bOutVariantKey = !bBurningDungeon && bVariant && Cell->ShapeKey != CoalPitShape && !LooseFire(Cell->ShapeKey);
	OutShape = bBurningDungeon ? AcBurning::BurningDungeon : bOutVariantKey ? GetFireSetupId() : Cell->ShapeKey;
	if (bOutVariantKey)
	{
		// A bedless setup's fire keeps its own heading: the fire wall stands across the passage as retail's sheet did.
		OutBed = FTransform(FRotator(0, GetFireAnchor()->GetComponentRotation().Yaw, 0), GetFireAnchor()->GetComponentLocation());
		return Mesh;
	}
	OutBed = FTransform(Mesh->GetComponentQuat(), GetFireAnchor()->GetComponentLocation());
	return Mesh;
}

// The game's fire set at a fire geyser's foot, burning on the vent between its bursts: across the
// floor this far from the geyser, and this far over or under it.
static constexpr double VentReachCm = 150.;
static constexpr double VentHeightCm = 120.;

UMeshComponent* UAcFireplaceFireComponent::FindVent(FTransform& OutBed) const
{
	const UAcWorldStreamer* Streamer = FindStreamer(GetWorld());
	if (!Streamer || (GetFireCellId() & 0xFFFF) < 0x100) { return nullptr; }
	const FVector Fire = GetFireAnchor()->GetComponentLocation();
	// Retail sets the fire well under the vent's mouth, its sprites rising through the rock; the geyser stands on it.
	TOptional<double> Mouth;
	double NearestSquared = VentReachCm * VentReachCm;
	for (const uint32 Geyser : {0x020006A4u, 0x020006A5u, 0x020006A7u, 0x020006A8u, 0x020006A9u, 0x020006AAu})
	{
		TArray<AActor*> Found;
		Streamer->FindEnvCellStaticActors(GetFireCellId(), Geyser, Found);
		for (const AActor* Actor : Found)
		{
			const FVector At = Actor->GetActorLocation();
			const double Squared = FVector::DistSquared2D(At, Fire);
			if (Squared < NearestSquared && FMath::Abs(At.Z - Fire.Z) < VentHeightCm)
			{
				NearestSquared = Squared;
				Mouth = At.Z;
			}
		}
	}
	AActor* Shell = Mouth ? Streamer->FindEnvCellShellActor(GetFireCellId()) : nullptr;
	UStaticMeshComponent* Mesh = Shell ? Shell->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	if (!Mesh) { return nullptr; }
	// On the rock under it where the shell has a floor there (retail's vents hang up to a metre in the air).
	double FloorZ = Mouth.GetValue();
	UAcFireBurstComponent::FindVentFloor(*GetWorld(), GetFireCellId(), FVector(Fire.X, Fire.Y, Mouth.GetValue()), FloorZ);
	OutBed = FTransform(Mesh->GetComponentQuat(), FVector(Fire.X, Fire.Y, FloorZ));
	return Mesh;
}

// How far past its own draw distance a fire's flame must be to wait its turn: more ground than anyone covers before its
// turn comes, so its fire stands ready by the time it draws.
static constexpr float FarFireMarginCm = 10000.f;

bool UAcFireplaceFireComponent::IsFarOutOfView() const
{
	FVector Camera = FVector::ZeroVector;
	// A server fire's flame may be the client's own rows, which have no emitter to measure: it never waits.
	if (!IsValid(Source) || Source->Emitters.IsEmpty() || !UAcParticleComponent::SampleViewCamera(GetWorld(), Camera))
	{
		return false;
	}
	for (const auto& Pair : Source->Emitters)
	{
		float SlackCm = 0.f;
		const UAcParticleComponent* Emitter = Pair.Value.Component;
		if (!IsValid(Emitter) || !Emitter->IsBeyondViewDistance(Camera, &SlackCm) || SlackCm < FarFireMarginCm)
		{
			return false;
		}
	}
	return true;
}

bool UAcFireplaceFireComponent::WaitsItsTurn() const
{
	// Al-Arqas's burning tent streams in with sixteen fires, over a kilometre from the town's portal. Building them all
	// in the frame they arrive held that frame up for fires nobody could see.
	static uint64 LastFarFrame = MAX_uint64;
	if (!IsFarOutOfView())
	{
		return false;
	}
	if (LastFarFrame == GFrameCounter)
	{
		return true;
	}
	LastFarFrame = GFrameCounter;
	return false;
}

bool UAcFireplaceFireComponent::LoadPresentation()
{
	FTransform Bed = FTransform::Identity;
	EHost FoundHost = EHost::Fireplace;
	uint32 Identity = 0;
	bOnGround = false;
	bool bVariantKey = false;
	bool bFloor = false;
	// The furnace fire burns only where a smith furnace's kit holds it, or outdoors on the lava fields (#4566); anywhere
	// else indoors it is the chaos rooms' effect, which keeps retail's whatever stands near it. Retail's fire card burns only
	// where a stone vat's kit holds it, keeping retail's elsewhere. Either burns in the kit that holds it, whatever else
	// stands near.
	const bool bIndoorFurnaceFire = GetFireSetupId() == AcBurning::FurnaceFire && (GetFireCellId() & 0xFFFF) >= 0x100;
	const bool bVatCard = GetFireSetupId() == AcBurning::VatCard;
	UMeshComponent* HoldingKit = nullptr;
	uint32 HoldingKitIdentity = 0;
	if (bIndoorFurnaceFire || bVatCard)
	{
		const AcAuthoredProp::ERole Wanted = bVatCard ? AcAuthoredProp::ERole::StoneVat : AcAuthoredProp::ERole::GharundimSmithFurnace;
		HoldingKit = UAcAuthoredPropComponent::FindFireHostNear(*GetFireAnchor(), HoldingKitIdentity, Wanted);
		if (!HoldingKit)
		{
			return false;
		}
	}
	// A wall of fire burns the kit's only indoors: outdoors it stands in the volcano's set piece, which keeps retail's.
	if (AcBurning::IsFireWall(GetFireSetupId()) && (GetFireCellId() & 0xFFFF) < 0x100)
	{
		return false;
	}
	// A remastered hearth burns its own kit fire: the game's fire set in it gives way (#4088).
	if (!bOwnFire && !bFixtureOnly && !HoldingKit)
	{
		if (UAcFurnishedChamberHearthComponent* Hearth = UAcFurnishedChamberHearthComponent::FindHolding(*GetFireAnchor()))
		{
			HoldingHearth = Hearth;
			return true;
		}
	}
	// What carries its own fire burns where it stands (a placed copy on its program's parent, a server bonfire on its
	// mirror); a fire a kit was found holding above burns in that kit.
	UMeshComponent* OwnFireHost = !bOwnFire ? nullptr : IsValid(Source) ? Cast<UMeshComponent>(Source->GetAttachParent()) :
		MirrorMesh.Get();
	UMeshComponent* Found = HoldingKit ? HoldingKit : bFixtureOnly ? FindFixtureUnder(Identity, Bed) : bOwnFire ?
		OwnFireHost : UAcAuthoredPropComponent::FindFireplaceNear(*GetFireAnchor());
	if (HoldingKit)
	{
		FoundHost = EHost::Kit;
		Identity = HoldingKitIdentity;
		Bed = FTransform(HoldingKit->GetComponentQuat(), HoldingKit->GetComponentLocation());
	}
	else if (bFixtureOnly) { FoundHost = EHost::Fixture; }
	else if (Found && bOwnFire)
	{
		// The A-frame burns as a loose fire (it chars); a brazier in its bowl, its own light lighting it.
		FoundHost = BrazierFire(OwnFireSetup) ? EHost::Brazier : EHost::Loose;
		Identity = OwnFireSetup;
		Bed = FTransform(Found->GetComponentQuat(), Found->GetComponentLocation());
	}
	else if (Found) { Bed = Found->GetComponentTransform(); }
	else if (bOwnFire) {}
	// Ahead of the kits: the hearth's log stacks lie in its one fire, not each under a fire of its own.
	else if ((Found = FindInCell(HearthFrame, Bed))) { FoundHost = EHost::Hearth; }
	else if ((Found = UAcAuthoredPropComponent::FindFireHostNear(*GetFireAnchor(), Identity)))
	{
		// The kit's fire stands on its bed in the kit's own frame, wherever the game's emitter is.
		FoundHost = EHost::Kit;
		Bed = FTransform(Found->GetComponentQuat(), Found->GetComponentLocation());
	}
	// After the kits: the 03F2 room's other lit copy burns its one fire in a fire ring.
	else if ((Found = FindInCell(PoolFrame, Bed))) { FoundHost = EHost::Pool; }
	// A dungeon column's or pedestal's top the game set it on (#3668).
	else if ((Found = FindFixtureUnder(Identity, Bed))) { FoundHost = EHost::Fixture; }
	else if ((Found = FindOven(Bed))) { FoundHost = EHost::Oven; }
	else if ((Found = FindFireInPlace(Identity, Bed, bVariantKey))) { FoundHost = Identity == CoalPitShape ? EHost::Pit : EHost::Loose; }
	else if ((Found = FindBurningBuilding(Bed))) { FoundHost = EHost::Loose; Identity = AcBurning::BuildingSetup; }
	// A vent's fire, at a fire geyser's foot: low flames seated on the rock, which takes no char.
	else if ((Found = FindVent(Bed))) { FoundHost = EHost::Loose; Identity = AcBurning::VentFire; }
	// Last, outdoors: a fire nothing above holds burns on what it stands on (#3703).
	else if ((Found = FindOutdoorSupport(FindOutdoorGround(), Bed))) { FoundHost = EHost::Loose; Identity = AcBurning::OutdoorFire; }
	// A server HotSpot no fixture holds on a dungeon floor (0095's fire-trap floors, #4660): a loose fire of its own size
	// seated on the floor where it stands, fitted to nothing beside it.
	else if ((Found = FindServerFloor(Bed)))
	{
		FoundHost = EHost::Loose;
		Identity = AcBurning::OutdoorFire;
		bVariantKey = true;
		bFloor = true;
	}
	if (!Found || !UAcFireComponent::AreAssetsReady())
	{
		return false;
	}
	Host = FoundHost;
	HostIdentity = Identity;
	bFloorHotSpot = bFloor;
	// A loose fire burns across the object it stands on, if it stands on one.
	AcFire::FProfile Fitted;
	// One of retail's big fires in the burning dungeon engulfs its pile; any other loose fire fits what it stands on.
	bBlaze = Host == EHost::Loose && DungeonFireSetup && FitBlaze(Found, Bed, Fitted);
	// A vent's fire stands at its mouth (FindVent), on rock that takes no char.
	// A bedless setup's fire (the fire wall) burns at its own size on the floor under it, whatever stands there.
	bFitted = bBlaze || (Host == EHost::Loose && Identity != AcBurning::VentFire && FitLooseFire(Found, Bed, Fitted, bVariantKey));
	const AcFire::FProfile* Profile = Host == EHost::Kit ? KitFire(AcAuthoredProp::Role(Identity)) :
		Host == EHost::Pit ? &AcFire::CoalPit() : Host == EHost::Hearth ? &AcFire::BuiltInHearth() :
		Host == EHost::Loose ? (bFitted ? &Fitted : LooseFireFor(Identity, bVariantKey)) : Host == EHost::Pool ? &AcFire::MagmaPool() :
		Host == EHost::Brazier ? BrazierFire(Identity) : Host == EHost::Fixture ? (bFixtureOnly ? &AcFire::HallPillarTop() : FixtureProfile(Identity)) :
		&AcFire::Fireplace();
	// A pot hangs over the ring: the fire burns low under it, and the ring's light sits down in the
	// coals (SettleUnderPot, by the emitter that burns the fire).
	const bool bPot = Profile == &AcFire::FireRing() &&
		UAcAuthoredPropComponent::FindKitNear(*Found, AcAuthoredProp::ERole::CookingTripod, 60.);
	if (bPot) { Profile = &AcFire::FireRingUnderPot(); }
	Fireplace = Found;
	if (!Profile) { return true; }
	// A blaze burns its own fire over its whole pile; a game fire on one of its crates may burn there too.
	if (Host != EHost::Fireplace && (Host != EHost::Loose || bFitted) && !bBlaze)
	{
		// One fire per oven, kit or object: another of its emitters may already burn it. Loose fires
		// on a floor or roof each burn their own.
		for (TObjectIterator<UAcFireplaceFireComponent> It; It; ++It)
		{
			if (*It != this && It->GetWorld() == GetWorld() && It->Host == Host && IsValid(It->StandIn) &&
				It->Fireplace.Get() == Found)
			{
				SharedFire = *It;
				return true;
			}
		}
	}
	// The plain fire's retail puffs swarm round a 1.5 m ring (#4566): a ring of fires on a stand-in that turns (TickComponent).
	bOrbit = bVariantKey && Identity == AcBurning::PlainFire;
	StandIn = bOrbit ? NewObject<UInstancedStaticMeshComponent>(GetOwner()) : NewObject<UStaticMeshComponent>(GetOwner());
	GetOwner()->AddInstanceComponent(StandIn);
	StandIn->SetupAttachment(GetFireAnchor());
	StandIn->SetMobility(EComponentMobility::Movable);
	StandIn->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	StandIn->SetCanEverAffectNavigation(false);
	AcUtil::OptOutOfCameraCollision(*StandIn);
	StandIn->SetVisibility(false);
	StandIn->RegisterComponent();
	StandIn->SetWorldTransform(Bed);
	if (UInstancedStaticMeshComponent* Ring = bOrbit ? Cast<UInstancedStaticMeshComponent>(StandIn) : nullptr)
	{
		for (int32 Index = 0; Index < AcFire::OrbitFireCount; ++Index)
		{
			const double Angle = UE_TWO_PI * Index / AcFire::OrbitFireCount;
			Ring->AddInstance(FTransform(FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.) * AcFire::OrbitRadiusCm), false);
		}
		SetComponentTickInterval(0.f);
	}
	UAcFireComponent::ReplaceFlame(*StandIn, bOrbit ? AcFire::OrbitingFire() : *Profile);
	bUnderPot = bPot;
	if (bUnderPot) { SettleUnderPot(); }
	return true;
}

bool UAcFireplaceFireComponent::IsBrazierKit() const
{
	const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(HostIdentity);
	return Host == EHost::Kit && (Role == AcAuthoredProp::ERole::StoneBrazier || Role == AcAuthoredProp::ERole::CoalBrazier ||
		Role == AcAuthoredProp::ERole::TallBrazier);
}

bool UAcFireplaceFireComponent::HasPresentation() const
{
	return IsValid(StandIn) || (Host == EHost::Kit && Fireplace.IsValid() && !SharedFire.IsValid() &&
		!KitFire(AcAuthoredProp::Role(HostIdentity)));
}

bool UAcFireplaceFireComponent::IsHostDrawn(const UMeshComponent& Shown) const
{
	switch (Host)
	{
	case EHost::Oven: return UAcHoltburgPresentationComponent::IsDrawn(Shown);
	// The pit, hearth, braziers, dungeon fixtures and what loose fires burn on are retail: the kit's
	// fire burns there under Remastered Effects.
	case EHost::Pit:
	case EHost::Hearth:
	case EHost::Loose:
	case EHost::Pool:
	case EHost::Fixture: return true;
	case EHost::Brazier:
		if (HostIdentity != AcBurning::PillarGuardian) { return true; }
		// The guardian's accepted fire sits on its authored ledge. A missing bundle or Classic
		// presentation keeps the original setup's flame, even if the fire assets are ready.
		return !Shown.GetOwner()->IsHidden() && Shown.GetAttachChildren().ContainsByPredicate([](const USceneComponent* Child)
		{
			const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Child);
			return Mesh && Mesh->GetStaticMesh() && Mesh->ComponentHasTag(TEXT("CragstoneAuthored")) &&
				Mesh->IsVisible() && !Mesh->bHiddenInGame;
		});
	case EHost::Kit:
		return UAcAuthoredPropComponent::HasVisibleReplacement(*Shown.GetOwner(), HostIdentity, Shown.GetComponentLocation());
	default:
		return UAcAuthoredPropComponent::HasVisibleReplacement(*Shown.GetOwner(), 0x01000A2F, Shown.GetComponentLocation());
	}
}

void UAcFireplaceFireComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	// The lava run's fires pour as one flow down their gully (#3707): it owns their sprites.
	// A server fire goes with its mirror (ReconcileMirror releases it as the object changes).
	if (IsValid(Source) ? UAcLavaRunComponent::IsRunFire(*Source) : (!ObjectId || !MirrorMesh.IsValid()))
	{
		DestroyComponent();
		return;
	}
	const UAcAssetLibrary* Assets = GetAssets();
	const bool bEnabled = Assets && Assets->GetRequestedWorldArtTerrainRendition() == 2 &&
		Assets->GetRequestedEffectsRendition() == 2;
	if (bOrbit && IsValid(StandIn))
	{
		StandIn->AddLocalRotation(FRotator(0., AcFire::OrbitDegreesPerSecond * DeltaTime, 0.));
	}
	if (bEnabled && !PresentationLoad.IsRequested())
	{
		TArray<FSoftObjectPath> Paths = UAcFireComponent::AssetPaths();
		Paths.Add(AcDryreachCottage::CoalBedPath());
		Paths.Add(MagmaPoolPath());
		Paths.Add(CharMaterialPath());
		PresentationLoad.Request(Paths);
	}
	// A fireplace that streamed out takes its fire with it; one streaming back is found again.
	if (StandIn && !Fireplace.IsValid())
	{
		ReleaseHost();
		UAcFireComponent::Retire(*StandIn);
		StandIn->DestroyComponent();
		StandIn = nullptr;
	}
	RecheckUnderPot(DeltaTime);
	RecheckHearthVat(DeltaTime);
	// A blaze whose pile changed as its cells streamed is fitted again, so every piece burns and chars.
	if (StandIn && bBlaze && (PileCheckCooldown -= DeltaTime) <= 0.f)
	{
		PileCheckCooldown = 2.f;
		if (!IsPileCurrent())
		{
			ReleaseHost();
			UAcFireComponent::Retire(*StandIn);
			StandIn->DestroyComponent();
			StandIn = nullptr;
			SearchCooldown = 0.f;
		}
	}
	// A vent's floor may change as the game's magma sheet over it arrives: its fire is seated again.
	if (StandIn && Host == EHost::Loose && HostIdentity == AcBurning::VentFire && (PileCheckCooldown -= DeltaTime) <= 0.f)
	{
		PileCheckCooldown = 2.f;
		FTransform Bed;
		if (FindVent(Bed) && FMath::Abs(Bed.GetLocation().Z - StandIn->GetComponentLocation().Z) > 1.)
		{
			DropHost();
			SearchCooldown = 0.f;
		}
	}
	// A host whose fire another emitter burnt, and that streamed out or let it go, is looked for again.
	if (SharedFire.IsValid() ? !IsValid(SharedFire->StandIn) : !SharedFire.IsExplicitlyNull())
	{
		SharedFire.Reset();
	}
	// The fireplace may stream in after its fire: look again now and then until it does.
	if (bEnabled && !HasPresentation() && !SharedFire.IsValid() && !HoldingHearth.IsValid() &&
		PresentationLoad.IsComplete() && (SearchCooldown -= DeltaTime) <= 0.f && !WaitsItsTurn())
	{
		SearchCooldown = 2.f;
		LoadPresentation();
	}
	if (const UAcFireplaceFireComponent* Burning = SharedFire.Get())
	{
		// Another emitter burns this host's fire: the sprite gives way while it shows.
		SetRetailFlameReplaced(bEnabled && Burning->StandIn->IsVisible());
		return;
	}
	if (YieldToHearth(bEnabled))
	{
		return;
	}
	// A flat fire no fixture holds is not this component's: in a fire ring the ring's fire hides its sprites
	// (UpdateFireStandIns), so they are left alone. One whose fixture streamed out hands them back once.
	if (bFixtureOnly && !HasPresentation())
	{
		if (bFixturePresented) { ApplyPresentation(false, false); }
		bFixturePresented = false;
		return;
	}
	bFixturePresented = bFixtureOnly;
	UpdatePresentation(bEnabled && HasPresentation());
}

void UAcFireplaceFireComponent::GiveWayToHearth(UAcFurnishedChamberHearthComponent& Hearth)
{
	for (TObjectIterator<UAcFireplaceFireComponent> It; It; ++It)
	{
		const USceneComponent* Anchor = It->GetFireAnchor();
		if (It->bOwnFire || It->GetWorld() != Hearth.GetWorld() || !Anchor ||
			It->HoldingHearth.IsValid() || UAcFurnishedChamberHearthComponent::FindHolding(*Anchor) != &Hearth)
		{
			continue;
		}
		It->DropHost();
		It->HoldingHearth = &Hearth;
	}
}

void UAcFireplaceFireComponent::DropHost()
{
	ReleaseHost();
	if (IsValid(StandIn))
	{
		UAcFireComponent::Retire(*StandIn);
		StandIn->DestroyComponent();
	}
	StandIn = nullptr;
	if (const UMeshComponent* Burning = Fireplace.Get(); Burning && (Host == EHost::Fireplace || IsBrazierKit()))
	{
		UAcAuthoredPropComponent::SetFireplaceBurning(*Burning, *this, false);
	}
	Fireplace.Reset();
	SharedFire.Reset();
	bBlaze = false;
	bFitted = false;
	bFloorHotSpot = false;
	ClusterLeader.Reset();
}

bool UAcFireplaceFireComponent::YieldToHearth(bool bEnabled)
{
	const UAcFurnishedChamberHearthComponent* Hearth = HoldingHearth.Get();
	if (!Hearth)
	{
		return false;
	}
	// One fire in the hearth: the sprite gives way while the hearth's kit fire shows (Classic shows both, as retail).
	SetRetailFlameReplaced(bEnabled && Hearth->IsBurningKitFire());
	return true;
}

void UAcFireplaceFireComponent::UpdatePresentation(bool bEnabled)
{
	const UMeshComponent* Shown = Fireplace.Get();
	bEnabled &= Shown && IsHostDrawn(*Shown);
	ApplyPresentation(bEnabled, IsRetailFlameDrawn());
}

void UAcFireplaceFireComponent::ApplyPresentation(bool bEnabled, bool bLit)
{
	// The sprite gives way only while the kit's fire shows: a fire going out fades as retail's.
	SetRetailFlameReplaced(bEnabled && bLit);
	if (StandIn) { StandIn->SetVisibility(bEnabled && bLit); }
	UpdateHearthLights(bEnabled && bLit);
	if (bArmoryForge)
	{
		UpdateArmoryForgeLight(bEnabled && bLit);
	}
	if (Host == EHost::Oven || Host == EHost::Pool)
	{
		UpdateCoalBed(bEnabled, bEnabled && bLit);
		UpdateFireStandIns(bEnabled && bLit);
	}
	else if (Host == EHost::Loose)
	{
		UpdateChar(bEnabled && bLit);
	}
	else if (Host == EHost::Fixture)
	{
		UpdateFixtureSprites(bEnabled && bLit);
		UpdateOwnMesh(bEnabled && bLit);
	}
	else if (Host == EHost::Pit || Host == EHost::Hearth || (Host == EHost::Kit &&
		(AcAuthoredProp::Role(HostIdentity) == AcAuthoredProp::ERole::FireRing ||
			AcAuthoredProp::Role(HostIdentity) == AcAuthoredProp::ERole::CookingStove)))
	{
		UpdateFireStandIns(bEnabled && bLit);
	}
	else if (const UMeshComponent* Shown = Fireplace.Get(); Shown && (Host == EHost::Fireplace || IsBrazierKit()))
	{
		// A fireplace's smoulder gives way to the fire; a stone brazier's kit fire burns with it (#3668).
		UAcAuthoredPropComponent::SetFireplaceBurning(*Shown, *this, bEnabled && bLit);
	}
}

void UAcFireplaceFireComponent::UpdateHearthLights(bool bBurning)
{
	// A carpet of floor HotSpots shares a light per cluster (#4660), not one per flame.
	if (bFloorHotSpot)
	{
		UpdateClusterLight(bBurning);
		return;
	}
	const bool bLogFire = Host == EHost::Kit && AcAuthoredProp::Role(HostIdentity) == AcAuthoredProp::ERole::LogStack;
	const TConstArrayView<FHearthLight> Looks = Host == EHost::Oven ? TConstArrayView<FHearthLight>(OvenLights) :
		Host == EHost::Hearth ? TConstArrayView<FHearthLight>(BuiltInHearthLights) :
		Host == EHost::Pool ? TConstArrayView<FHearthLight>(MagmaPoolLights) :
		Host == EHost::Loose && bOwnFire ? TConstArrayView<FHearthLight>(BurningFrameLights) :
		Host == EHost::Loose && bBlaze ? (bKeepsOwnLight ? TConstArrayView<FHearthLight>(BlazeFaceLights) : TConstArrayView<FHearthLight>(BlazeLights)) :
		Host == EHost::Brazier && HostIdentity == AcBurning::PedestalBrazier ? TConstArrayView<FHearthLight>(PedestalBrazierLights) :
		Host == EHost::Brazier && HostIdentity == AcBurning::RatStake ? TConstArrayView<FHearthLight>(RatStakeLights) :
		Host == EHost::Loose && bKeepsOwnLight ? TConstArrayView<FHearthLight>() :
		Host == EHost::Loose && HostIdentity == AcBurning::FireWallFire ? TConstArrayView<FHearthLight>(FireWallRowLights) :
		Host == EHost::Loose ? TConstArrayView<FHearthLight>(LooseFireLights) :
		bLogFire ? TConstArrayView<FHearthLight>(LogFireLights) : TConstArrayView<FHearthLight>();
	if (bBurning && HearthLights.IsEmpty() && StandIn)
	{
		for (const FHearthLight& Look : Looks)
		{
			UPointLightComponent* Light = NewObject<UPointLightComponent>(GetOwner());
			GetOwner()->AddInstanceComponent(Light);
			Light->SetupAttachment(StandIn);
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetLightColor(Look.Color);
			Light->SetIntensityUnits(ELightUnits::Lumens);
			Light->SetAttenuationRadius(Look.RadiusCm);
			Light->SetSourceRadius(Look.SourceRadiusCm);
			Light->SetCastShadows(Look.bShadows);
			Light->bAffectTranslucentLighting = false;
			// A blaze's face lights are directions from the pile's top centre, set out past its sides.
			const bool bFace = bBlaze && Look.Offset.GetAbsMax() <= 1.;
			// Halfway down the pile, but never under half a metre over the floor (a low pile's would pool on it).
			const double FaceZ = FMath::Max(Look.Offset.Z * BlazeExtent.Z, BlazeFaceFloorCm - BlazeExtent.Z);
			Light->SetRelativeLocation(bFace ? FVector(Look.Offset.X * (BlazeExtent.X * .5 + BlazeFaceOutCm),
				Look.Offset.Y * (BlazeExtent.Y * .5 + BlazeFaceOutCm), FaceZ) : Look.Offset);
			Light->ComponentTags.Add(TEXT("MattekarHearthLight"));
			Light->RegisterComponent();
			HearthLights.Add(Light);
		}
	}
	const double Flicker = AcAuthoredProp::Flicker(GetWorld()->GetTimeSeconds());
	// Only a fire indoors while the player is in a dungeon: an outdoor frame still resident keeps its look.
	const double Scale = (bOwnFire || HostIdentity == AcBurning::BurningDungeon) && UAcLightingController::IsPlayerInDungeon() &&
		!UAcSetupLightService::IsOutdoorPlacement(*GetOwner()) ? OwnFireDungeonScale : 1.;
	for (int32 Index = 0; Index < HearthLights.Num() && Index < Looks.Num(); ++Index)
	{
		UPointLightComponent* Light = HearthLights[Index];
		if (!IsValid(Light)) { continue; }
		Light->SetVisibility(bBurning);
		if (bBurning)
		{
			Light->SetIntensity(static_cast<float>(Scale * Looks[Index].Lumens * (Looks[Index].bSpill ? .5 + .5 * Flicker : Flicker)));
		}
	}
}

// Floor HotSpots within this reach of a cluster's leader share its light; the light grows with the cluster up to a cap,
// so a room carpeted with flame glows across its floor without a light per flame.
static constexpr double FloorClusterReachCm = 300.;
static constexpr double FloorClusterHeightCm = 150.;
static constexpr int32 FloorClusterLumenCap = 6;
static constexpr double FloorClusterReclusterSeconds = 1.;

void UAcFireplaceFireComponent::ClusterFloorLights(const UWorld& World)
{
	TArray<UAcFireplaceFireComponent*> Fires;
	for (TObjectIterator<UAcFireplaceFireComponent> It; It; ++It)
	{
		if (It->GetWorld() != &World || !It->bFloorHotSpot) { continue; }
		It->ClusterLeader.Reset();
		It->ClusterCount = 0;
		if (IsValid(It->StandIn) && It->StandIn->IsVisible()) { Fires.Add(*It); }
	}
	// The lowest object id leads, so the same fire keeps leading while its cluster burns.
	Fires.Sort([](const UAcFireplaceFireComponent& A, const UAcFireplaceFireComponent& B) { return A.ObjectId < B.ObjectId; });
	TArray<UAcFireplaceFireComponent*> Leaders;
	for (UAcFireplaceFireComponent* Fire : Fires)
	{
		const FVector At = Fire->StandIn->GetComponentLocation();
		UAcFireplaceFireComponent* const* Joined = Leaders.FindByPredicate([&At](const UAcFireplaceFireComponent* Leader)
		{
			const FVector LeaderAt = Leader->StandIn->GetComponentLocation();
			return FVector::DistSquared2D(LeaderAt, At) <= FloorClusterReachCm * FloorClusterReachCm &&
				FMath::Abs(LeaderAt.Z - At.Z) <= FloorClusterHeightCm;
		});
		UAcFireplaceFireComponent* Leader = Joined ? *Joined : Fire;
		if (!Joined)
		{
			Leaders.Add(Fire);
			Fire->ClusterCentre = FVector::ZeroVector;
		}
		Fire->ClusterLeader = Leader;
		Leader->ClusterCentre += At;
		++Leader->ClusterCount;
	}
	for (UAcFireplaceFireComponent* Leader : Leaders)
	{
		Leader->ClusterCentre /= static_cast<double>(Leader->ClusterCount);
	}
}

void UAcFireplaceFireComponent::UpdateClusterLight(bool bBurning)
{
	// Once per world per interval, whichever of its floor fires asks first: the clusters are the world's, not each fire's.
	static TMap<TWeakObjectPtr<const UWorld>, double> NextClusterSeconds;
	const UWorld& World = *GetWorld();
	const double Now = World.GetTimeSeconds();
	const double* Next = NextClusterSeconds.Find(&World);
	// A world that restarted its clock (a new play session reusing the address) clusters again at once.
	if (!Next || Now >= *Next || Now < *Next - FloorClusterReclusterSeconds)
	{
		for (auto It = NextClusterSeconds.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid()) { It.RemoveCurrent(); }
		}
		NextClusterSeconds.Add(&World, Now + FloorClusterReclusterSeconds);
		ClusterFloorLights(World);
	}
	const bool bLeads = bBurning && ClusterLeader.Get() == this && ClusterCount > 0 && IsValid(StandIn);
	if (!bLeads)
	{
		for (UPointLightComponent* Light : HearthLights)
		{
			if (IsValid(Light)) { Light->DestroyComponent(); }
		}
		HearthLights.Reset();
		return;
	}
	const FHearthLight& Look = LooseFireLights[0];
	if (HearthLights.IsEmpty())
	{
		UPointLightComponent* Light = NewObject<UPointLightComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Light);
		Light->SetupAttachment(StandIn);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetLightColor(Look.Color);
		Light->SetIntensityUnits(ELightUnits::Lumens);
		Light->SetSourceRadius(Look.SourceRadiusCm);
		Light->SetCastShadows(false);
		Light->bAffectTranslucentLighting = false;
		Light->ComponentTags.Add(TEXT("MattekarHearthLight"));
		Light->RegisterComponent();
		HearthLights.Add(Light);
	}
	UPointLightComponent* Light = HearthLights[0];
	if (!IsValid(Light)) { return; }
	const int32 Scale = FMath::Min(ClusterCount, FloorClusterLumenCap);
	Light->SetWorldLocation(ClusterCentre + Look.Offset);
	Light->SetAttenuationRadius(static_cast<float>(Look.RadiusCm + (Scale > 1 ? FloorClusterReachCm * .5 : 0.)));
	Light->SetVisibility(true);
	Light->SetIntensity(static_cast<float>(Look.Lumens * Scale * AcAuthoredProp::Flicker(GetWorld()->GetTimeSeconds())));
}

void UAcFireplaceFireComponent::UpdateCoalBed(bool bShown, bool bBurning)
{
	const UMeshComponent* Oven = Fireplace.Get();
	const bool bPool = Host == EHost::Pool;
	const FSoftObjectPath Path = bPool ? MagmaPoolPath() : AcDryreachCottage::CoalBedPath();
	UStaticMesh* Mesh = bShown && !CoalBed && Oven && (!bPool || StandIn) ? Cast<UStaticMesh>(Path.ResolveObject()) : nullptr;
	if (Mesh)
	{
		CoalBed = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(CoalBed);
		CoalBed->SetupAttachment(GetFireAnchor());
		CoalBed->SetMobility(EComponentMobility::Movable);
		CoalBed->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		CoalBed->SetCanEverAffectNavigation(false);
		AcUtil::OptOutOfCameraCollision(*CoalBed);
		CoalBed->SetStaticMesh(Mesh);
		CoalBed->RegisterComponent();
		// The coal bed is authored in the oven cell's frame, as its shell; the pool in its own, the fire's.
		CoalBed->SetWorldTransform(bPool ? StandIn->GetComponentTransform() : Oven->GetComponentTransform());
		if (bPool) { CoalHeat.Add(CoalBed->CreateAndSetMaterialInstanceDynamic(0)); }
		for (const TCHAR* Slot : {TEXT("char"), TEXT("ember")})
		{
			const int32 Index = bPool ? INDEX_NONE : CoalBed->GetMaterialIndex(Slot);
			if (Index != INDEX_NONE) { CoalHeat.Add(CoalBed->CreateAndSetMaterialInstanceDynamic(Index)); }
		}
	}
	if (CoalBed)
	{
		CoalBed->SetVisibility(bShown);
		for (UMaterialInstanceDynamic* Material : CoalHeat)
		{
			if (Material) { Material->SetScalarParameterValue(TEXT("HeatEnabled"), bBurning ? 1.f : 0.f); }
		}
	}
}

void UAcFireplaceFireComponent::UpdateFireStandIns(bool bBurning)
{
	if (bBurning)
	{
		// The cell may still be building its statics: look again while the fire burns.
		const UAcWorldStreamer* Streamer = FindStreamer(GetWorld());
		if (Host == EHost::Pit)
		{
			// A smoke that streamed out with its cell is looked for again when it streams back.
			FireStandIns.RemoveAll([](const TWeakObjectPtr<AActor>& Weak) { return !Weak.IsValid(); });
		}
		if (Streamer && Host != EHost::Pit)
		{
			TArray<AActor*> Found;
			const bool bHearth = Host == EHost::Hearth;
			const bool bPool = Host == EHost::Pool;
			for (const uint32 Model : bHearth ? TConstArrayView<uint32>(HearthStandInModels) :
				bPool ? TConstArrayView<uint32>(PoolStandInModels) : TConstArrayView<uint32>(FireStandInModels))
			{
				Streamer->FindEnvCellStaticActors(GetFireCellId(), Model, Found);
			}
			// A ring, the hearth or the pool gives way only round itself: the room may hold other fires and glows.
			const USceneComponent* Centre = Host == EHost::Kit ? static_cast<const USceneComponent*>(Fireplace.Get()) :
				bHearth || bPool ? static_cast<const USceneComponent*>(StandIn.Get()) : nullptr;
			const double Reach = bHearth ? HearthReachCm : bPool ? PoolReachCm : StandInReachCm;
			for (AActor* Actor : Found)
			{
				if (Actor != GetOwner() && (!Centre || FVector::DistSquared2D(Actor->GetActorLocation(),
					Centre->GetComponentLocation()) < Reach * Reach))
				{
					FireStandIns.AddUnique(Actor);
				}
			}
		}
		else if (Host == EHost::Pit && FireStandIns.IsEmpty() && GetWorld()->GetTimeSeconds() >= NextPitSearchSeconds)
		{
			// The pit's smoke stands in another of the room's cells, so look round the fire itself,
			// now and then until it is found.
			NextPitSearchSeconds = GetWorld()->GetTimeSeconds() + 2.;
			for (TActorIterator<AActor> It(GetWorld()); It; ++It)
			{
				AActor* Actor = *It;
				if (Actor == GetOwner() || FVector::DistSquared2D(Actor->GetActorLocation(),
					GetFireAnchor()->GetComponentLocation()) >= StandInReachCm * StandInReachCm)
				{
					continue;
				}
				for (const uint32 Model : CoalPitStandInModels)
				{
					if (AcWorldStreamerPrivate::HasSourceModel(*Actor, Model)) { FireStandIns.AddUnique(Actor); }
				}
			}
		}
	}
	for (const TWeakObjectPtr<AActor>& Weak : FireStandIns)
	{
		AActor* StandInActor = Weak.Get();
		if (!StandInActor) { continue; }
		TInlineComponentArray<USceneComponent*> Parts(StandInActor);
		for (USceneComponent* Part : Parts)
		{
			if (UAcParticleComponent* Sprite = Cast<UAcParticleComponent>(Part))
			{
				Sprite->SetPresentationReplaced(bBurning);
			}
			else if (bBurning && Part->IsVisible() && (Part->IsA<ULightComponent>() ||
				(Part->IsA<UStaticMeshComponent>() && !Part->IsA<UAcParticlePrimitive>())))
			{
				Part->SetVisibility(false);
				HiddenStandInParts.Add(Part);
			}
		}
	}
	if (!bBurning)
	{
		// Hand back only what this fire hid.
		for (const TWeakObjectPtr<USceneComponent>& Part : HiddenStandInParts)
		{
			if (Part.IsValid()) { Part->SetVisibility(true); }
		}
		HiddenStandInParts.Reset();
		FireStandIns.Reset();
	}
}

void UAcFireplaceFireComponent::ReleaseHost()
{
	if (ArmoryForgeLight)
	{
		ArmoryForgeLight->DestroyComponent();
		ArmoryForgeLight = nullptr;
	}
	UpdateFireStandIns(false);
	UpdateChar(false);
	// Only the emitter that burns the fixture's fire hands its sprites back: one sharing it lets go
	// while that fire still burns.
	if (Host == EHost::Fixture && IsValid(StandIn)) { UpdateFixtureSprites(false); }
	UpdateOwnMesh(false);
	for (UPointLightComponent* Light : HearthLights)
	{
		if (IsValid(Light)) { Light->DestroyComponent(); }
	}
	HearthLights.Reset();
	for (const TPair<TWeakObjectPtr<UPointLightComponent>, FVector>& Lowered : LoweredLights)
	{
		if (UPointLightComponent* Light = Lowered.Key.Get()) { Light->SetRelativeLocation(Lowered.Value); }
	}
	LoweredLights.Reset();
	bUnderPot = false;
	if (const UMeshComponent* Vat = HearthVat.Get()) { UAcAuthoredPropComponent::SetHoldsFireLights(*Vat, false); }
	HearthVat.Reset();
	if (IsValid(CoalBed)) { CoalBed->DestroyComponent(); }
	CoalBed = nullptr;
	CoalHeat.Reset();
}

void UAcFireplaceFireComponent::RecheckUnderPot(float DeltaTime)
{
	// A fire ring's kettle may stream in after its fire: then the fire is built again under it.
	if (StandIn && bUnderPot) { SettleUnderPot(); }
	else if (StandIn && Host == EHost::Kit && AcAuthoredProp::Role(HostIdentity) == AcAuthoredProp::ERole::FireRing &&
		Fireplace.IsValid() && (SearchCooldown -= DeltaTime) <= 0.f)
	{
		SearchCooldown = 2.f;
		if (UAcAuthoredPropComponent::FindKitNear(*Fireplace, AcAuthoredProp::ERole::CookingTripod, 60.))
		{
			ReleaseHost();
			UAcFireComponent::Retire(*StandIn);
			StandIn->DestroyComponent();
			StandIn = nullptr;
			SearchCooldown = 0.f;
		}
	}
}

// One 0364 hearth (DA3B's Sho house, #4779) has a stone vat standing in the middle of its bed. The hearth's core light
// and retail's two bare lights stand inside the vat's stone, and the spill light's source reaches into it, so their
// shadows broke the vat into black flakes. While the hearth holds its fire the vat casts no shadow, as a brazier's iron
// casts none round the fire inside it.
void UAcFireplaceFireComponent::RecheckHearthVat(float DeltaTime)
{
	if (!StandIn || Host != EHost::Hearth) { return; }
	// Held, it is kept shadowless every tick: parts it draws again (a rendition swap) lose theirs too.
	if (const UMeshComponent* Vat = HearthVat.Get())
	{
		UAcAuthoredPropComponent::SetHoldsFireLights(*Vat, true);
		return;
	}
	// A vat may stream in after the hearth's fire: look now and then until one does.
	if ((SearchCooldown -= DeltaTime) > 0.f) { return; }
	SearchCooldown = 2.f;
	if (UMeshComponent* Vat = UAcAuthoredPropComponent::FindKitNear(*StandIn, AcAuthoredProp::ERole::StoneVat, HearthReachCm))
	{
		HearthVat = Vat;
		UAcAuthoredPropComponent::SetHoldsFireLights(*Vat, true);
	}
}

void UAcFireplaceFireComponent::SettleUnderPot()
{
	// At retail's height the ring's light hung a hand under the pot and washed the sooted iron
	// pale. A light the ring gains later is set down too.
	const UMeshComponent* Ring = Fireplace.Get();
	if (!Ring) { return; }
	TInlineComponentArray<UPointLightComponent*> RingLights(Ring->GetOwner());
	for (UPointLightComponent* Light : RingLights)
	{
		if (LoweredLights.Contains(Light)) { continue; }
		LoweredLights.Add(Light, Light->GetRelativeLocation());
		FVector Coals = Light->GetComponentLocation();
		Coals.Z = Ring->GetComponentLocation().Z + UnderPotLightCm;
		Light->SetWorldLocation(Coals);
	}
}

void UAcFireplaceFireComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	PresentationLoad.Reset();
	if (AcWorldTeardown::IsWorldTearingDown(GetWorld()))
	{
		StandIn = nullptr;
		Super::OnComponentDestroyed(bDestroyingHierarchy);
		return;
	}
	// A lava run fire's sprites are the run's to show or hide (UAcLavaRunComponent).
	if (!IsValid(Source) || !UAcLavaRunComponent::IsRunFire(*Source))
	{
		SetRetailFlameReplaced(false);
	}
	ReleaseHost();
	if (IsValid(StandIn))
	{
		UAcFireComponent::Retire(*StandIn);
		StandIn->DestroyComponent();
	}
	if (const UMeshComponent* Burning = Fireplace.Get(); Burning && (Host == EHost::Fireplace || IsBrazierKit()))
	{
		UAcAuthoredPropComponent::SetFireplaceBurning(*Burning, *this, false);
	}
	StandIn = nullptr;
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
