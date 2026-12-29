#include "AcPrefabLightSlotComponent.h"
#include "AcPlacedContent.h"

#include "AcAssetLibrary.h"
#include "AcAuthoredPropComponent.h"
#include "AcChandelierChain.h"
#include "AcDungeonAmbientChannels.h"
#include "AcDungeonChandelierFit.h"
#include "AcDungeonMode.h"
#include "AcFireComponent.h"
#include "AcFlameFlicker.h"
#include "AcPropFireProfiles.h"
#include "AcBridgeLog.h"
#include "AcEffectsDomain.h"
#include "AcGharundimF38.h"
#include "AcGlowSphere.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcParticleGlowCard.h"
#include "AcSetupLightService.h"
#include "AcStaticParticles.h"
#include "AcFixtureLight.h"
#include "AcPrimitiveDataSlots.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerTypes.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcHangingSway.h"
#include "Util/AcMeshCollision.h"

// A slot whose assets are still loading retries at this interval.
static constexpr float AcSlotBuildRetrySeconds = 0.25f;
// A slot that should show but stays dark this long logs which gate holds it, once.
static constexpr float AcSlotHoldWarnSeconds = 5.0f;
static const FLinearColor AcBankQuartzTint(1.f, .60f, .27f);
static constexpr float AcBankQuartzReachCm = 540.f;
// A ghost slot: the engine's unlit translucent debug material, tinted pale blue (its alpha is the opacity).
// Unlit, so it reads in a dark room; bright enough to pick out against stone and timber.
static const TCHAR* AcSlotGhostMaterialPath = TEXT("/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent.M_SimpleUnlitTranslucent");
static const FLinearColor AcSlotGhostColor(0.8f, 1.4f, 2.4f, 0.65f);

// The chain unit and the ceiling plate keep the chandelier's frame. Lowered so the bottom link runs through
// the lantern's ring; the plate stands a chain section higher, as the chandelier's own drop chain hangs from it.
static constexpr double AcLanternChainOffsetCm = -163.4;

struct FLanternFixingPart
{
	FSoftObjectPath Mesh;
	double OffsetCm = 0.0;
};

static TArray<FLanternFixingPart> LanternFixingParts(EAcLanternFixing Fixing)
{
	if (Fixing == EAcLanternFixing::None) { return {}; }
	if (Fixing == EAcLanternFixing::Bracket)
	{
		return {{AcTownDecorationAssets::ObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_LampBracket")), 0.0}};
	}
	const FString Chandelier = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_hex_chandelier_");
	TArray<FLanternFixingPart> Parts{{AcTownDecorationAssets::ObjectPath(Chandelier + TEXT("link_chain")), AcLanternChainOffsetCm}};
	if (Fixing == EAcLanternFixing::CeilingChain)
	{
		for (const TCHAR* Part : {TEXT("plate_iron"), TEXT("plate_edge"), TEXT("plate_fitting")})
		{
			Parts.Add({AcTownDecorationAssets::ObjectPath(Chandelier + Part), AcLanternChainOffsetCm + AcChandelierChain::SectionCm});
		}
	}
	return Parts;
}

static const TArray<FSoftObjectPath>& QuartzPocketMeshes()
{
	static const TArray<FSoftObjectPath> Paths{
		AcTownDecorationAssets::ObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/Quartz/SM_shell")),
		AcTownDecorationAssets::ObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/Quartz/SM_inclusion"))
	};
	return Paths;
}

static TArray<FSoftObjectPath> MineLanternMeshes(EAcLightSlotKind Kind)
{
	TArray<FSoftObjectPath> Paths = AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::CottageLantern);
	if (Kind == EAcLightSlotKind::MineBracketLantern)
	{
		Paths.Emplace(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_LampBracket.SM_LampBracket"));
	}
	else if (Kind == EAcLightSlotKind::MineHoistLantern)
	{
		Paths.Emplace(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_LampHoist.SM_LampHoist"));
		Paths.Emplace(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_LampHoistMount.SM_LampHoistMount"));
	}
	return Paths;
}

namespace
{
	// A working oil lamp has the same pool on every post, plate and
	// bracket. Room recipes choose where and how many to hang.
	struct FMineLanternLight
	{
		float Intensity = 1550.f;
		float ReachCm = 1350.f;
		float Falloff = 11.5f;
		float SpecularScale = .12f;
	};
}

static bool IsGutteringMineLantern(EAcLightSlotKind Kind, const FString& SlotId)
{
	return Kind == EAcLightSlotKind::MineBracketLantern && SlotId == TEXT("bank-door");
}

static FMineLanternLight MineLanternLight(EAcLightSlotKind Kind, const FString& SlotId, EAcLanternWick Wick)
{
	FMineLanternLight Profile;
	if (IsGutteringMineLantern(Kind, SlotId)) { Profile = {245.f, 1100.f, 2.7f, .24f}; }
	else if (Kind == EAcLightSlotKind::MineBankLantern) { Profile = {290.f, 1260.f, 2.55f, .2f}; }
	else if (Kind == EAcLightSlotKind::MineHoistLantern) { Profile = {345.f, 1420.f, 2.9f, .33f}; }
	// The retail fixture still owns the passage. Let a low wick light
	// the bank immediately around the cage with the same pulse as the glass.
	if (Wick == EAcLanternWick::Low)
	{
		Profile.Intensity *= .30f;
		Profile.ReachCm *= .55f;
	}
	return Profile;
}

static bool IsOilLamp(EAcLightSlotKind Kind)
{
	return Kind == EAcLightSlotKind::PassageOilLamp || Kind == EAcLightSlotKind::RoomOilLamp ||
		Kind == EAcLightSlotKind::GratedRoomOilLamp;
}

static float OilLampIntensity(EAcLightSlotKind Kind)
{
	return Kind == EAcLightSlotKind::PassageOilLamp ? 255.f : 395.f;
}

UAcPrefabLightSlotComponent::UAcPrefabLightSlotComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

UAcPrefabLightSlotComponent* UAcPrefabLightSlotComponent::Create(UStaticMeshComponent& Anchor, uint32 CellId,
	const FAcLightSlot& Slot, bool bGhost, UAcAssetLibrary* InAssets, UAcEffectsDomain* InEffects)
{
	AActor* Owner = Anchor.GetOwner();
	if (!Owner) { return nullptr; }
	UAcPrefabLightSlotComponent* Component = NewObject<UAcPrefabLightSlotComponent>(Owner);
	Component->SlotId = Slot.Id;
	Component->Kind = Slot.Kind;
	Component->LanternWick = Slot.Wick;
	Component->Mount = Slot.Mount;
	Component->FixtureSetup = Slot.FixtureSetup;
	Component->bRock = Slot.bRock;
	Component->bStoryTorch = Slot.bStoryTorch;
	Component->bChamberQuartz = Slot.bChamberQuartz;
	Component->bRecessedQuartz = Slot.bRecessedQuartz;
	Component->bCeilingQuartz = Slot.bCeilingQuartz;
	Component->MoodyQuartzSpill = Slot.MoodyQuartzSpill;
	Component->Chain = Slot.Chain;
	Component->Fixing = Slot.Fixing;
	Component->bWarm = Slot.bWarm;
	Component->bBroadChandelier = Slot.bBroadChandelier;
	Component->AnchorCellId = CellId;
	Component->bGhost = bGhost;
	Component->AnchorMesh = &Anchor;
	Component->Assets = InAssets;
	Component->Effects = InEffects;
	// The torch's flame light follows the shared flicker policy every frame; a fixture's light is the
	// effects domain's, so the fixture owner (and a ghost, which has no light) only needs prompt visibility.
	Component->PrimaryComponentTick.TickInterval =
		Slot.Kind != EAcLightSlotKind::Fixture && Slot.Kind != EAcLightSlotKind::QuartzPocket && !bGhost ? 0.0f : 0.25f;
	Owner->AddInstanceComponent(Component);
	Component->RegisterComponent();
	if (Slot.Fixing != EAcLanternFixing::None)
	{
		// The slot's own retries build it once this is in.
		TArray<FSoftObjectPath> Meshes;
		for (const FLanternFixingPart& Part : LanternFixingParts(Slot.Fixing)) { Meshes.Add(Part.Mesh); }
		Component->FixingLoad = UAssetManager::GetStreamableManager().RequestAsyncLoad(MoveTemp(Meshes),
			FStreamableDelegate(), FStreamableManager::AsyncLoadHighPriority);
	}
	const bool bLantern = IsMineLantern(Slot.Kind);
	if (!Component->TryBuild() && (Slot.Kind == EAcLightSlotKind::QuartzPocket || bLantern))
	{
		// On a cold tunnel start load the fixture ahead of background scenery.
		auto Loaded = FStreamableDelegate::CreateWeakLambda(Component, [Component]()
		{
			Component->bFailed = !Component->TryBuild();
		});
		if (!UAssetManager::GetStreamableManager().RequestAsyncLoad(bLantern ? MineLanternMeshes(Slot.Kind) : QuartzPocketMeshes(), MoveTemp(Loaded),
			FStreamableManager::AsyncLoadHighPriority))
		{
			Component->bFailed = true;
		}
	}
	return Component;
}

UAcPrefabLightSlotComponent* UAcPrefabLightSlotComponent::CreateFitted(UStaticMeshComponent& Anchor, uint32 CellId,
	const FAcLightSlot& Slot, UAcAssetLibrary* Assets, UAcEffectsDomain* Effects, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	UAcPrefabLightSlotComponent* Component = Create(Anchor, CellId, Slot, false, Assets, Effects);
	if (Component && Slot.Kind == EAcLightSlotKind::Fixture && AcAuthoredProp::Role(Slot.FixtureSetup) == AcAuthoredProp::ERole::Chandelier)
	{
		const FVector Mount = Slot.Mount.GetLocation();
		const double Rise = AcChandelierChain::PlateAboveMountCm + AcChandelierChain::SectionCm * AcChandelierChain::Sections(Slot.Chain);
		const FVector LocalPlate(Mount.X, -Mount.Y, Mount.Z + Rise);
		const FVector Plate = Cell.AcPos + Cell.AcRot.GetNormalized().RotateVector(LocalPlate / 100.0);
		AcDungeonChandelierFit::Bind(*Component, Plate, Slot.FixtureSetup, FindCell);
	}
	return Component;
}

bool UAcPrefabLightSlotComponent::Matches(const FAcLightSlot& Slot, bool bAsGhost) const
{
	return bAsGhost == bGhost && Slot.Kind == Kind && Slot.Wick == LanternWick && Slot.FixtureSetup == FixtureSetup && Slot.bRock == bRock &&
		Slot.Chain == Chain && Slot.Fixing == Fixing && Slot.bWarm == bWarm && Slot.bBroadChandelier == bBroadChandelier && Slot.bStoryTorch == bStoryTorch &&
		Slot.bChamberQuartz == bChamberQuartz && Slot.bCeilingQuartz == bCeilingQuartz &&
		Slot.bRecessedQuartz == bRecessedQuartz &&
		Slot.MoodyQuartzSpill == MoodyQuartzSpill && Slot.Mount.Equals(Mount, 0.05);
}

void UAcPrefabLightSlotComponent::MakeGhost(UStaticMeshComponent& Mesh)
{
	if (!GhostMaterial)
	{
		if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, AcSlotGhostMaterialPath))
		{
			GhostMaterial = UMaterialInstanceDynamic::Create(Base, this);
			GhostMaterial->SetVectorParameterValue(TEXT("Color"), AcSlotGhostColor);
		}
	}
	for (int32 Index = 0; GhostMaterial && Index < Mesh.GetNumMaterials(); ++Index) { Mesh.SetMaterial(Index, GhostMaterial); }
	Mesh.SetCastShadow(false);
}

bool UAcPrefabLightSlotComponent::TryBuild()
{
	if (bBuilt || bFailed) { return bBuilt; }
	if (!IsValid(AnchorMesh)) { return false; }
	bBuilt = Kind == EAcLightSlotKind::Fixture ? BuildFixture(*AnchorMesh) : BuildWallTorch(*AnchorMesh);
	return bBuilt;
}

namespace
{
enum class EPassageMineral : uint8
{
	Fissure,
	Vein,
	QuietPocket,
	Cluster
};
}

static EPassageMineral PassageMineral(uint32 CellId)
{
	// Spread consecutive cell numbers over the four treatments.
	return static_cast<EPassageMineral>((CellId * 2654435769u) >> 30);
}

bool UAcPrefabLightSlotComponent::BuildWallTorch(UStaticMeshComponent& Anchor)
{
	TArray<UStaticMesh*> Parts;
	const bool bGratedRoom = Kind == EAcLightSlotKind::GratedRoomOilLamp;
	const bool bOilLamp = IsOilLamp(Kind);
	const bool bLantern = IsMineLantern(Kind);
	const bool bQuartz = Kind == EAcLightSlotKind::QuartzPocket;
	const uint32 MineralSeed = AcPrefabLightSlots::MineralSeed(AnchorCellId, SlotId);
	const bool bAmber = (MineralSeed & 1u) != 0;
	FLinearColor MineralTint = bAmber
		? FLinearColor(1.f, .81f, .56f) : FLinearColor(.72f, .84f, 1.f);
	float MineralRadiusCm = 12.f;
	float MineralFalloff = 2.4f;
	FVector ScatterOffset = FVector::ZeroVector;
	const FVector MineralNormal = Mount.GetUnitAxis(EAxis::Y);
	const bool bFloorQuartz = bRecessedQuartz && !bCeilingQuartz && MineralNormal.Z > .8;
	if (bFloorQuartz)
	{
		// Cast along the face normal so the pool reaches the toe of a
		// steep flight. The embedded facets supply the highlights.
		const bool bOnSlope = MineralNormal.Z < .99;
		MineralTint = FLinearColor(1.f, .61f, .32f);
		MineralIntensity = bOnSlope ? 88.f : 35.f;
		MineralReachCm = bOnSlope ? 1190.f : 970.f;
		MineralRadiusCm = bOnSlope ? 64.f : 45.f;
		MineralFalloff = bOnSlope ? 2.2f : 2.8f;
		ScatterOffset = MineralNormal * (bOnSlope ? 200. : 122.) - Mount.TransformVector(AcQuartzGlowOffset);
	}
	else if (bRecessedQuartz && bCeilingQuartz)
	{
		// Let the quieter corner vein reach the wall foot. At paired exits
		// one brighter pool catches both arches and their approach.
		const bool bCentral = Mount.GetScale3D().X > 2.5;
		const bool bExits = !bCentral && Mount.GetScale3D().X > 2.3;
		MineralTint = FLinearColor(.72f, .84f, 1.f);
		MineralIntensity = bCentral ? 99.f : bExits ? 77.f : 60.f;
		MineralReachCm = bCentral ? 1275.f + FMath::Max(0.f, static_cast<float>(Mount.GetLocation().Z) + 66.f) :
			bExits ? 1060.f : 1130.f;
		// The tilted lid over the landing rises another three metres
		// from its low edge to the centre. Keep the toe inside the pool.
		if (bCentral && MineralNormal.Z > -.99 && MineralNormal.Z < -.8)
		{
			MineralReachCm += 300.f;
		}
		MineralRadiusCm = 38.f;
		ScatterOffset = Mount.TransformVectorNoScale(FVector(13., 66., 42.));
	}
	else if (bRecessedQuartz && Mount.GetScale3D().X < 1.3)
	{
		// Keep the lower corner veins warm and the higher ones cool.
		const bool bLow = Mount.GetLocation().Z < 300.;
		MineralTint = bLow ? FLinearColor(1.f, .61f, .32f) : FLinearColor(.72f, .84f, 1.f);
		MineralIntensity = bLow ? 32.f : 34.f;
		MineralReachCm = 1050.f;
		MineralRadiusCm = 38.f;
		MineralFalloff = 2.8f;
		ScatterOffset = Mount.TransformVectorNoScale(FVector(34., 121., -20.));
	}
	else if (bRecessedQuartz)
	{
		// Two cool veins at different heights between the honey-coloured lenses.
		// Throw the light just clear of the projecting ribs so it grazes the wall.
		const bool bHigh = Mount.GetScale3D().X > 2.;
		const bool bSmall = Mount.GetScale3D().X < 1.5;
		MineralTint = bHigh || bSmall ? FLinearColor(.52f, .76f, 1.f) : FLinearColor(1.f, .56f, .25f);
		MineralIntensity = bSmall ? 48.f : bHigh ? 61.f : 52.f;
		// Carry each pool onto the floor, short of the centre of the 30 m room.
		MineralReachCm = bSmall ? 930.f : bHigh ? 1195.f : 1144.f;
		MineralRadiusCm = 52.f;
		MineralFalloff = 2.8f;
		ScatterOffset = Mount.TransformVectorNoScale(FVector(34., 79., -20.));
	}
	else if (bChamberQuartz)
	{
		// Keep warm light on the banks and a cooler cue at each end of the path.
		// The high seam lights the fault itself, leaving shadow above the player.
		const bool bVault = SlotId == TEXT("vault-fault-pocket");
		const bool bBank = SlotId == TEXT("high-bank");
		const bool bExit = SlotId == TEXT("door-jamb");
		MineralTint = bBank ? AcBankQuartzTint : FLinearColor(.44f, .74f, 1.f);
		MineralIntensity = bVault ? 18.f : bBank ? 60.f : bExit ? 85.f : 42.f;
		MineralReachCm = bVault ? 410.f : bBank ? AcBankQuartzReachCm : bExit ? 720.f : 620.f;
		MineralFalloff = 3.f;
		if (SlotId == TEXT("honey-pocket"))
		{
			// Graze the return and the underside of the arch. Keep the centre
			// of the room outside the pool, even with the longer normal reach.
			MineralTint = FLinearColor(1.f, .64f, .26f);
			MineralIntensity = 44.f;
			MineralReachCm = 706.f;
			MineralRadiusCm = 38.f;
			ScatterOffset = Mount.TransformVectorNoScale(FVector(49., 78., -18.));
		}
	}
	else if (bQuartz && (SlotId == TEXT("bank-pocket") || SlotId == TEXT("lower-bank")))
	{
		const bool bGrade = SlotId == TEXT("lower-bank");
		const EPassageMineral Rock = bGrade ? EPassageMineral::Cluster : PassageMineral(AnchorCellId);
		// On a grade keep the glow lower and closer to the rock so it
		// rakes across the tread from whichever bank carries the quartz.
		const FVector Offset = bGrade ? FVector(0., 74., -70.) :
			FVector(static_cast<double>((MineralSeed >> 1) % 101u) - 50., 108., -36.);
		ScatterOffset = Mount.TransformVectorNoScale(Offset);
		MineralTint = bAmber ? FLinearColor(1.f, .67f, .38f) : FLinearColor(.58f, .79f, 1.f);
		MineralIntensity = bAmber ? 36.f : 45.f;
		MineralReachCm = bGrade ? 900.f : 812.f;
		MineralRadiusCm = 72.f;
		MineralFalloff = 2.8f;
		if (Rock == EPassageMineral::QuietPocket)
		{
			MineralIntensity *= .64f;
			MineralReachCm = 750.f;
		}
		else if (Rock == EPassageMineral::Vein)
		{
			MineralTint = FLinearColor(.58f, .79f, 1.f);
			MineralIntensity = 48.f;
		}
		else if (Rock == EPassageMineral::Fissure)
		{
			MineralTint = FLinearColor(1.f, .55f, .26f);
			MineralIntensity = 32.f;
		}
	}
	else if (bQuartz && SlotId == TEXT("turn-vault"))
	{
		// Keep the turn visible beyond the last pool without bleaching the end wall.
		MineralIntensity = 63.f;
		MineralReachCm = 830.f;
		MineralRadiusCm = 39.f;
	}
	else if (bQuartz)
	{
		// Junctions can have both a bank and a vault. Give the vault the
		// broader pool and let the wall pocket pick out the side passage.
		const bool bVault = SlotId == TEXT("vault-pocket") || SlotId == TEXT("crossing-vault");
		MineralIntensity = bVault ? 70.f : 50.f;
		MineralReachCm = bVault ? 880.f : 740.f;
		MineralRadiusCm = 42.f;
	}
	if (bQuartz)
	{
		bCoolQuartz = MineralTint.B > MineralTint.R;
		if (!bRecessedQuartz || bGhost)
		{
			for (const FSoftObjectPath& Path : QuartzPocketMeshes())
			{
				UStaticMesh* Part = Cast<UStaticMesh>(Path.ResolveObject());
				if (!Part) { return false; }
				Parts.Add(Part);
			}
		}
	}
	else if (bLantern)
	{
		for (const FSoftObjectPath& Path : MineLanternMeshes(Kind))
		{
			UStaticMesh* Part = Cast<UStaticMesh>(Path.ResolveObject());
			if (!Part) { return false; }
			Parts.Add(Part);
		}
	}
	else if (bOilLamp)
	{
		for (const TCHAR* Role : {TEXT("OilLamp"), TEXT("Wicks")})
		{
			UStaticMesh* Part = AcTownDecorationAssets::Resolve<UStaticMesh>(
				FString(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/TombOfTheDead/Passage/Meshes/SM_")) + Role);
			if (!Part) { return false; }
			Parts.Add(Part);
		}
	}
	else
	{
		// A torch held from rock swaps the iron backplate for an arm driven into the stone.
		for (const TCHAR* Role : {TEXT("wood"), bRock ? TEXT("rock_iron") : TEXT("iron"), TEXT("twine"), TEXT("flame")})
		{
			UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
				FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_")) + Role);
			if (!Mesh) { return false; }
			Parts.Add(Mesh);
		}
	}
	AActor* Owner = Anchor.GetOwner();
	if (bLantern && Kind != EAcLightSlotKind::MineBankLantern && !bGhost)
	{
		// The housing, flame and light swing together. Fallen lamps rest on the bank.
		LanternSwing = NewObject<USceneComponent>(Owner);
		Owner->AddInstanceComponent(LanternSwing);
		LanternSwing->SetupAttachment(&Anchor);
		LanternSwing->SetMobility(EComponentMobility::Movable);
		LanternSwing->RegisterComponent();
	}
	for (UStaticMesh* Part : Parts)
	{
		const bool bWickFlame = bLantern && Part->GetFName() == TEXT("SM_wall_lantern_flame");
		if (bWickFlame && LanternWick == EAcLanternWick::Out) { continue; }
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Owner);
		Owner->AddInstanceComponent(Mesh);
		const bool bHanging = LanternSwing && Part->GetFName() != TEXT("SM_LampHoistMount") &&
			Part->GetFName() != TEXT("SM_LampBracket");
		Mesh->SetupAttachment(bHanging ? LanternSwing.Get() : &Anchor);
		Mesh->SetMobility(bHanging ? EComponentMobility::Movable : Anchor.GetMobility());
		// A streamed room is static: the pose must precede registration.
		Mesh->SetRelativeTransform(Mount);
		Mesh->SetStaticMesh(Part);
		if (bLantern && !bGhost && (bWickFlame || Part->GetFName() == TEXT("SM_wall_lantern_glass")))
		{
			if (bWickFlame && LanternWick == EAcLanternWick::Low)
			{
				// Shrink the flame around the wick, not the hanging ring.
				const FVector Scale(.55, .55, .28);
				const double Base = Part->GetBoundingBox().Min.Z;
				Mesh->SetRelativeTransform(FTransform(FQuat::Identity, FVector(0., 0., Base * (1. - Scale.Z)), Scale) * Mount);
			}
			// The shared glass and flame read LampGlow from primitive data 0.
			if (bWickFlame) { LanternFlame = Mesh; }
			else { LanternGlass = Mesh; }
			Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::LampGlow, 0.f);
		}
		if (bQuartz && !bGhost)
		{
			if (UMaterialInstanceDynamic* Finish = Mesh->CreateDynamicMaterialInstance(0))
			{
				Finish->SetVectorParameterValue(TEXT("MineralTint"), MineralTint);
			}
		}
		// The small housing must not swallow its own flame light, nor catch the camera on a wall.
		Mesh->SetCastShadow(false);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		AcUtil::OptOutOfCameraCollision(*Mesh);
		AcDungeonAmbientChannels::SelectProp(*Mesh);
		Mesh->SetVisibility(false);
		Mesh->ComponentTags.Add(TEXT("MattekarPrefabLightSlot"));
		if (bGhost) { MakeGhost(*Mesh); }
		Mesh->RegisterComponent();
		TorchMeshes.Add(Mesh);
		// Mounted on the room it lights: the room's own ceiling stops the smoke.
		if (!bGhost && !bQuartz && !bLantern && Part == Parts.Last())
		{
			if (bOilLamp)
			{
				// Both flame shapes share one mesh. Seat a kit wick on each lip of the bowl.
				AcFire::FProfile Wick = AcFire::OilLampFlame();
				for (const double OffsetX : {-18.5, 18.5})
				{
					Wick.Base = AcFire::OilLampFlame().Base + FVector(OffsetX, 15, 50.7);
					UAcFireComponent::ReplaceFlame(*Mesh, Wick, EAcFireCeiling::IncludingOwner);
				}
			}
			else
			{
				UAcFireComponent::ReplaceFlame(*Mesh, AcFire::WallTorch(), EAcFireCeiling::IncludingOwner);
			}
		}
	}
	if (bGhost || LanternWick == EAcLanternWick::Out) { return true; }
	TorchLight = NewObject<UPointLightComponent>(Owner);
	Owner->AddInstanceComponent(TorchLight);
	TorchLight->SetupAttachment(LanternSwing ? LanternSwing.Get() : &Anchor);
	TorchLight->SetMobility(EComponentMobility::Movable);
	const FVector FlameOffset = bLantern ? AcMineWickOffset : AcWallTorchFlameOffset;
	const bool bBankLantern = Kind == EAcLightSlotKind::MineBankLantern;
	if (bBankLantern)
	{
		// The wick is bedded 5 cm above the bank. Scatter outward through
		// the exposed glass so the slope and boards don't swallow the pool.
		// Keep the actual wick position for clearance and retail coverage.
		ScatterOffset = Mount.GetUnitAxis(EAxis::X) * 78.;
	}
	TorchLight->SetRelativeLocation(Mount.TransformPosition(bQuartz ? AcQuartzGlowOffset : FlameOffset) + ScatterOffset);
	TorchLight->SetVisibility(false);
	TorchLight->ComponentTags.Add(TEXT("MattekarPrefabLightSlot"));
	if (bQuartz)
	{
		TorchLight->ComponentTags.Add(TEXT("MattekarQuartzLight"));
		TorchLight->SetUseInverseSquaredFalloff(false);
		TorchLight->SetIntensityUnits(ELightUnits::Unitless);
		TorchLight->SetIntensity(MineralIntensity);
		TorchLight->SetLightFalloffExponent(MineralFalloff);
		TorchLight->SetAttenuationRadius(MineralReachCm);
		TorchLight->SetSourceRadius(MineralRadiusCm);
		if (bFloorQuartz) { TorchLight->SetSpecularScale(0.f); }
		TorchLight->SetLightColor(MineralTint, false);
		TorchLight->SetCastShadows(true);
	}
	else if (bLantern)
	{
		TorchLight->SetUseInverseSquaredFalloff(false);
		TorchLight->SetIntensityUnits(ELightUnits::Unitless);
		const FMineLanternLight Profile = MineLanternLight(Kind, SlotId, LanternWick);
		TorchLight->SetIntensity(Profile.Intensity);
		TorchLight->SetLightFalloffExponent(Profile.Falloff);
		TorchLight->SetAttenuationRadius(Profile.ReachCm);
		TorchLight->SetSpecularScale(Profile.SpecularScale);
		TorchLight->SetSourceRadius(bBankLantern ? 18.f : 5.f);
		TorchLight->SetLightColor(bBankLantern ? FLinearColor(1.f, .76f, .45f) : FLinearColor(1.f, .68f, .33f), false);
		TorchLight->SetCastShadows(true);
	}
	else if (bStoryTorch)
	{
		TorchLight->SetUseInverseSquaredFalloff(false);
		TorchLight->SetIntensityUnits(ELightUnits::Unitless);
		const bool bPassageLamp = Kind == EAcLightSlotKind::PassageOilLamp;
		const float Intensity = bOilLamp ? OilLampIntensity(Kind) : 240.f;
		TorchLight->SetIntensity(Intensity);
		TorchLight->SetLightFalloffExponent(bGratedRoom ? 3.f : 4.8f);
		const float RoomRadius = bGratedRoom ? 1820.f : 1150.f;
		TorchLight->SetAttenuationRadius(bOilLamp ? (bPassageLamp ? 730.f : RoomRadius) : 850.f);
		TorchLight->SetSourceRadius(10.f);
		TorchLight->SetLightColor(FLinearColor(1.f, .74f, .50f), false);
		TorchLight->SetCastShadows(true);
	}
	else
	{
		TorchLightService = NewObject<UAcSetupLightService>(this);
		TorchLightService->RegisterAuthoredLight(*TorchLight, AcWallTorchFlameColor, /*bOutdoor*/ false, 7.5f, 0,
			&AcFixtureLight::SlotWallTorch());
	}
	TorchLight->RegisterComponent();
	if (bQuartz && !bRecessedQuartz)
	{
		QuartzHaze = AcGlowSphere::Create(*Owner, *TorchLight);
		if (QuartzHaze)
		{
			QuartzHaze->SetAbsolute(false, false, true);
			QuartzHaze->SetRelativeLocation(-ScatterOffset);
			QuartzHaze->SetVisibility(false);
			AcGlowSphere::SetShape(*QuartzHaze, 70.f, MineralTint * .085f, static_cast<float>(MineralSeed % 1024u) / 64.f);
			QuartzHaze->RegisterComponent();
		}
	}
	return true;
}

bool UAcPrefabLightSlotComponent::BuildFixture(UStaticMeshComponent& Anchor)
{
	bool bPending = false;
	UStaticMesh* Mesh = Assets ? Assets->ResolveStreamedMesh(FixtureSetup, &bPending) : nullptr;
	if (!Mesh)
	{
		if (!bPending)
		{
			bFailed = true;
			UE_LOG(LogAcBridge, Warning, TEXT("Prefab light slot %s: fixture setup 0x%08X has no mesh"),
				*SlotId, FixtureSetup);
		}
		return false;
	}
	const TArray<FLanternFixingPart> FixingParts = LanternFixingParts(Fixing);
	for (const FLanternFixingPart& Part : FixingParts)
	{
		if (!Cast<UStaticMesh>(Part.Mesh.ResolveObject()))
		{
			bFailed = !FixingLoad || FixingLoad->HasLoadCompleted();
			return false;
		}
	}
	UWorld* World = GetWorld();
	if (!World) { return false; }
	FTransform Placement = Mount * Anchor.GetComponentTransform();
	Placement.SetScale3D(FVector::OneVector);
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), Placement, Params);
	if (!Actor) { return false; }
	UStaticMeshComponent* Root = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Root);
	Actor->SetActorTransform(Placement);
	Root->SetMobility(EComponentMobility::Static);
	Root->SetStaticMesh(Mesh);
	// Presentation only: the retail world has no such object, so nothing may collide with it.
	Root->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Root->SetGenerateOverlapEvents(false);
	Root->SetCanEverAffectNavigation(false);
	AcUtil::OptOutOfCameraCollision(*Root);
	if (AcDungeonAmbientChannels::IsAuthoredArt(*Mesh)) { AcDungeonAmbientChannels::SelectProp(*Root); }
	AcWorldStreamerPrivate::TagSourceModel(*Root, FixtureSetup);
	Root->ComponentTags.Add(TEXT("MattekarPrefabLightSlot"));
	if (bGhost) { MakeGhost(*Root); }
	Root->RegisterComponent();
	if (!FixingParts.IsEmpty())
	{
		for (const FLanternFixingPart& Part : FixingParts)
		{
			AddFixing(*Root, *CastChecked<UStaticMesh>(Part.Mesh.ResolveObject()), Part.OffsetCm);
		}
		// The ironwork's own components hold the meshes from here.
		FixingLoad.Reset();
	}
	// What holds a lantern does not change its light; the store's two carry the warmer one.
	if (bWarm) { Actor->Tags.Add(AcFixtureLight::FixedLanternTag); }
	if (!bGhost)
	{
		UAcAuthoredPropComponent::Attach(*Root, FixtureSetup);
		if (bBroadChandelier) { Actor->Tags.Add(AcFixtureLight::BroadChandelierTag); }
		// A medium or long chain lowers the chandelier from its plate (#4281) and burns warmer: tuned in a
		// dungeon, where the retail light's yellow turned a plank ceiling green.
		if (Chain != EAcChandelierChain::Short && AcAuthoredProp::Role(FixtureSetup) == AcAuthoredProp::ERole::Chandelier)
		{
			UAcAuthoredPropComponent::SetChainSections(*Root, AcChandelierChain::Sections(Chain));
			Actor->Tags.Add(AcFixtureLight::WarmChandelierTag);
		}
	}
	if (Effects && !bGhost)
	{
		Effects->AttachSetupLights(Actor, FixtureSetup, /*bActive*/ true, /*OutComponents*/ nullptr,
			/*bOutdoor*/ false, /*bFixtureHousing*/ true);
		// The setup's own particle program is its visible flame (a chandelier's candles, which the
		// authored replacement restyles): placed furniture gets it from the streamer, so must this.
		if (UAcStaticParticleComponent* Program = Effects->AttachStaticParticleProgram(Actor, FixtureSetup, AnchorCellId))
		{
			// The slot's fixture exists only in Mattekar's presentation; Original View draws retail's world.
			Program->MarkRemasteredOnly();
			AcGharundimF38::AttachFixture(*Program, Anchor);
		}
	}
	Actor->SetActorHiddenInGame(true);
	FixtureActor = Actor;
	return true;
}

void UAcPrefabLightSlotComponent::AddFixing(UStaticMeshComponent& Lantern, UStaticMesh& Mesh, double OffsetCm)
{
	UStaticMeshComponent* Iron = NewObject<UStaticMeshComponent>(Lantern.GetOwner());
	Lantern.GetOwner()->AddInstanceComponent(Iron);
	Iron->SetupAttachment(&Lantern);
	Iron->SetMobility(Lantern.Mobility);
	Iron->SetRelativeLocation(FVector(0.0, 0.0, OffsetCm));
	Iron->SetStaticMesh(&Mesh);
	// As the lantern's own housing: thin iron beside the flame, never in the camera's way.
	Iron->SetCastShadow(false);
	Iron->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Iron->SetGenerateOverlapEvents(false);
	Iron->SetCanEverAffectNavigation(false);
	AcUtil::OptOutOfCameraCollision(*Iron);
	AcDungeonAmbientChannels::SelectProp(*Iron);
	Iron->ComponentTags.Add(TEXT("MattekarPrefabLightSlot"));
	if (bGhost) { MakeGhost(*Iron); }
	Iron->RegisterComponent();
}

static const FMattekarRenditionFamilyStatus* FindWorldArtStatus(const UWorld* World)
{
	const UGameInstance* Game = World ? World->GetGameInstance() : nullptr;
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	if (!Rendition) { return nullptr; }
	for (const FMattekarRenditionFamilyStatus& Family : Rendition->GetStatusSnapshotRef().Families)
	{
		if (Family.Family == EMattekarRenditionFamily::WorldArt) { return &Family; }
	}
	return nullptr;
}

const TCHAR* UAcPrefabLightSlotComponent::HoldingGate(const FHoldState& State)
{
	// Classic keeps the slot dark by choice, and a room that is not shown keeps its lights dark by design.
	if (!State.bRemasteredWanted || State.bOwnerHidden || !State.bAnchorDrawn) { return nullptr; }
	if (State.bBuildFailed) { return TEXT("its assets failed to load"); }
	if (!State.bBuilt) { return TEXT("its assets are still loading"); }
	if (!State.bEffectiveRemastered) { return TEXT("Remastered World Art is requested but not yet in effect"); }
	if (State.bWallMissing) { return TEXT("the fitted wall its recessed quartz needs is not shown"); }
	return nullptr;
}

UAcPrefabLightSlotComponent::FHoldState UAcPrefabLightSlotComponent::FindHoldState(
	const FMattekarRenditionFamilyStatus* WorldArt) const
{
	constexpr uint8 RemasteredBit = 1u << static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered);
	FHoldState State;
	State.bBuilt = bBuilt;
	State.bBuildFailed = bFailed;
	State.bRemasteredWanted = WorldArt && WorldArt->Requested == EMattekarRenditionChoiceV1::Remastered &&
		(WorldArt->AvailableMask & RemasteredBit) != 0;
	if (!State.bRemasteredWanted)
	{
		return State;
	}
	State.bEffectiveRemastered = WorldArt && WorldArt->Effective == EMattekarRenditionChoiceV1::Remastered;
	State.bOwnerHidden = GetOwner()->IsHidden();
	State.bAnchorDrawn = IsValid(AnchorMesh) && UAcHoltburgPresentationComponent::IsDrawn(*AnchorMesh);
	State.bWallMissing = bRecessedQuartz && bPresented && IsValid(TorchLight) && !TorchLight->IsVisible();
	return State;
}

void UAcPrefabLightSlotComponent::CountPlaced(FAcPlacedContentCount& OutCount) const
{
	if (bPresented && !bRecessedQuartz)
	{
		OutCount.AddStanding();
		return;
	}
	const FHoldState State = FindHoldState(FindWorldArtStatus(GetWorld()));
	if (const TCHAR* Gate = HoldingGate(State))
	{
		OutCount.AddMissing([this, Gate]()
		{
			return FString::Printf(TEXT("light slot %s in cell 0x%08X: %s"), *SlotId, AnchorCellId, Gate);
		});
	}
	else if (bPresented)
	{
		OutCount.AddStanding();
	}
	else
	{
		OutCount.AddLeftOut(State.bRemasteredWanted ? TEXT("room not shown") : TEXT("World Art is not Remastered"));
	}
}

void UAcPrefabLightSlotComponent::ReportHold(float DeltaTime, const FMattekarRenditionFamilyStatus* WorldArt)
{
	// A shown slot is held only when its recessed light still waits on the wall.
	if (bHoldReported || bGhost || (bPresented && !bRecessedQuartz))
	{
		HeldSeconds = 0.0f;
		return;
	}
	const TCHAR* Gate = HoldingGate(FindHoldState(WorldArt));
	if (!Gate)
	{
		HeldSeconds = 0.0f;
		return;
	}
	HeldSeconds += DeltaTime;
	if (HeldSeconds < AcSlotHoldWarnSeconds) { return; }
	bHoldReported = true;
	UE_LOG(LogAcBridge, Warning, TEXT("Prefab light slot %s in cell 0x%08X is still dark after %.1f s: %s (#8625)"),
		*SlotId, AnchorCellId, HeldSeconds, Gate);
}

// One clearance-tested mount owns both the light and the mineral in the rock.
void UAcPrefabLightSlotComponent::UpdateMineral(bool bEnabled)
{
	if (Kind != EAcLightSlotKind::QuartzPocket || bGhost || !IsValid(TorchLight))
	{
		return;
	}
	const bool bBank = bChamberQuartz && SlotId == TEXT("high-bank") && AnchorCellId % 3u != 0;
	const EPassageMineral Rock = PassageMineral(AnchorCellId);
	const bool bStraight = !bChamberQuartz && SlotId == TEXT("bank-pocket");
	const bool bHot = bBank ? AnchorCellId % 3u == 2 : bStraight && Rock == EPassageMineral::Fissure;
	UStaticMeshComponent* Wall = nullptr;
	const bool bHoney = bChamberQuartz && SlotId == TEXT("honey-pocket");
	if (bEnabled && (bBank || bCoolQuartz || bHot || bHoney || bRecessedQuartz))
	{
		for (USceneComponent* Child : AnchorMesh->GetAttachChildren())
		{
			if (!IsValid(Child) || !Child->IsVisible()) { continue; }
			const bool bHost = bRecessedQuartz ? (Child->ComponentHasTag(TEXT("dark_chamber")) ||
				(bChamberQuartz && Child->ComponentHasTag(TEXT("excavated_chamber"))) ||
				Child->ComponentHasTag(TEXT("gray_vault")) || Child->ComponentHasTag(TEXT("warm_vault"))) :
				bChamberQuartz ? Child->ComponentHasTag(TEXT("excavated_chamber")) :
				Child->ComponentHasTag(TEXT("gray_straight")) || Child->ComponentHasTag(TEXT("gray_descent")) ||
				Child->ComponentHasTag(TEXT("gray_junction")) || Child->ComponentHasTag(TEXT("gray_crossing")) ||
				Child->ComponentHasTag(TEXT("gray_landing")) || Child->ComponentHasTag(TEXT("gray_elbow")) ||
				Child->ComponentHasTag(TEXT("warm_passage"));
			if (bHost)
			{
				Wall = Cast<UStaticMeshComponent>(Child);
				break;
			}
		}
	}
	const bool bFissure = Wall && bHot;
	if (bRecessedQuartz)
	{
		// A shader-only pocket cannot explain a light while its wall is streaming.
		TorchLight->SetVisibility(Wall && bEnabled);
	}
	const bool bMoody = bEnabled &&
		AcDungeonMode::EffectiveMode(UMattekarPlayerSettings::Get()->GetDungeonMode()) == EAcDungeonMode::Moody;
	if (bMoody != bMoodyMineral || (bBank && MineralWall != Wall))
	{
		// Narrow the pools where a vault and bank overlap. Leave the
		// fracture accents alone and keep a longer reach over a descent.
		bMoodyMineral = bMoody;
		float Intensity = MineralIntensity;
		float ReachCm = bBank && Wall ? (bFissure ? 485.f : 645.f) : MineralReachCm;
		if (bMoody && bCeilingQuartz)
		{
			Intensity *= .60f;
			if (!bRecessedQuartz) { ReachCm *= .70f; }
		}
		else if (bMoody && !bHot)
		{
			Intensity *= .88f;
			// Recessed seams keep their coverage on the dark rock in Moody.
			if (!bRecessedQuartz)
			{
				ReachCm *= SlotId == TEXT("lower-bank") ? .90f : bCoolQuartz ? .76f : .80f;
			}
		}
		if (bMoody && MoodyQuartzSpill < 1.f)
		{
			Intensity *= FMath::Lerp(.45f, 1.f, MoodyQuartzSpill);
			ReachCm *= FMath::Lerp(.36f, 1.f, MoodyQuartzSpill);
		}
		TorchLight->SetIntensity(Intensity);
		TorchLight->SetAttenuationRadius(ReachCm);
	}
	if (MineralWall == Wall)
	{
		return;
	}
	// A junction can show a bank and a vault simultaneously. Each slot
	// clears only its own two vectors as the room streams or changes view.
	// The vault chart projects onto the horizontal plane in either direction.
	const bool bHorizontal = bCeilingQuartz || (bRecessedQuartz && Mount.GetUnitAxis(EAxis::Y).Z > .8);
	const int32 DataIndex = bHorizontal ? AcPrimitiveDataSlots::MineralVault : AcPrimitiveDataSlots::MineralBank;
	if (UStaticMeshComponent* Previous = MineralWall.Get())
	{
		Previous->SetCustomPrimitiveDataVector3(DataIndex + AcPrimitiveDataSlots::MineralStrikeOffset, FVector::ZeroVector);
	}
	MineralWall = Wall;
	const double Width = Mount.GetScale3D().X;
	const bool bSeam = Wall && bStraight && bCoolQuartz && (Rock == EPassageMineral::QuietPocket || Width < 1.3);
	if (Wall)
	{
		// Both finishes read the mount and strike in the generated tile's
		// local centimetres. A zero strike leaves the ordinary rock untouched.
		const FTransform Local = Mount.GetRelativeTransform(Wall->GetRelativeTransform());
		// The ceiling shader projects both axes from this vector. X
		// scale selects the light profile, Z sizes just the fracture.
		const double VeinScale = bRecessedQuartz && bCeilingQuartz ? Mount.GetScale3D().Z : 1.;
		const FVector Strike = Local.GetUnitAxis(EAxis::X) / FMath::Max(.1, VeinScale);
		const double Seed = 1. + static_cast<double>(AnchorCellId % 127u) / 127.;
		const double Growth = bCoolQuartz ? (bSeam ? .74 : Width > 2. ? 1.4 : 1.) : 0.;
		Wall->SetCustomPrimitiveDataVector4(DataIndex, FVector4(Local.GetTranslation(), Growth));
		Wall->SetCustomPrimitiveDataVector3(DataIndex + AcPrimitiveDataSlots::MineralStrikeOffset, FVector(Strike.X, Strike.Y, bFissure ? -Seed : Seed));
	}
	// If the fitted wall is absent the original pocket still explains the light.
	for (UStaticMeshComponent* Mesh : TorchMeshes)
	{
		if (IsValid(Mesh)) { Mesh->SetVisibility(bEnabled && !bFissure && !bSeam); }
	}
	if (!bBank)
	{
		return;
	}
	TorchLight->SetLightColor(bFissure ? FLinearColor(1.f, .33f, .095f) : AcBankQuartzTint, false);
	TorchLight->SetSourceRadius(Wall ? (bFissure ? 24.f : 41.f) : 12.f);
}

void UAcPrefabLightSlotComponent::Present(bool bEnabled)
{
	if (bEnabled == bPresented) { return; }
	bPresented = bEnabled;
	for (UStaticMeshComponent* Mesh : TorchMeshes)
	{
		if (IsValid(Mesh)) { Mesh->SetVisibility(bEnabled); }
	}
	if (IsValid(TorchLight)) { TorchLight->SetVisibility(bEnabled); }
	if (IsValid(FixtureActor)) { FixtureActor->SetActorHiddenInGame(!bEnabled); }
}

void UAcPrefabLightSlotComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const FMattekarRenditionFamilyStatus* WorldArt = FindWorldArtStatus(GetWorld());
	if (!bBuilt && !bFailed)
	{
		BuildRetrySeconds -= DeltaTime;
		if (BuildRetrySeconds > 0.0f || !TryBuild())
		{
			if (BuildRetrySeconds <= 0.0f) { BuildRetrySeconds = AcSlotBuildRetrySeconds; }
			ReportHold(DeltaTime, WorldArt);
			return;
		}
	}
	if (!bBuilt)
	{
		ReportHold(DeltaTime, WorldArt);
		return;
	}
	// Shown with the room it lights: Remastered World Art, and the shell drawn, itself or by the authored
	// mesh that replaces it (#3640).
	const bool bEnabled = WorldArt && WorldArt->Effective == EMattekarRenditionChoiceV1::Remastered && IsValid(AnchorMesh) && UAcHoltburgPresentationComponent::IsDrawn(*AnchorMesh) &&
		!GetOwner()->IsHidden();
	Present(bEnabled);
	UpdateMineral(bEnabled);
	if (bEnabled && LanternSwing)
	{
		// The hoist swings from the sheave axle. Short lamps hang by the ring at the mesh origin.
		const FVector Pivot = Kind == EAcLightSlotKind::MineHoistLantern
			? Mount.TransformPosition(FVector(12., 0., 130.6)) : Mount.GetLocation();
		const FTransform& Frame = AnchorMesh->GetComponentTransform();
		LanternSwing->SetRelativeTransform(AcHangingSway::IsInReach(*GetWorld(), Frame.TransformPosition(Pivot))
			? AcHangingSway::Pose(*GetWorld(), WindCollection, Frame, Pivot, Mount.TransformPosition(AcMineWickOffset))
			: FTransform::Identity);
	}
	ReportHold(DeltaTime, WorldArt);
	if (QuartzHaze)
	{
		const bool bShowHaze = bEnabled && Assets && !AcGlowCard::AreShown(Assets->GetRequestedEffectsRendition());
		QuartzHaze->SetVisibility(bShowHaze);
		if (bShowHaze)
		{
			AcGlowSphere::SetDrift(*QuartzHaze, GetWorld()->GetTimeSeconds() * .65);
		}
	}
	if (bEnabled && (LanternFlame || (TorchLight && IsOilLamp(Kind))))
	{
		const uint32 Seed = HashCombineFast(AnchorCellId, GetTypeHash(Mount.GetLocation()));
		if ((GFrameCounter + Seed) % AcFlameFlicker::Stride() == 0)
		{
			const float Phase = static_cast<float>(Seed % 65536u) / 256.f;
			const double Time = GetWorld()->GetTimeSeconds();
			const float Wave = AcFlameFlicker::Wave(Time, Phase);
			const float Strength = AcFlameFlicker::Strength();
			if (LanternFlame && LanternGlass)
			{
				// The panes square their signal. Keep them below the wick so
				// the flame remains visible, even at the top of a pulse.
				const bool bLow = LanternWick == EAcLanternWick::Low;
				float Glow = bLow
					? FMath::Clamp(1.f + Strength * (3.5f * Wave + 2.f * AcFlameFlicker::Wave(Time * .31, Phase)), .10f, 1.65f)
					: 1.f + Strength * Wave * .6f;
				if (TorchLight && IsGutteringMineLantern(Kind, SlotId))
				{
					// The wick catches for most of each cycle. Briefly gutter
					// without losing the threshold, even at maximum flicker.
					const float Cycle = FMath::Fmod(static_cast<float>(Time) + Phase, 8.f);
					const float Dip = FMath::SmoothStep(6.f, 6.65f, Cycle) * (1.f - FMath::SmoothStep(6.9f, 8.f, Cycle));
					Glow = FMath::Max(.35f, Glow - Dip * FMath::Min(.58f, Strength * 2.8f));
				}
				LanternGlass->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::LampGlow, (bLow ? .12f : .32f) * Glow);
				LanternFlame->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::LampGlow, (bLow ? .41f : .82f) * Glow);
				if (TorchLight) { TorchLight->SetIntensity(MineLanternLight(Kind, SlotId, LanternWick).Intensity * Glow); }
			}
			else if (TorchLight)
			{
				TorchLight->SetIntensity(OilLampIntensity(Kind) * (1.f + Strength * Wave));
			}
		}
	}
	if (IsValid(FixtureActor) && !bGhost && AcAuthoredProp::Role(FixtureSetup) == AcAuthoredProp::ERole::Chandelier)
	{
		AcDungeonChandelierFit::SetReady(*this, bEnabled && UAcAuthoredPropComponent::HasVisibleReplacement(
			*FixtureActor, FixtureSetup, FixtureActor->GetActorLocation()));
	}
	if (TorchLightService) { TorchLightService->UpdateSpawnedLights(); }
}

void UAcPrefabLightSlotComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	FixingLoad.Reset();
	UpdateMineral(false);
	AcDungeonChandelierFit::Release(*this);
	for (UStaticMeshComponent* Mesh : TorchMeshes)
	{
		if (IsValid(Mesh))
		{
			UAcFireComponent::Retire(*Mesh);
			Mesh->DestroyComponent();
		}
	}
	TorchMeshes.Reset();
	LanternGlass = nullptr;
	LanternFlame = nullptr;
	if (IsValid(QuartzHaze)) { QuartzHaze->DestroyComponent(); }
	QuartzHaze = nullptr;
	if (IsValid(TorchLight)) { TorchLight->DestroyComponent(); }
	TorchLight = nullptr;
	if (IsValid(LanternSwing)) { LanternSwing->DestroyComponent(); }
	LanternSwing = nullptr;
	if (TorchLightService) { TorchLightService->Reset(); }
	if (IsValid(FixtureActor)) { FixtureActor->Destroy(); }
	FixtureActor = nullptr;
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
