#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

// The profile generator and the live projection must resolve the same hard
// references. A pavement index selects a particular set of matching edges.
namespace MattekarDesertGround
{
	template <typename VisitorType>
	void ForEachShape(VisitorType Visit)
	{
		struct FShape
		{
			const TCHAR* Key;
			const TCHAR* Folder;
			const TCHAR* Name;
			int32 Count;
			const TCHAR* MaterialName = nullptr;
		};
		const FShape Shapes[] = {
			{TEXT("fallen-limb"), TEXT("DesertWindfall"), TEXT("FallenLimb"), 1},
			{TEXT("broken-branch"), TEXT("DesertWindfall"), TEXT("BrokenBranch"), 1},
			{TEXT("layered-slab"), TEXT("DesertWindfall"), TEXT("LayeredSlab"), 3},
			{TEXT("clay-pan"), TEXT("DesertPans"), TEXT("ClayPan"), 3},
			{TEXT("cushion"), TEXT("DesertPans"), TEXT("Cushion"), 3},
			{TEXT("succulent"), TEXT("DesertPans"), TEXT("Succulent"), 3},
			{TEXT("pavement"), TEXT("DesertPavement"), TEXT("Pavement"), 16},
			{TEXT("dry-frond"), TEXT("DesertHerbs"), TEXT("DryFrond"), 6, TEXT("Litter")},
		};
		for (const FShape& Shape : Shapes)
		{
			const FString Folder = FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/%s/"), Shape.Folder);
			const TCHAR* Material = Shape.MaterialName ? Shape.MaterialName : Shape.Name;
			const FString Surface = Shape.Count == 1
				? FString(TEXT("/Game/Mattekar/Rendition/WorldArt/NaturalDeadwood/M_DeadwoodWindfall.M_DeadwoodWindfall"))
				: Folder + FString::Printf(TEXT("M_Desert%s.M_Desert%s"), Material, Material);
			for (int32 Index = 0; Index < Shape.Count; ++Index)
			{
				const FString Slug = FString::Printf(TEXT("desert-%s-%02d"), Shape.Key, Index);
				FString Mesh = FString(TEXT("SM_Desert")) + Shape.Name;
				if (Shape.Count > 1)
				{
					Mesh += FString::Printf(TEXT("_%02d"), Index);
				}
				Visit(Slug, Folder + Mesh + TEXT(".") + Mesh, Surface);
			}
		}
	}
}
