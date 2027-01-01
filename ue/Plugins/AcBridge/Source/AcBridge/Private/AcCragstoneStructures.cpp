#include "AcCragstoneStructures.h"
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
#include "AcHilltopTorchesComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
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
		Identity == 0x03DF0000 || Identity == 0x03DF0001 || Identity == 0x03DF0003 || Identity == 0x03DF0004)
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
		Result.Add(AcTownDecorationAssets::ObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Sanctuary/M_NativeHidden")));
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
	const FTransform LocalFit(bCorrectOrigin ? FVector(0, 10, 0) : FVector::ZeroVector);
	Identity = PartIdentity;
	TArray<UStaticMeshComponent*> Result;
	const EFamily Family = FamilyFor(Identity);
	if (Family == EFamily::None || !Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound"))) { return Result; }
	if (SourceIdentity == 0x020003C4)
	{
		const FString Folder = FString(CragstoneRoot) + TEXT("FittedStairs/");
		const TCHAR* Flight = Source.ComponentHasTag(TEXT("FittedStairEnd")) ? TEXT("SM_End") :
			Source.ComponentHasTag(TEXT("FittedStairRun")) ? TEXT("SM_Run") : TEXT("SM_Full");
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Folder + Flight);
		UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(Folder + TEXT("M_Quarry"));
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
	if (Identity == FloatingTowerExterior && IsPlaceTaken(Meshes.Last()->GetBoundingBox(), Furniture))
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
		NativeMask = AcTownDecorationAssets::Resolve<UMaterialInterface>(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Sanctuary/M_NativeHidden"));
		if (!NativeMask) { return Result; }
	}
	UMaterialInterface* NativeFinish = nullptr;
	int32 MillstoneSlot = INDEX_NONE;
	if (bNativeStone || Identity == 0x020003E6)
	{
		NativeFinish = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(CragstoneRoot) +
			(bNativeStone ? NativeStone : TEXT("Windmill/M_Millstone")));
		if (!NativeFinish) { return Result; }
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
	for (UStaticMesh* Mesh : Meshes)
	{
		if (UStaticMeshComponent* Visual = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource, Socket, LocalFit))
		{
			Visual->ComponentTags.Add(TEXT("CragstoneAuthored"));
			// The turning sails would yank the camera every revolution; the rest stops it.
			if (Identity == 0x020003E5) { AcUtil::OptOutOfCameraCollision(*Visual); }
			// The sun rakes along the billowed canvas, so its contact shadow drew dark triangles on itself (#9945).
			if (Mesh->GetFName() == TEXT("SM_rotor_3")) { Visual->SetCastContactShadow(false); }
			Result.Add(Visual);
		}
	}
	if (bNativeStone)
	{
		const TArray<FName> SlotNames = Source.GetMaterialSlotNames();
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			if (bFortStairTransition && Slot != FortStairMaterial) { continue; }
			UMaterialInterface* const Rock = SlotNames.IsValidIndex(Slot) && IsShaftRock(Identity, SlotNames[Slot])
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
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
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
	// The room's torches mount only with its parts, and only with the torch's own meshes.
	TArray<UStaticMesh*> Meshes;
	return ResolveParts(CragstonePartIdentity(Identity), 0, Meshes) &&
		UAcHoltburgPresentationComponent::HasWallTorch(Identity == 0x03E20015)
		? TorchMounts(Identity) : TArray<FTransform>();
}
