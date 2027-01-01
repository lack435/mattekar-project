#include "AcSanctuaryDungeon.h"

#include "AcAncientSanctuary.h"
#include "AcCragstoneStructures.h"
#include "AcSanctuarySpire.h"
#include "AcSanctuarySummitTower.h"
#include "AcSanctuaryAscendingTowers.h"
#include "AcSanctuaryInlandFortress.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"

static int32 SanctuaryRole(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch)
{
	if (!Cell.Surfaces.IsValidIndex(Patch.Slot)) { return INDEX_NONE; }
	const uint32 Surface = Cell.Surfaces[Patch.Slot];
	// The spire's saved walls and floor coexist with only the shared flat ceiling.
	// Restrict this by actual palette so other finishes keep their former roles.
	if (AcSanctuarySpire::IsRoomPalette(Cell.ShapeKey, Cell.Surfaces))
	{
		return Surface == 0x080004DA && Patch.Normal.Z < -.999 ? 2 : INDEX_NONE;
	}
	// These basements reuse one masonry finish across all three orientations.
	// Their other palettes remain independent of this shared masonry kit.
	const bool bFortBasement = (Cell.ShapeKey >> 16) == 0x03E2;
	if (bFortBasement || (Cell.ShapeKey >> 16) == 0x03E5)
	{
		if (Patch.Normal.Z > .999 && (Surface == 0x08000233 || Surface == 0x08000372 ||
			(bFortBasement && Surface == 0x08000757))) { return 1; }
		if (Patch.Normal.Z < -.999 && (Surface == 0x08000233 || Surface == 0x08000790 ||
			Surface == 0x080004D9 || (bFortBasement && Surface == 0x08000757))) { return 2; }
		if (FMath::Abs(Patch.Normal.Z) < .25 && (Surface == 0x08000233 || Surface == 0x08000790 ||
			Surface == 0x08000758 || (bFortBasement && Surface == 0x08000756))) { return 0; }
	}
	// The low shrine uses a different indoor palette. These common legacy
	// finishes are eligible only on its shared room geometry, never globally.
	if ((Cell.ShapeKey >> 16) == 0x03E4)
	{
		if (Patch.Normal.Z > .999 && (Surface == 0x08000372 || Surface == 0x08000757 ||
			Surface == 0x080001F7 || Surface == 0x08000233)) { return 1; }
		if (Patch.Normal.Z < -.999 && (Surface == 0x08000372 || Surface == 0x08000757 ||
			Surface == 0x08000233)) { return 2; }
		if (FMath::Abs(Patch.Normal.Z) < .25 && (Surface == 0x08000233 || Surface == 0x08000756 ||
			Surface == 0x08000230)) { return 0; }
	}
	if (Patch.Normal.Z > .999 && (Surface == 0x080004DA || Surface == 0x08000671)) { return 1; }
	if (Patch.Normal.Z < -.999 && (Surface == 0x08000233 || Surface == 0x080004DA)) { return 2; }
	if (FMath::Abs(Patch.Normal.Z) < .25 && (Surface == 0x080004D9 || Surface == 0x080004DA)) { return 0; }
	return INDEX_NONE;
}

uint32 AcSanctuaryDungeon::StyledSlots(const FAcEnvCell& Cell)
{
	const bool bFortTrial = AcAncientSanctuary::UsesFortSampleTrial(Cell.ShapeKey);
	// Saved architecture normally owns every surface. The spire deliberately
	// retains the shared ceiling, with disjoint slot roles on the first and cached copies.
	const AcCragstoneStructures::EFamily Family = AcCragstoneStructures::FamilyFor(Cell.ShapeKey);
	const bool bUnmatchedSummitPalette = Family == AcCragstoneStructures::EFamily::SummitTower &&
		!AcSanctuarySummitTower::IsRoomPalette(Cell.ShapeKey, Cell.Surfaces);
	const bool bUnmatchedAscendingPalette = Family == AcCragstoneStructures::EFamily::AscendingTowers &&
		!AcSanctuaryAscendingTowers::IsRoomPalette(Cell.ShapeKey, Cell.Surfaces);
	const bool bUnmatchedInlandPalette = Family == AcCragstoneStructures::EFamily::InlandFortress &&
		!AcSanctuaryInlandFortress::IsRoomPalette(Cell.ShapeKey, Cell.Surfaces);
	if (Family != AcCragstoneStructures::EFamily::None && Family != AcCragstoneStructures::EFamily::Spire &&
		!bUnmatchedSummitPalette && !bUnmatchedAscendingPalette && !bUnmatchedInlandPalette) { return 0; }
	uint32 Supported = 0, Unsupported = 0;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Slot >= 32) { continue; }
		// In mixed passages the original dressing still owns the rock slots.
		if (bFortTrial && Cell.Surfaces.IsValidIndex(Patch.Slot) &&
			AcAncientSanctuary::FortMasonryName(Cell.Surfaces[Patch.Slot]))
		{
			continue;
		}
		(SanctuaryRole(Cell, Patch) == INDEX_NONE ? Unsupported : Supported) |= 1u << Patch.Slot;
	}
	return Supported & ~Unsupported;
}

bool AcSanctuaryDungeon::HasFloor(const FAcEnvCell& Cell)
{
	const uint32 Mask = StyledSlots(Cell);
	return Cell.Patches.ContainsByPredicate([Mask, &Cell](const FAcEnvCellPatch& Patch)
	{
		return Patch.Slot < 32 && (Mask & (1u << Patch.Slot)) && SanctuaryRole(Cell, Patch) == 1;
	});
}

TArray<FSoftObjectPath> AcSanctuaryDungeon::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : {TEXT("Floor0"), TEXT("Floor1"), TEXT("Floor2"), TEXT("Floor3"), TEXT("Floor4"), TEXT("Ceiling"), TEXT("Wall")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("M_NativeHidden")));
	return Result;
}
