#include "AcDungeonRecipe.h"

#include "AcBridgeLog.h"
#include "AcDungeonGeneration.h"
#include "AcDungeonRegionMesh.h"
#include "Algo/Unique.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Package.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"

TArray<FSoftObjectPath> UAcDungeonRecipe::ArtPaths() const
{
	TArray<FSoftObjectPath> Paths;
	for (const TSoftObjectPtr<UStaticMesh>& Strip : Strips) { Paths.AddUnique(Strip.ToSoftObjectPath()); }
	if (!Floor.IsNull()) { Paths.AddUnique(Floor.ToSoftObjectPath()); }
	if (!FloorBacking.IsNull()) { Paths.AddUnique(FloorBacking.ToSoftObjectPath()); }
	return Paths;
}

TArray<FSoftObjectPath> FAcDungeonRecipeKit::Paths() const
{
	TArray<FSoftObjectPath> Result(CeilingPieces);
	if (!FrameMember.IsNull()) { Result.AddUnique(FrameMember); }
	if (!BrokenTimber.IsNull()) { Result.AddUnique(BrokenTimber); }
	if (!FrameFinish.IsNull()) { Result.AddUnique(FrameFinish); }
	if (!BankFinish.IsNull()) { Result.AddUnique(BankFinish); }
	if (!PassageCorner.IsNull()) { Result.AddUnique(PassageCorner); }
	if (!PassageDoorFrame.IsNull()) { Result.AddUnique(PassageDoorFrame); }
	if (!RetainingBoards.IsNull()) { Result.AddUnique(RetainingBoards); }
	if (!RampCleats.IsNull()) { Result.AddUnique(RampCleats); }
	if (!BankScree.IsNull()) { Result.AddUnique(BankScree); }
	if (!GallerySpoil.IsNull()) { Result.AddUnique(GallerySpoil); }
	if (!EarthThreshold.IsNull()) { Result.AddUnique(EarthThreshold); }
	if (!WallFinish.IsNull()) { Result.AddUnique(WallFinish); }
	return Result;
}

FAcDungeonRecipeKit UAcDungeonRecipe::Kit() const
{
	FAcDungeonRecipeKit Result;
	Result.Name = GetName();
	Result.Name.RemoveFromStart(TEXT("DA_"));
	for (const int64 Surface : WallSurfaces) { Result.WallSurfaces.Add(static_cast<uint32>(Surface)); }
	for (const int64 Surface : FloorSurfaces) { Result.FloorSurfaces.Add(static_cast<uint32>(Surface)); }
	for (const int64 Surface : CeilingSurfaces) { Result.CeilingSurfaces.Add(static_cast<uint32>(Surface)); }
	Result.WallFinish = WallFinish.ToSoftObjectPath();
	Result.FrameBays = FrameBays;
	Result.FrameMember = FrameMember.ToSoftObjectPath();
	Result.BrokenTimber = BrokenTimber.ToSoftObjectPath();
	Result.FrameFinish = FrameFinish.ToSoftObjectPath();
	Result.BankFinish = BankFinish.ToSoftObjectPath();
	Result.PassageCorner = PassageCorner.ToSoftObjectPath();
	Result.PassageDoorFrame = PassageDoorFrame.ToSoftObjectPath();
	Result.RetainingBoards = RetainingBoards.ToSoftObjectPath();
	Result.RampCleats = RampCleats.ToSoftObjectPath();
	Result.BankScree = BankScree.ToSoftObjectPath();
	Result.GallerySpoil = GallerySpoil.ToSoftObjectPath();
	Result.EarthThreshold = EarthThreshold.ToSoftObjectPath();
	for (const TSoftObjectPtr<UStaticMesh>& Piece : CeilingPieces)
	{
		if (!Piece.IsNull()) { Result.CeilingPieces.AddUnique(Piece.ToSoftObjectPath()); }
	}
	Result.CeilingPieceHeight = CeilingPieceHeight;
	const TSharedRef<AcDungeonLightRules::FRuleSet> Rules = MakeShared<AcDungeonLightRules::FRuleSet>();
	Rules->Name = Result.Name;
	FString Error;
	if (!AcDungeonLightRules::Parse(Lighting, *Rules, Error))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("DungeonDressing: recipe %s lights nothing: %s"), *Result.Name, *Error);
	}
	else if (!Rules->Rules.IsEmpty())
	{
		if (FrameBays.ContainsByPredicate([](const FAcDungeonFrameBay& Bay) { return Bay.bShaft; }))
		{
			Rules->ShaftBays = MakeShared<TArray<FAcDungeonFrameBay>>(FrameBays.FilterByPredicate(
				[](const FAcDungeonFrameBay& Bay) { return Bay.bShaft || (Bay.bUpper && Bay.bFlatRoof); }));
		}
		Result.Lighting = Rules;
	}
	return Result;
}

static constexpr double FloorBucket = 100.0;

void FAcDungeonRecipeInputs::FTriangleIndex::Query(const FBox2D& Box, TArray<int32>& OutTriangles) const
{
	OutTriangles.Reset();
	if (Columns == 0 || Rows == 0) { return; }
	const int32 X0 = FMath::Clamp(FMath::FloorToInt32((Box.Min.X - Origin.X) / FloorBucket), 0, Columns - 1);
	const int32 X1 = FMath::Clamp(FMath::FloorToInt32((Box.Max.X - Origin.X) / FloorBucket), 0, Columns - 1);
	const int32 Y0 = FMath::Clamp(FMath::FloorToInt32((Box.Min.Y - Origin.Y) / FloorBucket), 0, Rows - 1);
	const int32 Y1 = FMath::Clamp(FMath::FloorToInt32((Box.Max.Y - Origin.Y) / FloorBucket), 0, Rows - 1);
	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		for (int32 X = X0; X <= X1; ++X) { OutTriangles.Append(Buckets[Y * Columns + X]); }
	}
	OutTriangles.Sort();
	OutTriangles.SetNum(Algo::Unique(OutTriangles));
}

static FAcDungeonRecipeInputs::FTriangleIndex IndexTriangles(const FProcMeshSection& Section, const FVector2D& Min, const FVector2D& Max)
{
	FAcDungeonRecipeInputs::FTriangleIndex Index;
	Index.Origin = Min;
	Index.Columns = FMath::Max(1, FMath::CeilToInt32((Max.X - Min.X) / FloorBucket));
	Index.Rows = FMath::Max(1, FMath::CeilToInt32((Max.Y - Min.Y) / FloorBucket));
	Index.Buckets.SetNum(Index.Columns * Index.Rows);
	for (int32 Triangle = 0; Triangle * 3 + 2 < Section.ProcIndexBuffer.Num(); ++Triangle)
	{
		FBox2D Box(ForceInit);
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const FVector& Position = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Triangle * 3 + Corner]].Position;
			Box += FVector2D(Position.X, Position.Y);
		}
		const int32 X0 = FMath::Clamp(FMath::FloorToInt32((Box.Min.X - Min.X) / FloorBucket), 0, Index.Columns - 1);
		const int32 X1 = FMath::Clamp(FMath::FloorToInt32((Box.Max.X - Min.X) / FloorBucket), 0, Index.Columns - 1);
		const int32 Y0 = FMath::Clamp(FMath::FloorToInt32((Box.Min.Y - Min.Y) / FloorBucket), 0, Index.Rows - 1);
		const int32 Y1 = FMath::Clamp(FMath::FloorToInt32((Box.Max.Y - Min.Y) / FloorBucket), 0, Index.Rows - 1);
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			for (int32 X = X0; X <= X1; ++X) { Index.Buckets[Y * Index.Columns + X].Add(Triangle); }
		}
	}
	return Index;
}

// The package path the generated records name a material by (the service resolves and admits it).
static bool MaterialPaths(const UStaticMesh& Mesh, TArray<FString>& OutPaths)
{
	OutPaths.Reset();
	for (const FStaticMaterial& Slot : Mesh.GetStaticMaterials())
	{
		if (!Slot.MaterialInterface) { return false; }
		OutPaths.Add(Slot.MaterialInterface->GetPackage()->GetName());
	}
	return !OutPaths.IsEmpty();
}

FAcDungeonRecipeArt UAcDungeonRecipe::FindArt() const
{
	check(IsInGameThread());
	FAcDungeonRecipeArt Art;
	for (const TSoftObjectPtr<UStaticMesh>& Strip : Strips) { Art.Strips.Add(Strip.Get()); }
	Art.Floor = Floor.Get();
	Art.FloorBacking = FloorBacking.Get();
	return Art;
}

TSharedPtr<const FAcDungeonRecipeInputs, ESPMode::ThreadSafe> UAcDungeonRecipe::Snapshot(const FAcDungeonRecipeArt& Art, FString& OutError) const
{
	const TSharedRef<FAcDungeonRecipeInputs, ESPMode::ThreadSafe> Inputs = MakeShared<FAcDungeonRecipeInputs, ESPMode::ThreadSafe>();
	Inputs->SkipShellTags = SkipShellTags;
	for (const int64 Surface : WallSurfaces) { Inputs->WallSurfaces.Add(static_cast<uint32>(Surface)); }
	for (const int64 Surface : FloorSurfaces) { Inputs->FloorSurfaces.Add(static_cast<uint32>(Surface)); }
	// Every strip, readable and on the same material slots, or no sweep at all (never a partial style).
	for (int32 Index = 0; Index < Strips.Num(); ++Index)
	{
		const TSoftObjectPtr<UStaticMesh>& Path = Strips[Index];
		const UStaticMesh* Mesh = Art.Strips.IsValidIndex(Index) ? Art.Strips[Index] : nullptr;
		TArray<AcDungeonSweep::FStripSourceSection> Source;
		AcDungeonSweep::FStrip Strip;
		TArray<FString> Materials;
		if (!Mesh || !AcDungeonSweep::ReadStrip(*Mesh, Source) || !AcDungeonSweep::AnalyzeStrip(Source, Strip) || !MaterialPaths(*Mesh, Materials))
		{
			OutError = FString::Printf(TEXT("strip %s is missing or unreadable"), *Path.ToString());
			return nullptr;
		}
		if (!Inputs->StripMaterials.IsEmpty() && Materials != Inputs->StripMaterials)
		{
			OutError = FString::Printf(TEXT("strip %s does not share the strips' materials"), *Path.ToString());
			return nullptr;
		}
		Inputs->StripMaterials = MoveTemp(Materials);
		Inputs->Strips.Add(MoveTemp(Strip));
	}
	if (!Inputs->FloorSurfaces.IsEmpty())
	{
		const UStaticMesh* Donor = Art.Floor;
		const FStaticMeshRenderData* Render = Donor ? Donor->GetRenderData() : nullptr;
		if (!Donor || !Render || !AcDungeonRegionMesh::Read(*Donor, Inputs->FloorLevels) || !MaterialPaths(*Donor, Inputs->FloorMaterials) ||
			Inputs->FloorLevels.Num() > AcDungeonGeneration::MaxLevels || !Art.FloorBacking)
		{
			OutError = FString::Printf(TEXT("floor %s or its backing is missing or unreadable"), *Floor.ToString());
			return nullptr;
		}
		// Start from the recipe's first level; the rest swap where the donor's do (docs/dungeon-lods.md).
		const int32 First = FMath::Clamp(FloorFirstLevel, 0, Inputs->FloorLevels.Num() - 1);
		Inputs->FloorLevels.RemoveAt(0, First);
		const double Radius = Donor->GetBounds().SphereRadius;
		for (int32 Level = First + 1; Level < First + Inputs->FloorLevels.Num(); ++Level)
		{
			Inputs->FloorSwaps.Add(AcDungeonGeneration::DistanceAt(Radius, Render->ScreenSize[Level].Default));
		}
		Inputs->FloorBacking = FloorBacking.ToSoftObjectPath().GetLongPackageName();
		// The tile is the first level's plan extent; every level is indexed over it.
		FBox2D Tile(ForceInit);
		for (const FProcMeshSection& Section : Inputs->FloorLevels[0])
		{
			for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer) { Tile += FVector2D(Vertex.Position.X, Vertex.Position.Y); }
		}
		if (!Tile.bIsValid || Tile.GetSize().GetMin() < 100.0)
		{
			OutError = FString::Printf(TEXT("floor %s has no plan extent to tile"), *Floor.ToString());
			return nullptr;
		}
		Inputs->FloorTileMin = Tile.Min;
		Inputs->FloorTileSize = Tile.GetSize();
		for (const TArray<FProcMeshSection>& Level : Inputs->FloorLevels)
		{
			TArray<FAcDungeonRecipeInputs::FTriangleIndex>& Sections = Inputs->FloorIndex.AddDefaulted_GetRef();
			for (const FProcMeshSection& Section : Level) { Sections.Add(IndexTriangles(Section, Tile.Min, Tile.Max)); }
		}
	}
	// A recipe with neither strips nor a floor generates nothing (it may only light its set): no block seeds a job.
	return Inputs;
}
