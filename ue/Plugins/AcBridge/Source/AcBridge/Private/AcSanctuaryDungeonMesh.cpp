#include "AcSanctuaryDungeon.h"

#include "AcEnvCellPatch.h"
#include "AcDungeonPatchMesh.h"
#include "AcWorldStreamerTypes.h"
#include "ProceduralMeshComponent.h"

bool AcSanctuaryDungeon::Build(const FAcEnvCell& Cell, uint32 Mask, const FModuleLods& Modules, int32 Lod,
	TArray<FProcMeshSection>& OutSections)
{
	OutSections.Reset(); OutSections.SetNum(3);
	if (Modules.Num() != 7 || Modules.ContainsByPredicate([Lod](const auto& Module) { return !Module.IsValidIndex(Lod); })) { return false; }
	double Floor = TNumericLimits<double>::Max();
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Normal.Z > .999) { Floor = FMath::Min(Floor, Patch.Distance / Patch.Normal.Z * 100.0); }
	}
	if (Floor == TNumericLimits<double>::Max())
	{
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			const FVector Up = FVector::CrossProduct(Patch.Normal, AcEnvCellPatch::Along(Patch.Normal));
			for (const FVector2D& Point : Patch.Outline) { Floor = FMath::Min(Floor, (Patch.Normal.Z * Patch.Distance + Up.Z * Point.Y) * 100.0); }
		}
	}
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Slot >= 32 || !(Mask & (1u << Patch.Slot))) { continue; }
		const int32 Role = Patch.Normal.Z > .999 ? 1 : Patch.Normal.Z < -.999 ? 2 : 0;
		const FVector Up = FVector::CrossProduct(Patch.Normal, AcEnvCellPatch::Along(Patch.Normal));
		const double Base = Role == 0 ? (Floor - Patch.Normal.Z * Patch.Distance * 100.0) / Up.Z : 0.0;
		const FVector2D Size = Role == 0 ? FVector2D(1100,470) : Role == 1 ? FVector2D(200,200) : FVector2D(88,88);
		FVector2D Minimum(TNumericLimits<double>::Max()), Maximum(TNumericLimits<double>::Lowest());
		for (const FVector2D& Point : Patch.Outline)
		{
			Minimum.X = FMath::Min(Minimum.X, Point.X * 100.0); Minimum.Y = FMath::Min(Minimum.Y, Point.Y * 100.0);
			Maximum.X = FMath::Max(Maximum.X, Point.X * 100.0); Maximum.Y = FMath::Max(Maximum.Y, Point.Y * 100.0);
		}
		const int32 FirstX = FMath::FloorToInt(Minimum.X / Size.X), LastX = FMath::CeilToInt(Maximum.X / Size.X);
		const int32 FirstY = FMath::FloorToInt((Minimum.Y - Base) / Size.Y), LastY = FMath::CeilToInt((Maximum.Y - Base) / Size.Y);
		if (static_cast<int64>(LastX - FirstX) * (LastY - FirstY) > 4096) { return false; }
		for (int32 Row = FirstY; Row < LastY; ++Row)
		{
			for (int32 Column = FirstX; Column < LastX; ++Column)
			{
				const int32 Variant = Role == 0 ? 6 : Role == 2 ? 5 : ((Column + Row * 2) % 5 + 5) % 5;
				AcDungeonPatchMesh::Clip(Modules[Variant][Lod], Patch, FVector2D(Column * Size.X, Row * Size.Y + Base), OutSections[Role]);
				if (OutSections[Role].ProcVertexBuffer.Num() > 600000) { return false; }
			}
		}
	}
	return OutSections.ContainsByPredicate([](const FProcMeshSection& Section) { return !Section.ProcIndexBuffer.IsEmpty(); });
}
