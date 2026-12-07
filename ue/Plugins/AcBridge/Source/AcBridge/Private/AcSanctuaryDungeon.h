#pragma once

#include "Containers/Array.h"
#include "UObject/SoftObjectPath.h"

struct FAcEnvCell;
struct FProcMeshSection;

namespace AcSanctuaryDungeon
{
	inline constexpr const TCHAR* AssetRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Sanctuary/");
	using FModuleLods = TArray<TArray<TArray<FProcMeshSection>>>;
	/** Eligible material slots; every drawable patch of a slot must have a supported role/finish. */
	uint32 StyledSlots(const FAcEnvCell& Cell);
	bool HasFloor(const FAcEnvCell& Cell);
	TArray<FSoftObjectPath> AssetPaths();
	/** Any thread. Tile original authored modules and clip to extracted convex regions. */
	bool Build(const FAcEnvCell& Cell, uint32 Mask, const FModuleLods& Modules, int32 Lod, TArray<FProcMeshSection>& OutSections);
}
