#include "AcMossDungeon.h"

#include "AcEarthTunnel.h"
#include "AcEarthCrossing.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"

uint32 AcMossDungeon::StyledSlots(const FAcEnvCell& Cell)
{
	// Actual finish pairs, never the representative surface baked into a shape.
	const bool bLower = Cell.Surfaces.Contains(0x08000526u) && Cell.Surfaces.Contains(0x080002ACu);
	const bool bUpper = Cell.Surfaces.Contains(0x0800056Fu) && Cell.Surfaces.Contains(0x08000527u);
	if (!bLower && !bUpper) { return 0; }
	uint32 Supported = 0, Unsupported = 0;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Slot >= 8 || !Cell.Surfaces.IsValidIndex(Patch.Slot)) { continue; }
		const uint32 Surface = Cell.Surfaces[Patch.Slot];
		const bool bFinish = bLower ? (Surface == 0x08000526u || Surface == 0x080002ACu) :
			(Surface == 0x0800056Fu || Surface == 0x08000527u);
		const bool bPlane = FMath::Abs(Patch.Normal.Z) < .01 || FMath::Abs(Patch.Normal.Z) > .999;
		(bFinish && bPlane ? Supported : Unsupported) |= 1u << Patch.Slot;
	}
	return Supported & ~Unsupported;
}

bool AcMossDungeon::FindEarthBoundaries(const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, uint16& OutBoundaries)
{
	OutBoundaries = 0;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (!Portal.bEarthOpening || !Portal.bHasBounds) { continue; }
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (!Other) { continue; }
		const FVector Center = Cell.AcRot.RotateVector((Portal.Min + Portal.Max) * .5) + Cell.AcPos;
		const bool bCrossing = AcEarthCrossing::IsSupportedLayout(*Other, FindCell);
		const bool bBoundary = Other->Portals.ContainsByPredicate([Other, &Cell, &Center, bCrossing](const FAcEnvCellPortal& Opening)
		{
			return (AcEarthTunnel::HasMossBoundary(*Other, Opening, Cell) ||
				(bCrossing && AcEarthTunnel::HasMossOpening(*Other, Opening, Cell))) &&
				(Other->AcRot.RotateVector((Opening.Min + Opening.Max) * .5) + Other->AcPos).Equals(Center, .03);
		});
		if (bBoundary)
		{
			// A bit names the shape's opening, not a list position: repeated portal entries
			// shift a placement's list, so one position can be different openings in two copies.
			// The cache has fourteen free bits below its shape key. An unsupported
			// boundary index keeps the whole cell native instead of sharing a wrong fit.
			if (Portal.EarthOpeningIndex >= 14) { return false; }
			OutBoundaries |= 1u << Portal.EarthOpeningIndex;
		}
	}
	return true;
}

uint64 AcMossDungeon::CacheKey(const FAcEnvCell& Cell, uint16 Boundaries)
{
	// A 10 m vertical phase keeps a lower cell and its upper storey on one relief.
	// The tile's other coordinates are in its native frame, as in the shared styles.
	const uint32 Phase = (FMath::RoundToInt(Cell.AcPos.Z * 100.0) % 1000 + 1000) % 1000;
	return (static_cast<uint64>(Cell.ShapeKey) << 32) | (static_cast<uint32>(Boundaries & 0x3FFF) << 18) |
		(Phase << 8) | StyledSlots(Cell);
}

TArray<FSoftObjectPath> AcMossDungeon::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : {TEXT("WallRock"), TEXT("WallMoss"), TEXT("WallVines"), TEXT("GroundMoss"),
		TEXT("GroundStones"), TEXT("GroundFern"), TEXT("CeilingMoss"), TEXT("CeilingVines")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name));
	}
	for (const TCHAR* Name : {TEXT("Ground"), TEXT("Rock"), TEXT("Moss"), TEXT("Foliage")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("M_") + Name));
	}
	check(Result.Num() == FernAssetIndex);
	Result.Emplace(FernMeshPath);
	return Result;
}
