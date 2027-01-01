#include "AcCragstoneStructures.h"
#include "AcAncientSanctuary.h"
#include "AcFireplaceFireComponent.h"
#include "AcWorldStreamerTypes.h"
#include "AcDungeonAmbientChannels.h"
#include "AcCoastalFortress.h"
#include "AcSanctuarySteppedFortress.h"
#include "AcSanctuaryCrownedShrine.h"
#include "AcSanctuarySummitTower.h"
#include "AcSanctuaryTornTower.h"
#include "AcSanctuaryAscendingTowers.h"
#include "AcSanctuaryInlandFortress.h"
#include "AcSanctuaryCourtyardPaving.h"
#include "AcSanctuaryWatchtower.h"
#include "AcSanctuaryDropWatchtower.h"
#include "AcSanctuarySpire.h"
#include "AcSanctuaryEarthen.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcHilltopTorchLayout.h"
#include "AcHilltopTorchesComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "Util/AcMeshCollision.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

void AcCragstoneStructures::MarkStairOverlap(UMeshComponent& Source, const FAcScenePlacement& Flight,
	TConstArrayView<FAcScenePlacement> Neighbours)
{
	if (Flight.ModelId != 0x020003C4 || Flight.Scale <= 0.0f) { return; }
	for (const FAcScenePlacement& Other : Neighbours)
	{
		if (Other.ModelId != Flight.ModelId || !FMath::IsNearlyEqual(Flight.Scale, Other.Scale) ||
			!Flight.AcRot.Equals(Other.AcRot, 0.001)) { continue; }
		const FVector Offset = Flight.AcRot.UnrotateVector(Flight.AcPos - Other.AcPos) / Flight.Scale;
		// Eleven shared steps leave the two-rise end. A single shared step
		// leaves twelve rises, with up to 25 mm of overlap at the side returns.
		if (Offset.Equals(FVector(0, -1.003, 0.763), 0.012))
		{
			Source.ComponentTags.AddUnique(TEXT("FittedStairEnd"));
			return;
		}
		if (Offset.Equals(FVector(0, -6.0, 4.8), 0.03))
		{
			Source.ComponentTags.AddUnique(TEXT("FittedStairRun"));
			return;
		}
	}
}

namespace
{
struct FCragstonePart
{
	uint32 Identity = 0;
	const TCHAR* Path = nullptr;
};
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFittedStoneFlightTest, "Mattekar.Streaming.FittedStoneFlights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFittedStoneFlightTest::RunTest(const FString&)
{
	FAcScenePlacement Base;
	Base.ModelId = 0x020003C4;
	Base.AcPos = FVector(19, 31, 6);
	Base.AcRot = FQuat(FVector::UpVector, UE_HALF_PI);
	FAcScenePlacement Upper = Base;
	Upper.AcPos += Base.AcRot.RotateVector(FVector(0, -5.975, 4.7747));
	const FAcScenePlacement Pair[] = {Upper, Base};
	UStaticMeshComponent* Lower = NewObject<UStaticMeshComponent>();
	AcCragstoneStructures::MarkStairOverlap(*Lower, Base, Pair);
	TestTrue(TEXT("The lower flight stays full"), Lower->ComponentTags.IsEmpty());
	UStaticMeshComponent* Run = NewObject<UStaticMeshComponent>();
	AcCragstoneStructures::MarkStairOverlap(*Run, Upper, Pair);
	TestTrue(TEXT("One shared step on a rotated run"), Run->ComponentHasTag(TEXT("FittedStairRun")));
	Upper.AcPos = Base.AcPos + Base.AcRot.RotateVector(FVector(0, -1.003, 0.763));
	UStaticMeshComponent* End = NewObject<UStaticMeshComponent>();
	AcCragstoneStructures::MarkStairOverlap(*End, Upper, MakeArrayView(&Base, 1));
	TestTrue(TEXT("Eleven shared steps"), End->ComponentHasTag(TEXT("FittedStairEnd")));
	Upper.AcRot = FQuat::Identity;
	UStaticMeshComponent* Crossing = NewObject<UStaticMeshComponent>();
	AcCragstoneStructures::MarkStairOverlap(*Crossing, Upper, MakeArrayView(&Base, 1));
	TestTrue(TEXT("A crossing stair stays full"), Crossing->ComponentTags.IsEmpty());
	return true;
}
#endif

static constexpr const TCHAR* CragstoneRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/");

static constexpr FCragstonePart TrialShelterParts[] = {
	{0x02000248, TEXT("SM_holt_pedestal")},
	{0x02000410, TEXT("SM_holt_pillar")},
	{0x02000414, TEXT("SM_holt_short")},
	{0x02000416, TEXT("SM_holt_tall")},
	{0x0200039B, TEXT("SM_sentinel_trial")},
	{0x0200039D, TEXT("SM_sentinel_trial")},
	{0x02000E64, TEXT("SM_sentinel_trial")},
	{0x02000411, TEXT("SM_pillar_0411")},
	{0x02000412, TEXT("SM_pillar_0412")},
	{0x02000413, TEXT("SM_pillar_0413")},
	{0x02000415, TEXT("SM_pillar_0415")},
	{0x0200041A, TEXT("SM_ruin_041A")},
	{0x0200041C, TEXT("SM_ruin_041C")},
	{0x02000421, TEXT("SM_ruin_0421")},
	{0x02000395, TEXT("SM_crown_0395")},
	{0x0200024B, TEXT("SM_pier_024B")},
	{0x0200024C, TEXT("SM_pier_024C")},
	{0x01000B53, TEXT("SM_capital_0B53")},
};

static bool HasAlternateBreak(uint32 Identity)
{
	return Identity == 0x02000415 || Identity == 0x0200041A || Identity == 0x0200041C;
}

static void ApplyShelterTrial(const UMeshComponent& Source, uint32 Identity, TArray<UStaticMesh*>& Meshes, FTransform& Fit)
{
	if (Identity == 0x03DF0003 && Meshes.Num() == 1)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
			TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Hilltop/SM_hill_upper"));
		if (Mesh && Mesh->GetMaterial(0))
		{
			Meshes[0] = Mesh;
		}
		return;
	}
	for (const FCragstonePart& Part : TrialShelterParts)
	{
		if (Identity != Part.Identity || Meshes.Num() != 1)
		{
			continue;
		}
		FString Path = FString(AcAncientSanctuary::TrialRoot) + Part.Path;
		if (HasAlternateBreak(Identity) && Source.GetWorld())
		{
			// Use absolute centimetres so streaming and rebasing keep the same break.
			// Sample at 70 cells per metre to separate neighbours on the ruin rows.
			const FVector Location = Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation);
			const int32 East = FMath::RoundToInt(Location.X * 0.7);
			const int32 South = FMath::RoundToInt(Location.Y * 0.7);
			if ((East ^ South) & 1)
			{
				Path += TEXT("_alt");
			}
		}
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path);
		if (!Mesh || !Mesh->GetMaterial(0))
		{
			return;
		}
		Meshes[0] = Mesh;
		if (Identity == 0x02000248 && Source.GetWorld())
		{
			// Stable across re-streams and world-origin changes. Turn the square
			// presentation only. The original setup owns collision and selection.
			const FVector Location = (Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation)) / 100.0;
			const int32 East = FMath::RoundToInt(Location.X);
			const int32 South = FMath::RoundToInt(Location.Y);
			const int32 Quarter = (3 * East + South + 2 * (FMath::FloorToInt(East / 13.0) ^ FMath::FloorToInt(South / 17.0))) & 3;
			Fit.SetRotation(FRotator(0, 90 * Quarter, 0).Quaternion());
		}
		return;
	}
}

namespace
{
enum class ESanctuaryPiece : uint8
{
	Wall,
	Corner,
	Shadow,
	Tower,
	Panel,
	Stone
};

struct FSanctuaryPiece
{
	uint32 Identity = 0;
	const TCHAR* Name = nullptr;
	ESanctuaryPiece Role = ESanctuaryPiece::Stone;
};
}

static constexpr const TCHAR* CragstoneTrialRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/");
static constexpr const TCHAR* HiddenSanctuarySurface = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Sanctuary/M_NativeHidden");
static constexpr FCragstonePart FloatingPartitions[] = {
	{0x04230000, TEXT("Site/SM_Partition_04230000")},
	{0x04230003, TEXT("Site/SM_Partition_04230003")},
	{0x04230005, TEXT("Site/SM_Partition_04230005")},
	{0x04230006, TEXT("Site/SM_Partition_04230006")},
};

static const TCHAR* FloatingPartitionPath(uint32 Identity)
{
	if ((Identity >> 16) == 0x0423 && AcAncientSanctuary::IsTrialEnabled())
	{
		for (const FCragstonePart& Part : FloatingPartitions)
		{
			if (Part.Identity == Identity) { return Part.Path; }
		}
	}
	return nullptr;
}

bool AcCragstoneStructures::UsesFloatingPartition(uint32 Identity)
{
	return !!FloatingPartitionPath(Identity);
}
static constexpr const TCHAR* TrialTimberStairMesh[3] = {
	TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Stairs/SM_stair_020004C8"),
	TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Tower/SM_stair_020002F7"),
	TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Stairs/SM_stair_020004CA"),
};
static constexpr const TCHAR* TrialFortIron = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/M_FortIron");
static constexpr const TCHAR* TrialPlatformStone = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Stairs/M_PlatformStone");
static constexpr const TCHAR* TrialPlatformMesh = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/Stairs/SM_Platform_0F67");
static constexpr uint32 BurntFloatingTower = 0x01002A3B;
static constexpr uint32 BurntLeaningTower = 0x01002866;

static bool IsBurntTower(uint32 Identity)
{
	return Identity == BurntFloatingTower || Identity == BurntLeaningTower;
}

static constexpr FSanctuaryPiece SanctuaryPieces[] = {
	{BurntFloatingTower, TEXT("BurntFloating"), ESanctuaryPiece::Wall},
	{BurntLeaningTower, TEXT("BurntLeaning"), ESanctuaryPiece::Wall},
	{0x01001777, TEXT("Leaning"), ESanctuaryPiece::Wall},
	{0x010011F3, TEXT("Lighthouse"), ESanctuaryPiece::Stone},
	{0x010011F3, TEXT("LighthousePaving"), ESanctuaryPiece::Stone},
	{0x0100177B, TEXT("straight_stone"), ESanctuaryPiece::Wall},
	{0x0100177B, TEXT("straight_red"), ESanctuaryPiece::Stone},
	{0x0100177C, TEXT("straight_mirrored_stone"), ESanctuaryPiece::Wall},
	{0x0100177C, TEXT("straight_mirrored_red"), ESanctuaryPiece::Stone},
	{0x0100177E, TEXT("corner_stone"), ESanctuaryPiece::Corner},
	{0x0100177E, TEXT("corner_seal"), ESanctuaryPiece::Stone},
	{0x0100177E, TEXT("Shade_corner_stone"), ESanctuaryPiece::Shadow},
	{0x0100177E, TEXT("corner_red"), ESanctuaryPiece::Stone},
	{0x0100177F, TEXT("corner_mirrored_stone"), ESanctuaryPiece::Corner},
	{0x0100177F, TEXT("corner_mirrored_seal"), ESanctuaryPiece::Stone},
	{0x0100177F, TEXT("Shade_corner_mirrored_stone"), ESanctuaryPiece::Shadow},
	{0x0100177F, TEXT("corner_mirrored_red"), ESanctuaryPiece::Stone},
	{0x01001780, TEXT("gateway_stone"), ESanctuaryPiece::Wall},
	{0x01001780, TEXT("gateway_seal"), ESanctuaryPiece::Stone},
	{0x010017B9, TEXT("broken_stone"), ESanctuaryPiece::Wall},
	{0x010017B9, TEXT("broken_red"), ESanctuaryPiece::Stone},
	{0x010017BA, TEXT("undercut_stone"), ESanctuaryPiece::Wall},
	{0x010017BA, TEXT("undercut_red"), ESanctuaryPiece::Stone},
	{0x01001776, TEXT("tower_exterior"), ESanctuaryPiece::Tower},
	{0x01001776, TEXT("tower_spires")},
	{0x01001776, TEXT("tower_terrace")},
	{0x01001776, TEXT("tower_interior_detail"), ESanctuaryPiece::Tower},
	{0x01001776, TEXT("floating_foundation"), ESanctuaryPiece::Wall},
	{0x01001776, TEXT("interior_core"), ESanctuaryPiece::Wall},
	{0x01001776, TEXT("K_tower_exterior"), ESanctuaryPiece::Panel},
	{0x01001776, TEXT("K_tower_interior_detail"), ESanctuaryPiece::Panel},
	{0x01001776, TEXT("K_floating_foundation"), ESanctuaryPiece::Panel},
	{0x01001776, TEXT("K_interior_core"), ESanctuaryPiece::Panel},
};

static FString SanctuaryMeshPath(const FSanctuaryPiece& Piece)
{
	return FString(CragstoneTrialRoot) + TEXT("Site/SM_") + Piece.Name;
}

static bool PrepareSanctuaryPieces(uint32 Identity, TArray<UStaticMesh*>& Meshes, TArray<ESanctuaryPiece>& Roles)
{
	TArray<UStaticMesh*> Trial;
	for (const FSanctuaryPiece& Piece : SanctuaryPieces)
	{
		if (Piece.Identity != Identity)
		{
			continue;
		}
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(SanctuaryMeshPath(Piece));
		if (!Mesh || !Mesh->GetMaterial(0))
		{
			Roles.Reset();
			return false;
		}
		Trial.Add(Mesh);
		Roles.Add(Piece.Role);
	}
	if (Trial.IsEmpty())
	{
		return false;
	}
	// The fort's red infill stays in the old kit only if the trial did not supply one.
	const bool bHasTrialRed = Trial.ContainsByPredicate([](const UStaticMesh* M) { return M && M->GetName().EndsWith(TEXT("_red")); });
	if (!bHasTrialRed)
	{
		for (UStaticMesh* Mesh : Meshes)
		{
			if (Mesh->GetName().EndsWith(TEXT("_red")))
			{
				Trial.Add(Mesh);
				Roles.Add(ESanctuaryPiece::Stone);
			}
		}
	}
	Meshes = MoveTemp(Trial);
	return true;
}

static void ConfigureSanctuaryPiece(UStaticMeshComponent& Mesh, ESanctuaryPiece Role)
{
	if (Role == ESanctuaryPiece::Wall || Role == ESanctuaryPiece::Corner || Role == ESanctuaryPiece::Tower)
	{
		// Screen space contacts hatch the long slopes in grazing light.
		Mesh.SetCastContactShadow(false);
	}
	if (Role == ESanctuaryPiece::Tower || Role == ESanctuaryPiece::Panel || Role == ESanctuaryPiece::Shadow)
	{
		Mesh.SetAffectDistanceFieldLighting(false);
	}
	if (Role == ESanctuaryPiece::Panel || Role == ESanctuaryPiece::Shadow)
	{
		AcUtil::OptOutOfCameraCollision(Mesh);
	}
	if (Role == ESanctuaryPiece::Corner)
	{
		Mesh.SetCastShadow(false);
	}
	if (Role == ESanctuaryPiece::Shadow)
	{
		// The inset silhouette follows the same visibility as the stone,
		// including Original View. It must never draw into colour or depth.
		Mesh.SetRenderInMainPass(false);
		Mesh.SetRenderInDepthPass(false);
		Mesh.SetVisibleInRayTracing(false);
		Mesh.SetCastContactShadow(false);
		Mesh.SetCastShadow(true);
	}
}

static const FCragstonePart CragstoneParts[] = {
#include "AcCragstoneStructureParts.inl"
};

// Shared authored geometry; source-specific fits affect only the added visuals.
static uint32 CragstonePartIdentity(uint32 Identity)
{
	if (Identity == 0x0100107D || Identity == 0x010010FE) { return 0x010011C0; }
	if (Identity == 0x03E20015) { return 0x03F40003; }
	if (Identity == 0x01001115) { return 0x0100110A; }
	if (Identity == 0x03E50005) { return 0x03E40010; }
	if (Identity == 0x03E50003) { return 0x03E4000E; }
	if (Identity == 0x03E50007) { return 0x03E4000F; }
	return Identity;
}

AcCragstoneStructures::EFamily AcCragstoneStructures::FamilyFor(uint32 Identity)
{
	Identity = CragstonePartIdentity(Identity);
	if (AcSanctuaryCourtyardPaving::IsSupported(Identity)) { return EFamily::CourtyardPaving; }
	if (AcSanctuaryInlandFortress::IsSupported(Identity)) { return EFamily::InlandFortress; }
	if (AcSanctuaryAscendingTowers::IsSupported(Identity)) { return EFamily::AscendingTowers; }
	if (AcSanctuaryTornTower::IsSupported(Identity)) { return EFamily::TornTower; }
	if (AcSanctuarySummitTower::IsSupported(Identity)) { return EFamily::SummitTower; }
	if (AcSanctuaryCrownedShrine::IsSupported(Identity)) { return EFamily::CrownedShrine; }
	if (AcSanctuarySteppedFortress::IsSupported(Identity)) { return EFamily::SteppedFortress; }
	if (AcSanctuaryDropWatchtower::IsSupported(Identity)) { return EFamily::DropWatchtower; }
	if (AcSanctuaryEarthen::IsRoom(Identity)) { return EFamily::Earthen; }
	if (Identity == FloatingTowerExterior) { return EFamily::FloatingTower; }
	if (IsBurntTower(Identity) && AcAncientSanctuary::IsTrialEnabled())
	{
		return Identity == BurntFloatingTower ? EFamily::FloatingTower : EFamily::LeaningTower;
	}
	if (Identity == 0x01001777 || (Identity >= 0x04240000 && Identity <= 0x04240006)) { return EFamily::LeaningTower; }
	if (Identity == 0x0100177B || Identity == 0x0100177C || Identity == 0x0100177E ||
		Identity == 0x0100177F || Identity == 0x01001780 || Identity == 0x01000F67 ||
		Identity == 0x010017B9 || Identity == 0x010017BA) { return EFamily::Fort; }
	if (Identity == 0x01000F49 || (Identity >= 0x03D30000 && Identity <= 0x03D30003)) { return EFamily::Spire; }
	if (Identity == 0x0100110A || Identity == 0x03E4000E || Identity == 0x03E4000F || Identity == 0x03E40010 ||
		Identity == 0x03E50010) { return EFamily::LowShrine; }
	if (Identity == 0x02000397 || Identity == 0x02000398 || Identity == 0x0200039C) { return EFamily::Guardian; }
	if (Identity == 0x010011F3) { return EFamily::Lighthouse; }
	if (Identity == 0x01002A06) { return EFamily::FloatingLighthouse; }
	if (Identity == 0x010029FF) { return EFamily::FloatingDisc; }
	if (Identity == 0x01002A03) { return EFamily::FloatingPost; }
	if (Identity == 0x010029F7 || Identity == 0x010029F8) { return EFamily::FloatingBridge; }
	if (Identity == 0x01001106 || Identity == 0x020003EC || Identity == 0x020003B4 || Identity == 0x020003B5 ||
		Identity == 0x03E30000 || Identity == 0x03E30001) { return EFamily::Watchtower; }
	if (Identity == 0x01003369 || Identity == 0x0100336D || Identity == 0x020009A1 || Identity == 0x01004127 ||
		(Identity >= 0x059D0000 && Identity <= 0x059D0019)) { return EFamily::Coastal; }
	if (Identity == 0x01002294 || (Identity >= 0x04D20000 && Identity <= 0x04D20001)) { return EFamily::Tent; }
	if (Identity == 0x010010D2 || Identity == 0x020003E5 || Identity == 0x010010CE || Identity == 0x020003E6 ||
		(Identity >= 0x03E10000 && Identity <= 0x03E10002)) { return EFamily::Windmill; }
	if (Identity == 0x010011C0 || Identity == 0x0100107D || Identity == 0x010010FE ||
		Identity == 0x03E2000B ||
		Identity == 0x03E20013 || Identity == 0x03E20014 || Identity == 0x03E20015 || Identity == 0x03E20016 ||
		Identity == 0x020003C4 || Identity == 0x010011C4 ||
		(Identity >= 0x03F40000 && Identity <= 0x03F40004)) { return EFamily::Hilltop; }
	if (Identity == 0x02000248 || Identity == 0x0200024B || Identity == 0x0200024C || Identity == 0x01000B53 ||
		Identity == 0x02000410 || Identity == 0x02000411 || Identity == 0x02000412 || Identity == 0x02000413 ||
		Identity == 0x02000414 || Identity == 0x02000415 || Identity == 0x02000416 || Identity == 0x0200041A ||
		Identity == 0x02000421 || Identity == 0x0200041C || Identity == 0x02000395 || Identity == 0x0200039B ||
		Identity == 0x03DF0000 || Identity == 0x03DF0001 || Identity == 0x03DF0003 || Identity == 0x03DF0004 ||
		(AcAncientSanctuary::IsTrialEnabled() &&
			(Identity == 0x0200039D || Identity == 0x02000E64 || Identity == AcBurning::SmallBrazier)))
	{
		return EFamily::Shelter;
	}
	if (Identity == 0x010014C3 || (Identity >= 0x04050000 && Identity <= 0x04050006) ||
		Identity == 0x020004C8 || Identity == 0x020004C9 || Identity == 0x020004CA)
	{
		return EFamily::Tower;
	}
	return EFamily::None;
}

bool AcCragstoneStructures::IsExterior(uint32 Identity)
{
	if (IsBurntTower(Identity)) { return AcAncientSanctuary::IsTrialEnabled(); }
	if (AcSanctuaryCourtyardPaving::IsSupported(Identity)) { return true; }
	if (FamilyFor(Identity) == EFamily::InlandFortress) { return (Identity >> 24) != 0x06; }
	if (AcSanctuaryAscendingTowers::IsSupported(Identity)) { return Identity != 0x05570000; }
	if (AcSanctuaryTornTower::IsSupported(Identity)) { return true; }
	if (Identity == 0x01003700) { return true; }
	if (Identity == 0x01003131) { return true; }
	if (Identity == 0x01003482) { return true; }
	if (FamilyFor(Identity) == EFamily::SteppedFortress) { return (Identity >> 24) == 0x01; }
	if (FamilyFor(Identity) == EFamily::Fort || Identity == 0x01001776 || Identity == 0x01001777) { return true; }
	return Identity == 0x01000F49 || Identity == 0x0100110A || Identity == 0x01001115 || Identity == 0x01002A03 || Identity == 0x010029F7 || Identity == 0x010029F8 || Identity == 0x010029FF || Identity == 0x02000397 || Identity == 0x02000398 || Identity == 0x0200039C || Identity == 0x010011F3 || Identity == 0x01002A06 || Identity == 0x01002294 || Identity == 0x010010D2 || Identity == 0x010011C0 ||
		Identity == 0x0100107D || Identity == 0x010010FE || Identity == 0x010014C3 || Identity == 0x01003369 || Identity == 0x0100336D || Identity == 0x01001106;
}

bool AcCragstoneStructures::HasWeather(uint32 Identity)
{
	return IsExterior(Identity) || Identity == 0x020003C4 || Identity == 0x020003E5 || Identity == 0x010010CE ||
		Identity == 0x020003B4 || Identity == 0x020003B5 || Identity == 0x01000B53 ||
		(FamilyFor(Identity) == EFamily::Shelter && (Identity >> 24) == 0x02);
}

/** The hilltop hall whose end wall carries a mural (#9189): its copy of the hall leaves the relief off that wall. */
static constexpr uint32 MuralHallCell = 0x482E013B;
static const TCHAR* const MuralHallPath = TEXT("Hilltop/SM_hall_mural");

// Match the source key before aliases such as the fortress entrance and
// its stairwell are mapped to the stock Hilltop geometry.
static constexpr FCragstonePart TrialHillParts[] = {
	{0x010011C0, TEXT("Site/Hilltop/SM_hill_cutbase")},
	{0x010010FE, TEXT("Site/Hilltop/SM_hill_1d13_cutbase")},
	{0x0100107D, TEXT("Site/Hilltop/SM_hill_5318_cutbase")},
	{0x03F40003, TEXT("Site/Hilltop/SM_hill_upper")},
	{0x03E20015, TEXT("Site/Hilltop/SM_hill_upper")},
	{0x03F40000, TEXT("Site/Hilltop/SM_hill_inner")},
};
static constexpr const TCHAR* TrialHillBlades = TEXT("Site/Hilltop/SM_HillBlades");
static constexpr const TCHAR* TrialMuralPath = TEXT("Site/Hilltop/SM_hill_fresco");

static const TCHAR* Resolve482EEntranceTag(const USceneComponent& Source)
{
	const UWorld* World = Source.GetWorld();
	const FVector AbsCm = Source.GetComponentLocation() + (World ? FVector(World->OriginLocation) : FVector::ZeroVector);
	const double AcX = AbsCm.X * 0.01 - double(0x48) * 192.0;
	const double AcY = -AbsCm.Y * 0.01 - double(0x2E) * 192.0;
	if (AcX > 48.0) { return TEXT("east"); }
	if (AcY < 48.0) { return TEXT("lower"); }
	if (AcY < 72.0) { return TEXT("middle"); }
	return TEXT("upper_west");
}

static void ApplyHillTrial(const USceneComponent& Source, uint32 SourceIdentity, uint32 FullCellId, TArray<UStaticMesh*>& Meshes)
{
	if (Meshes.Num() != 1) { return; }
	const uint32 Landblock = FullCellId >> 16;
	for (const FCragstonePart& Part : TrialHillParts)
	{
		if (Part.Identity != SourceIdentity) { continue; }
		FString BasePath;
		FString DetailPath;
		if (SourceIdentity == 0x010011C0 && Landblock == 0x482E)
		{
			const TCHAR* Tag = Resolve482EEntranceTag(Source);
			BasePath = FString::Printf(TEXT("Site/Hilltop/SM_hill_%s_cutbase"), Tag);
			DetailPath = FString::Printf(TEXT("Site/Hilltop/SM_hill_%s_spalled"), Tag);
		}
		else
		{
			BasePath = SourceIdentity == 0x03F40000 && FullCellId == MuralHallCell ? TrialMuralPath : Part.Path;
			if (SourceIdentity == 0x03F40000) { DetailPath = TEXT("Site/Hilltop/SM_hill_hounds"); }
			else if (SourceIdentity == 0x010011C0) { DetailPath = TEXT("Site/Hilltop/SM_hill_spalled"); }
			else if (SourceIdentity == 0x010010FE) { DetailPath = TEXT("Site/Hilltop/SM_hill_1d13_spalled"); }
			else if (SourceIdentity == 0x0100107D) { DetailPath = TEXT("Site/Hilltop/SM_hill_5318_spalled"); }
		}
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(CragstoneTrialRoot) + BasePath);
		if (Mesh && Mesh->GetMaterial(0))
		{
			// Keep the stock assembly if the companion mesh is missing.
			if (!DetailPath.IsEmpty())
			{
				UStaticMesh* Detail = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(CragstoneTrialRoot) + DetailPath);
				if (!Detail || !Detail->GetMaterial(0))
				{
					return;
				}
				UStaticMesh* Blades = nullptr;
				if (BasePath.EndsWith(TEXT("_cutbase")))
				{
					Blades = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(CragstoneTrialRoot) + TrialHillBlades);
					if (!Blades || Blades->GetNumLODs() != 4 || !Blades->GetMaterial(0))
					{
						return;
					}
				}
				Meshes.Add(Detail);
				if (Blades)
				{
					Meshes.Add(Blades);
				}
			}
			Meshes[0] = Mesh;
		}
		return;
	}
}

/** The projected stone for native geometry. */
static const TCHAR* const NativeStone = TEXT("Hilltop/M_2");
/** The dark mossy rock of the stair shafts below the shelter and the FE variant. */
static const TCHAR* const ShaftRock = TEXT("Shelter/M_Shaft");

/** The slots of a stair shaft that are rock in the original. Its steps are masonry. */
static bool IsShaftRock(uint32 Identity, FName Slot)
{
	return (Identity == 0x03DF0001 || Identity == 0x03E20013 || Identity == 0x03E20014) &&
		(Slot == FName(TEXT("surface_0x08000790")) || Slot == FName(TEXT("surface_0x0800078E")));
}

TArray<FSoftObjectPath> AcCragstoneStructures::AssetPaths(EFamily Family)
{
	if (Family == EFamily::CourtyardPaving) { return AcSanctuaryCourtyardPaving::AssetPaths(); }
	if (Family == EFamily::InlandFortress) { return AcSanctuaryInlandFortress::AssetPaths(); }
	if (Family == EFamily::AscendingTowers) { return AcSanctuaryAscendingTowers::AssetPaths(); }
	if (Family == EFamily::TornTower) { return AcSanctuaryTornTower::AssetPaths(); }
	if (Family == EFamily::SummitTower) { return AcSanctuarySummitTower::AssetPaths(); }
	if (Family == EFamily::CrownedShrine) { return AcSanctuaryCrownedShrine::AssetPaths(); }
	if (Family == EFamily::SteppedFortress) { return AcSanctuarySteppedFortress::AssetPaths(); }
	if (Family == EFamily::DropWatchtower) { return AcSanctuaryDropWatchtower::AssetPaths(); }
	if (Family == EFamily::Spire) { return AcSanctuarySpire::AssetPaths(); }
	if (Family == EFamily::Earthen) { return AcSanctuaryEarthen::AssetPaths(); }
	if (Family == EFamily::Coastal) { return AcCoastalFortress::AssetPaths(); }
	if (Family == EFamily::Watchtower) { return AcSanctuaryWatchtower::AssetPaths(); }
	TArray<FSoftObjectPath> Result;
	if (AcAncientSanctuary::IsTrialEnabled())
	{
		if (Family == EFamily::FloatingTower)
		{
			for (const FCragstonePart& Part : FloatingPartitions)
			{
				Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + Part.Path));
			}
			Result.Add(AcTownDecorationAssets::ObjectPath(HiddenSanctuarySurface));
		}
		if (Family == EFamily::Shelter)
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(AcAncientSanctuary::TrialRoot) + TEXT("SM_SmallBrazier")));
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + TEXT("Site/Hilltop/M_HillShaft")));
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + TEXT("Site/Hilltop/SM_hill_upper")));
			for (const FCragstonePart& Part : TrialShelterParts)
			{
				const FString Path = FString(AcAncientSanctuary::TrialRoot) + Part.Path;
				Result.Add(AcTownDecorationAssets::ObjectPath(Path));
				if (HasAlternateBreak(Part.Identity))
				{
					Result.Add(AcTownDecorationAssets::ObjectPath(Path + TEXT("_alt")));
				}
			}
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(AcAncientSanctuary::TrialRoot) + TEXT("SM_sentinel_flame_bowl")));
		}
		if (Family == EFamily::Guardian)
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(AcAncientSanctuary::TrialRoot) + TEXT("M_Guardian")));
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(AcAncientSanctuary::TrialRoot) + TEXT("SM_sentinel_trial")));
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(AcAncientSanctuary::TrialRoot) + TEXT("SM_sentinel_flame_bowl")));
		}
		for (const FSanctuaryPiece& Piece : SanctuaryPieces)
		{
			if (FamilyFor(Piece.Identity) == Family)
			{
				Result.Add(AcTownDecorationAssets::ObjectPath(SanctuaryMeshPath(Piece)));
			}
		}
		if (Family == EFamily::Hilltop)
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + TEXT("M_Riser")));
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + TEXT("Site/Hilltop/M_HillShaft")));
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + TEXT("Site/Hilltop/M_HillSteps")));
			for (const FCragstonePart& Part : TrialHillParts)
			{
				Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + Part.Path));
			}
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + TrialHillBlades));
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + TrialMuralPath));
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + TEXT("Site/Hilltop/SM_hill_hounds")));
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + TEXT("Site/Hilltop/SM_hill_spalled")));
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + TEXT("Site/Hilltop/SM_hill_1d13_spalled")));
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneTrialRoot) + TEXT("Site/Hilltop/SM_hill_5318_spalled")));
			for (const TCHAR* Tag : {TEXT("east"), TEXT("lower"), TEXT("middle"), TEXT("upper_west")})
			{
				Result.Add(AcTownDecorationAssets::ObjectPath(FString::Printf(TEXT("%sSite/Hilltop/SM_hill_%s_cutbase"), CragstoneTrialRoot, Tag)));
				Result.Add(AcTownDecorationAssets::ObjectPath(FString::Printf(TEXT("%sSite/Hilltop/SM_hill_%s_spalled"), CragstoneTrialRoot, Tag)));
			}
		}
		if (Family == EFamily::Tower)
		{
			for (const TCHAR* StairMesh : TrialTimberStairMesh)
			{
				Result.Add(AcTownDecorationAssets::ObjectPath(StairMesh));
			}
		}
		if (Family == EFamily::Fort)
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(TrialFortIron));
			Result.Add(AcTownDecorationAssets::ObjectPath(TrialPlatformStone));
			Result.Add(AcTownDecorationAssets::ObjectPath(TrialPlatformMesh));
		}
	}
	for (const FCragstonePart& Part : CragstoneParts)
	{
		if (FamilyFor(Part.Identity) == Family)
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneRoot) + Part.Path));
		}
	}
	if (Family == EFamily::Windmill)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneRoot) + TEXT("Windmill/M_Millstone")));
	}
	if (Family == EFamily::Hilltop)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneRoot) + MuralHallPath));
		for (const TCHAR* Part : {TEXT("SM_Full"), TEXT("SM_Run"), TEXT("SM_End"), TEXT("M_Quarry")})
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneRoot) + TEXT("FittedStairs/") + Part));
		}
	}
	if (Family == EFamily::Hilltop || Family == EFamily::Shelter)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneRoot) + ShaftRock));
	}
	if (Family == EFamily::LowShrine)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneRoot) + TEXT("Hilltop/M_2")));
		Result.Add(AcTownDecorationAssets::ObjectPath(HiddenSanctuarySurface));
	}
	if (Family == EFamily::Hilltop || Family == EFamily::Shelter || Family == EFamily::Tower || Family == EFamily::LeaningTower)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(CragstoneRoot) + NativeStone));
	}
	if (Family == EFamily::Windmill || Family == EFamily::Hilltop)
	{
		Result.Append(AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::WallTorch));
	}
	return Result;
}

/** The source's authored parts, each prepared with every finish; false (Attach keeps the source native)
 *  when one is missing. */
static bool ResolveParts(uint32 Identity, uint32 FullCellId, TArray<UStaticMesh*>& OutMeshes)
{
	if (AcAncientSanctuary::IsTrialEnabled() &&
		(Identity == 0x0200039D || Identity == 0x02000E64 || Identity == AcBurning::SmallBrazier))
	{
		// Only the stand changes. The setup retains its fire program and light.
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
			FString(AcAncientSanctuary::TrialRoot) +
			(Identity == AcBurning::SmallBrazier ? TEXT("SM_SmallBrazier") : TEXT("SM_sentinel_trial")));
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() ||
			Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Finish) { return !Finish.MaterialInterface; }))
		{
			return false;
		}
		OutMeshes.Add(Mesh);
		return true;
	}
	for (const FCragstonePart& Part : CragstoneParts)
	{
		if (Part.Identity != Identity) { continue; }
		const TCHAR* const Path = Identity == 0x03F40000 && FullCellId == MuralHallCell ? MuralHallPath : Part.Path;
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(CragstoneRoot) + Path);
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() ||
			Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Finish) { return !Finish.MaterialInterface; }))
		{
			return false;
		}
		OutMeshes.Add(Mesh);
	}
	return true;
}

/** Whether a room's furniture stands where a wall ornament would. Everything from the floor to the
 *  ornament's top and back to the wall counts; a candle stand at either edge leaves it room. */
static bool IsPlaceTaken(const FBox& Ornament, TConstArrayView<FVector> Furniture)
{
	constexpr double EdgeClearance = 20.0;
	constexpr double WallGap = 15.0; // The chamber's rear wall is toward -Y.
	const FBox Place(FVector(Ornament.Min.X + EdgeClearance, Ornament.Min.Y - WallGap, -10.0),
		FVector(Ornament.Max.X - EdgeClearance, Ornament.Max.Y, Ornament.Max.Z));
	return Furniture.ContainsByPredicate([&Place](const FVector& Origin) { return Place.IsInsideOrOn(Origin); });
}

TArray<UStaticMeshComponent*> AcCragstoneStructures::Attach(UMeshComponent& Source, uint32 Identity,
	const TArray<uint32>* CellSurfaces, uint32 FullCellId, TConstArrayView<FVector> Furniture)
{
	if (FamilyFor(Identity) == EFamily::CourtyardPaving) { return AcSanctuaryCourtyardPaving::Attach(Source, Identity); }
	if (FamilyFor(Identity) == EFamily::InlandFortress) { return AcSanctuaryInlandFortress::Attach(Source, Identity, CellSurfaces); }
	if (FamilyFor(Identity) == EFamily::AscendingTowers) { return AcSanctuaryAscendingTowers::Attach(Source, Identity, CellSurfaces); }
	if (FamilyFor(Identity) == EFamily::TornTower) { return AcSanctuaryTornTower::Attach(Source, Identity); }
	if (FamilyFor(Identity) == EFamily::SummitTower) { return AcSanctuarySummitTower::Attach(Source, Identity, CellSurfaces); }
	if (FamilyFor(Identity) == EFamily::CrownedShrine) { return AcSanctuaryCrownedShrine::Attach(Source, Identity, CellSurfaces); }
	if (FamilyFor(Identity) == EFamily::SteppedFortress) { return AcSanctuarySteppedFortress::Attach(Source, Identity, CellSurfaces); }
	if (FamilyFor(Identity) == EFamily::DropWatchtower) { return AcSanctuaryDropWatchtower::Attach(Source, Identity, CellSurfaces); }
	if (FamilyFor(Identity) == EFamily::Spire) { return AcSanctuarySpire::Attach(Source, Identity, CellSurfaces); }
	if (FamilyFor(Identity) == EFamily::Earthen) { return AcSanctuaryEarthen::Attach(Source, Identity, CellSurfaces); }
	if (const TCHAR* Partition = FloatingPartitionPath(Identity))
	{
		// Room 01 owns the lining and rooms 02/04 own the reveals. Keep the
		// room outside FamilyFor so StyledSlots can still lay the shared floor.
		if (!CellSurfaces || !CellSurfaces->IsValidIndex(1) || (*CellSurfaces)[1] != 0x08000233 ||
			!Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound"))) { return {}; }
		const int32 Wall = Source.GetMaterialIndex(TEXT("surface_0x08000233"));
		if (Wall == INDEX_NONE) { return {}; }
		UStaticMesh* Panel = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(CragstoneTrialRoot) + Partition);
		UMaterialInterface* Mask = AcTownDecorationAssets::Resolve<UMaterialInterface>(HiddenSanctuarySurface);
		if (!Panel || !Panel->GetMaterial(0) || !Mask) { return {}; }
		if (UStaticMeshComponent* Facing = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Panel,
			EAcPresentationLighting::RetainSource))
		{
			Facing->SetLightingChannels(Source.LightingChannels.bChannel0,
				Source.LightingChannels.bChannel1, Source.LightingChannels.bChannel2);
			Facing->ComponentTags.Add(TEXT("CragstoneAuthored"));
			UAcHoltburgPresentationComponent::AddSurface(Source, Wall, Mask);
			Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
			return {Facing};
		}
		return {};
	}
	const uint32 PartIdentity = CragstonePartIdentity(Identity);
	const bool bFortStairTransition = Identity == 0x03E2000B;
	const int32 FortStairMaterial = bFortStairTransition ? Source.GetMaterialIndex(TEXT("surface_0x08000233")) : INDEX_NONE;
	// Its sloped eight-triangle rim retains native geometry. The exported slot name
	// maps to palette index three, independently of the component's material order.
	if (bFortStairTransition && (!CellSurfaces || !CellSurfaces->IsValidIndex(3) ||
		(*CellSurfaces)[3] != 0x08000233 || FortStairMaterial == INDEX_NONE)) { return {}; }
	const bool bStairTransition = Identity == 0x03E50010;
	const bool bLowShrineInterior = PartIdentity == 0x03E4000E || PartIdentity == 0x03E4000F || PartIdentity == 0x03E40010 || bStairTransition;
	const bool bVariantInterior = (Identity >> 16) == 0x03E5;
	// The thin transition keeps its native slopes; only its actual masonry slot is reskinned.
	if (bStairTransition && (!CellSurfaces || CellSurfaces->IsEmpty() || (*CellSurfaces)[0] != 0x08000233)) { return {}; }
	if (bLowShrineInterior)
	{
		// Shape reuse with a different actual palette keeps its native presentation.
		if (!CellSurfaces || CellSurfaces->IsEmpty() || CellSurfaces->ContainsByPredicate([bVariantInterior](uint32 Surface)
		{
			if (bVariantInterior)
			{
				return Surface != 0x08000233 && Surface != 0x080004DA && Surface != 0x080004D9 &&
					Surface != 0x08000B38 && Surface != 0x08000758 && Surface != 0x08000790 &&
					Surface != 0x08000372 && Surface != 0x0800073E && Surface != 0x080006E3 && Surface != 0x080001F7;
			}
			return Surface != 0x08000233 && Surface != 0x08000756 && Surface != 0x08000230 &&
				Surface != 0x08000372 && Surface != 0x08000757 && Surface != 0x080001F7 &&
				Surface != 0x080006C1 && Surface != 0x0800073E && Surface != 0x08000758;
		})) { return {}; }
	}
	if (FamilyFor(Identity) == EFamily::Coastal) { return AcCoastalFortress::Attach(Source, Identity); }
	if (FamilyFor(Identity) == EFamily::Watchtower) { return AcSanctuaryWatchtower::Attach(Source, Identity); }
	const uint32 SourceIdentity = Identity;
	const bool bCorrectOrigin = Identity == 0x010010FE || Identity == 0x03E20015;
	FTransform LocalFit(bCorrectOrigin ? FVector(0, 10, 0) : FVector::ZeroVector);
	Identity = PartIdentity;
	TArray<UStaticMeshComponent*> Result;
	const EFamily Family = FamilyFor(Identity);
	if (Family == EFamily::None || !Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound"))) { return Result; }
	const bool bSanctuary = AcAncientSanctuary::IsTrialEnabled();
	const bool bTrial = (FullCellId >> 16) == 0x0806 && bSanctuary;
	// Widened under ac.SanctuaryTrial for 0100177B/C/E/F/1780 and 01001776 across all sites;
	// 02000412 stays 0806-only until its own sheet goes to the user with the other monuments.
	const bool bTrialPieces = bSanctuary && (Identity != 0x02000412 || (FullCellId >> 16) == 0x0806);
	if (bSanctuary && SourceIdentity >= 0x020004C8 && SourceIdentity <= 0x020004CA)
	{
		if (UStaticMesh* TimberMesh = AcTownDecorationAssets::Resolve<UStaticMesh>(TrialTimberStairMesh[SourceIdentity - 0x020004C8]))
		{
			// The seven-step Sho tower flight fits the middle run facing west.
			const FTransform StairFit = SourceIdentity == 0x020004C9
				? FTransform(FRotator(0, 180, 0), FVector(0, 0, 120))
				: FTransform::Identity;
			if (UStaticMeshComponent* Flight = UAcHoltburgPresentationComponent::AddMesh(Source, Source, TimberMesh,
				EAcPresentationLighting::RetainSource, NAME_None, StairFit))
			{
				if (AcDungeonAmbientChannels::IsInDungeonCell(Source))
				{
					Flight->SetLightingChannels(Source.LightingChannels.bChannel0,
						Source.LightingChannels.bChannel1, Source.LightingChannels.bChannel2);
				}
				Flight->ComponentTags.Add(TEXT("CragstoneAuthored"));
				UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
				Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
				Result.Add(Flight);
				return Result;
			}
		}
	}
	if (SourceIdentity == 0x020003C4)
	{
		const FString Folder = FString(CragstoneRoot) + TEXT("FittedStairs/");
		const TCHAR* Flight = Source.ComponentHasTag(TEXT("FittedStairEnd")) ? TEXT("SM_End") :
			Source.ComponentHasTag(TEXT("FittedStairRun")) ? TEXT("SM_Run") : TEXT("SM_Full");
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Folder + Flight);
		UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(
			bTrial ? FString(CragstoneTrialRoot) + TEXT("M_Riser") : Folder + TEXT("M_Quarry"));
		if (Mesh && Finish)
		{
			if (UStaticMeshComponent* Step = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh,
				EAcPresentationLighting::RetainSource, NAME_None, FTransform::Identity, Finish))
			{
				// Dungeon stairs keep the native room receiver. Surface buildings
				// and outdoor flights already take the architecture share in AddMesh.
				if (AcDungeonAmbientChannels::IsInDungeonCell(Source))
				{
					Step->SetLightingChannels(Source.LightingChannels.bChannel0,
						Source.LightingChannels.bChannel1, Source.LightingChannels.bChannel2);
				}
				Step->ComponentTags.Add(TEXT("CragstoneAuthored"));
				UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
				Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
				Result.Add(Step);
				return Result;
			}
		}
	}
	if (Family == EFamily::LeaningTower && !IsExterior(Identity))
	{
		// Room shape reuse with another finish keeps its native presentation.
		static const TArray<uint32> ExpectedSurfaces = {0x08000233, 0x08000426, 0x08000671, 0x08000427,
			0x080006B0, 0x080006FD, 0x080006B1, 0x080006B2, 0x080006B3, 0x080006B0};
		if (!CellSurfaces || *CellSurfaces != ExpectedSurfaces) { return Result; }
	}
	TArray<UStaticMesh*> Meshes;
	if (!ResolveParts(Identity, FullCellId, Meshes)) { return Result; }
	if (bSanctuary && Family == EFamily::Hilltop)
	{
		ApplyHillTrial(Source, SourceIdentity, FullCellId, Meshes);
	}
	UMaterialInterface* GuardianFinish = nullptr;
	bool bTrialCapital = false;
	if (bSanctuary && Family == EFamily::Shelter)
	{
		const UStaticMesh* PreviousMesh = Meshes.Num() == 1 ? Meshes[0] : nullptr;
		ApplyShelterTrial(Source, Identity, Meshes, LocalFit);
		bTrialCapital = Identity == 0x01000B53 && Meshes.Num() == 1 && Meshes[0] != PreviousMesh;
		if (Identity == 0x0200039D && Meshes.Num() == 1)
		{
			if (UStaticMesh* BowlMesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
				FString(AcAncientSanctuary::TrialRoot) + TEXT("SM_sentinel_flame_bowl")))
			{
				if (BowlMesh->GetMaterial(0))
				{
					Meshes.Add(BowlMesh);
				}
			}
		}
	}
	if (bSanctuary && Family == EFamily::Guardian)
	{
		if (Identity == 0x0200039C && Meshes.Num() == 1)
		{
			if (UStaticMesh* SentinelMesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
				FString(AcAncientSanctuary::TrialRoot) + TEXT("SM_sentinel_trial")))
			{
				if (SentinelMesh->GetMaterial(0))
				{
					Meshes[0] = SentinelMesh;
					if (UStaticMesh* BowlMesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
						FString(AcAncientSanctuary::TrialRoot) + TEXT("SM_sentinel_flame_bowl")))
					{
						if (BowlMesh->GetMaterial(0))
						{
							Meshes.Add(BowlMesh);
						}
					}
				}
			}
		}
		else
		{
			GuardianFinish = AcTownDecorationAssets::Resolve<UMaterialInterface>(
				FString(AcAncientSanctuary::TrialRoot) + TEXT("M_Guardian"));
		}
	}
	bool bTrialPlatform = false;
	if (bSanctuary && Identity == 0x01000F67)
	{
		if (UStaticMesh* PlatformMesh = AcTownDecorationAssets::Resolve<UStaticMesh>(TrialPlatformMesh))
		{
			if (PlatformMesh->GetMaterial(0))
			{
				Meshes = {PlatformMesh};
				bTrialPlatform = true;
			}
		}
		GuardianFinish = AcTownDecorationAssets::Resolve<UMaterialInterface>(TrialPlatformStone);
	}
	TArray<ESanctuaryPiece> Roles;
	const bool bTrialMeshes = bTrialPieces && PrepareSanctuaryPieces(Identity, Meshes, Roles);
	// Scorched shells have no stock authored kit. If the trial mesh is
	// unavailable, leave the native tower and its fire attachments alone.
	if (IsBurntTower(Identity) && !bTrialMeshes) { return {}; }
	if (!bTrialMeshes && Identity == FloatingTowerExterior && IsPlaceTaken(Meshes.Last()->GetBoundingBox(), Furniture))
	{
		Meshes.Pop(); // The scroll is the tower's last part.
	}
	// These shelter cells, the low shrine reveal and stair transition reuse the projected native
	// stone finish. Other room styles retain their own presentation owners.
	const bool bNativeStone = ((Family == EFamily::Hilltop || Family == EFamily::Tower || Family == EFamily::LeaningTower) && Meshes.IsEmpty()) ||
		Identity == 0x03DF0000 || Identity == 0x03DF0001 || Identity == 0x03DF0004 || Identity == 0x03E4000F || bStairTransition;
	UMaterialInterface* NativeMask = nullptr;
	if (bLowShrineInterior && !bNativeStone)
	{
		NativeMask = AcTownDecorationAssets::Resolve<UMaterialInterface>(HiddenSanctuarySurface);
		if (!NativeMask) { return Result; }
	}
	UMaterialInterface* NativeFinish = nullptr;
	int32 MillstoneSlot = INDEX_NONE;
	if (bNativeStone || Identity == 0x020003E6)
	{
		NativeFinish = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(CragstoneRoot) +
			(bNativeStone ? NativeStone : TEXT("Windmill/M_Millstone")));
		if (!NativeFinish) { return Result; }
		if (bSanctuary &&
			(SourceIdentity == 0x03F40001 || SourceIdentity == 0x03F40002 || SourceIdentity == 0x03F40004 ||
			 SourceIdentity == 0x03E20013 || SourceIdentity == 0x03E20014 ||
			 SourceIdentity == 0x03DF0000 || SourceIdentity == 0x03DF0001 || SourceIdentity == 0x03DF0004))
		{
			if (UMaterialInterface* Shaft = AcTownDecorationAssets::Resolve<UMaterialInterface>(
				FString(CragstoneTrialRoot) + TEXT("Site/Hilltop/M_HillShaft")))
			{
				NativeFinish = Shaft;
			}
		}
		if (bSanctuary && Family == EFamily::Hilltop && SourceIdentity == 0x010011C4)
		{
			if (UMaterialInterface* Steps = AcTownDecorationAssets::Resolve<UMaterialInterface>(
				FString(CragstoneTrialRoot) + TEXT("Site/Hilltop/M_HillSteps")))
			{
				NativeFinish = Steps;
			}
		}
		if (!bNativeStone)
		{
			MillstoneSlot = Source.GetMaterialIndex(TEXT("surface_0x080007DF"));
			if (MillstoneSlot == INDEX_NONE) { return Result; }
		}
	}
	// Part01 is the rotor's hub at the setup origin. All four authored sails share its
	// rigid rotation; the original five-part rig still owns the default-animation clock.
	const FName Socket = Identity == 0x020003E5 && Source.DoesSocketExist(TEXT("Part01"))
		? FName(TEXT("Part01")) : NAME_None;
	for (int32 Index = 0; Index < Meshes.Num(); ++Index)
	{
		const bool bShadow = bTrialMeshes && Roles[Index] == ESanctuaryPiece::Shadow;
		const FTransform Fit = bShadow ? FTransform(FVector(0, 0, -4)) : LocalFit;
		// Both the intact and fractured wings use the fort finish. Leave the
		// coastal iron master and the saved meshes shared with trial-off alone.
		UMaterialInterface* Finish = GuardianFinish;
		if (bSanctuary && Family == EFamily::Fort && Meshes[Index]->GetName().EndsWith(TEXT("_red")))
		{
			Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(TrialFortIron);
		}
		if (UStaticMeshComponent* Visual = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Meshes[Index],
			EAcPresentationLighting::RetainSource, Socket, Fit, Finish))
		{
			if (bTrialMeshes)
			{
				ConfigureSanctuaryPiece(*Visual, Roles[Index]);
			}
			if (bSanctuary && Family == EFamily::Hilltop &&
				Meshes[Index]->GetName().EndsWith(TEXT("_spalled")))
			{
				// Thin single-sided exterior relief skin shares walls with cutbase; its
				// non-watertight distance field bloats into the room corner and blackens Lumen GI.
				Visual->SetAffectDistanceFieldLighting(false);
			}
			if (bSanctuary && Meshes[Index]->GetFName() == TEXT("SM_HillBlades"))
			{
				Visual->SetCastShadow(false);
				Visual->SetCastContactShadow(false);
				AcUtil::OptOutOfCameraCollision(*Visual);
			}
			Visual->ComponentTags.Add(TEXT("CragstoneAuthored"));
			// The turning sails would yank the camera every revolution; the rest stops it.
			if (Identity == 0x020003E5) { AcUtil::OptOutOfCameraCollision(*Visual); }
			// The sun rakes along the billowed canvas, so its contact shadow drew dark triangles on itself (#9945).
			if (Meshes[Index]->GetFName() == TEXT("SM_rotor_3")) { Visual->SetCastContactShadow(false); }
			Result.Add(Visual);
		}
	}
	if (bNativeStone)
	{
		const TArray<FName> SlotNames = Source.GetMaterialSlotNames();
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			if (bFortStairTransition && Slot != FortStairMaterial) { continue; }
			const bool bShaftRockSlot = SlotNames.IsValidIndex(Slot) && IsShaftRock(Identity, SlotNames[Slot]);
			UMaterialInterface* const Rock = bShaftRockSlot
				? AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(CragstoneRoot) + ShaftRock) : nullptr;
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Rock ? Rock : NativeFinish);
		}
	}
	else if (Identity == 0x020003E6)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, MillstoneSlot, NativeFinish);
	}
	else if (NativeMask && !Result.IsEmpty())
	{
		// Follow the generated room's masked-shell ownership, including mounted
		// lights and Classic restoration of every original material slot.
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, NativeMask);
		}
	}
	else if (!Result.IsEmpty())
	{
		// A retained distance field darkens the recessed platform and capital.
		// Keep the original lighting owner if the replacement did not load.
		const EAcPresentationLighting SourceLighting =
			(bTrialPlatform || bTrialCapital || (bSanctuary && Family == EFamily::Fort && bTrialMeshes))
			? EAcPresentationLighting::ReleaseSource
			: EAcPresentationLighting::RetainSource;
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, SourceLighting);
	}
	Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
	if (UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(&Source))
	{
		for (const FTransform& Mount : TorchMounts(SourceIdentity))
		{
			const bool bStoneMount = SourceIdentity == 0x03E20015;
			UAcHoltburgPresentationComponent::AddWallTorch(*Static, Mount, bStoneMount, bStoneMount ? 4.5f : 7.5f);
		}
		if (Identity == 0x03F40000) { UAcHilltopTorchesComponent::Attach(*Static); }
	}
	return Result;
}

TArray<FTransform> AcCragstoneStructures::TorchMounts(uint32 Identity)
{
	if (Identity == 0x03E20015)
	{
		// The mount follows the upper wall's taper, leaving the doorway clear.
		return {FTransform(FRotationMatrix::MakeFromYZ(FVector(0, -1, -88.2 / 395.8), FVector::UpVector).ToQuat(),
			FVector(-220, 334, 175))};
	}
	if (Identity != 0x03E10000) { return {}; }
	return {FTransform(FRotator(0, -90, 0), FVector(-309.5, 0, 149))};
}

TArray<FTransform> AcCragstoneStructures::ShownTorchMounts(uint32 Identity)
{
	// Report every authored room torch kit to UAcPrefabLightService (#3640) so generated
	// fallback corner slots (family-03F4/room-0000, family-050E/room-0000) stand down cleanly.
	if (Identity == 0x03F40000 && AcAncientSanctuary::IsTrialEnabled())
	{
		TArray<UStaticMesh*> Meshes;
		if (!ResolveParts(CragstonePartIdentity(Identity), 0, Meshes) ||
			!UAcHoltburgPresentationComponent::HasWallTorch(false))
		{
			return {};
		}
		TArray<FTransform> Mounts;
		Mounts.Reserve(4);
		for (int32 Index = 0; Index < 4; ++Index) { Mounts.Add(AcHilltopTorchLayout::Mount(Index)); }
		return Mounts;
	}
	if (AcAncientSanctuary::IsTrialEnabled())
	{
		if (const TOptional<FTransform> Mount = AcAncientSanctuary::BunkerTorchMount(Identity);
			Mount.IsSet() && UAcHoltburgPresentationComponent::HasWallTorch(false))
		{
			return {*Mount};
		}
	}
	// The room's torches mount only with its parts, and only with the torch's own meshes.
	TArray<UStaticMesh*> Meshes;
	return ResolveParts(CragstonePartIdentity(Identity), 0, Meshes) &&
		UAcHoltburgPresentationComponent::HasWallTorch(Identity == 0x03E20015)
		? TorchMounts(Identity) : TArray<FTransform>();
}
