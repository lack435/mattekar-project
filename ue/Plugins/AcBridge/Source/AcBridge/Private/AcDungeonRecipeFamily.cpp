#include "AcDungeonRecipeFamily.h"

#include "AcBridgeLog.h"
#include "AcDungeonFeatures.h"
#include "AcDungeonGenerationService.h"
#include "AcDungeonRegionMesh.h"
#include "AcDungeonSweepBuilder.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonValue.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "Util/AcPresentationAssetLoad.h"

// AC metres. A placement's wall bases are swept at its cells' main floor at the cell origin, as the install sweep's.
static constexpr double OriginFloor = .05;
static constexpr double LevelTolerance = .02;

namespace
{
	/** One cell of a tile placement with its shape features. */
	struct FMember
	{
		uint32 FullCellId = 0;
		const FAcEnvCell* Cell = nullptr;
		TSharedPtr<const AcDungeonFeatures::FShapeFeatures, ESPMode::ThreadSafe> Features;
		FSHAHash Key;
	};
}

namespace AcDungeonRecipeGenerator
{
static bool Dresses(const FAcEnvCell& Cell, const FAcDungeonRecipeInputs& Recipe)
{
	return Cell.Surfaces.ContainsByPredicate([&Recipe](uint32 Surface)
	{
		return Recipe.WallSurfaces.Contains(Surface) || Recipe.FloorSurfaces.Contains(Surface);
	});
}

static bool SlotIn(const FAcEnvCell& Cell, uint16 Slot, const TSet<uint32>& Surfaces)
{
	return Cell.Surfaces.IsValidIndex(Slot) && Surfaces.Contains(Cell.Surfaces[Slot]);
}

bool HasSeed(const AcDungeonGeneration::FBlockSnapshot& Block, const FAcDungeonRecipeInputs& Recipe)
{
	return Block.Cells.ContainsByPredicate([&Recipe](const TPair<uint32, FAcEnvCell>& Pair) { return Dresses(Pair.Value, Recipe); });
}

static FString PlacementKey(const FAcEnvCell& Cell)
{
	// The install sweep's placement: same environment, position (cm) and orientation (1/1000).
	return FString::Printf(TEXT("%04X|%d|%d|%d|%d|%d|%d|%d"), Cell.ShapeKey >> 16, FMath::RoundToInt(Cell.AcPos.X * 100),
		FMath::RoundToInt(Cell.AcPos.Y * 100), FMath::RoundToInt(Cell.AcPos.Z * 100), FMath::RoundToInt(Cell.AcRot.W * 1000),
		FMath::RoundToInt(Cell.AcRot.X * 1000), FMath::RoundToInt(Cell.AcRot.Y * 1000), FMath::RoundToInt(Cell.AcRot.Z * 1000));
}

// The distance (AC metres, plan) from Point to a convex counter-clockwise piece; zero inside it.
static double PieceDistance(const FVector2D& Point, const TArray<FVector>& Piece)
{
	bool bInside = true;
	double Nearest = UE_BIG_NUMBER;
	for (int32 Index = 0; Index < Piece.Num(); ++Index)
	{
		const FVector2D A(Piece[Index].X, Piece[Index].Y);
		const FVector2D B(Piece[(Index + 1) % Piece.Num()].X, Piece[(Index + 1) % Piece.Num()].Y);
		const FVector2D Edge = B - A;
		bInside &= FVector2D::CrossProduct(Edge, Point - A) >= 0.0;
		const double Squared = Edge.SizeSquared();
		const double T = Squared > 0.0 ? FMath::Clamp(FVector2D::DotProduct(Point - A, Edge) / Squared, 0.0, 1.0) : 0.0;
		Nearest = FMath::Min(Nearest, FVector2D::Distance(Point, A + Edge * T));
	}
	return bInside ? 0.0 : Nearest;
}

// The member whose floor a point (UE local cm) stands on, else the nearest; the first wins a tie.
static int32 OwningMember(const FVector3f& Point, TConstArrayView<FMember> Members)
{
	const FVector2D Plan(Point.X / 100.0, -Point.Y / 100.0);
	int32 Best = 0;
	double BestDistance = UE_BIG_NUMBER;
	for (int32 Member = 0; Member < Members.Num(); ++Member)
	{
		for (const AcDungeonFeatures::FFloorRegion& Region : Members[Member].Features->Floors)
		{
			for (const TArray<FVector>& Piece : Region.Pieces)
			{
				const double Distance = PieceDistance(Plan, Piece);
				if (Distance < BestDistance)
				{
					BestDistance = Distance;
					Best = Member;
				}
			}
		}
		if (BestDistance == 0.0) { break; }
	}
	return Best;
}

// Split one section's triangles among the members by where each triangle's middle stands.
static void Partition(const FProcMeshSection& Section, TConstArrayView<FMember> Members, TArray<FProcMeshSection>& OutByMember)
{
	OutByMember.SetNum(Members.Num());
	TArray<TMap<uint32, uint32>> Remap;
	Remap.SetNum(Members.Num());
	for (int32 Corner = 0; Corner + 2 < Section.ProcIndexBuffer.Num(); Corner += 3)
	{
		const uint32 Indices[3] = {Section.ProcIndexBuffer[Corner], Section.ProcIndexBuffer[Corner + 1], Section.ProcIndexBuffer[Corner + 2]};
		const FVector3f Middle = FVector3f((Section.ProcVertexBuffer[Indices[0]].Position + Section.ProcVertexBuffer[Indices[1]].Position +
			Section.ProcVertexBuffer[Indices[2]].Position) / 3.0);
		const int32 Member = OwningMember(Middle, Members);
		FProcMeshSection& Target = OutByMember[Member];
		for (const uint32 Index : Indices)
		{
			uint32* Known = Remap[Member].Find(Index);
			if (!Known)
			{
				Known = &Remap[Member].Add(Index, static_cast<uint32>(Target.ProcVertexBuffer.Add(Section.ProcVertexBuffer[Index])));
			}
			Target.ProcIndexBuffer.Add(*Known);
		}
	}
}

// The edge sweep: the placement's wall bases at the origin floor, merged across its cells (a wall split between
// cells is one run, a wall two cells draw is one), ends classified against every run, then the styled runs swept.
static TArray<FProcMeshSection> SweepPlacement(TConstArrayView<FMember> Members, const FAcDungeonRecipeInputs& Recipe)
{
	TArray<FProcMeshSection> Sections;
	if (Recipe.Strips.IsEmpty()) { return Sections; }
	// The install sweep leaves out a placement whose cells disagree on their surfaces; so does this.
	const TArray<uint32>& Surfaces = Members[0].Cell->Surfaces;
	if (Members.ContainsByPredicate([&Surfaces](const FMember& Member) { return Member.Cell->Surfaces != Surfaces; })) { return Sections; }
	TArray<AcDungeonFeatures::FWallRun> Runs;
	for (const FMember& Member : Members)
	{
		const AcDungeonFeatures::FShapeFeatures& Features = *Member.Features;
		if (!Features.bHasGeometry || Features.MainFloor > OriginFloor) { continue; }
		for (const AcDungeonFeatures::FWallRun& Base : Features.Bases)
		{
			if (FMath::Abs(Base.A.Z - Features.MainFloor) <= LevelTolerance) { Runs.Add(Base); }
		}
	}
	Runs = AcDungeonFeatures::MergeRuns(MoveTemp(Runs));
	AcDungeonFeatures::ClassifyEnds(Runs, nullptr);
	FAcSweepVariant Variant;
	Variant.Environment = static_cast<uint16>(Members[0].Cell->ShapeKey >> 16);
	Variant.SlotCount = 1;
	const auto ToEnd = [&Runs](const AcDungeonFeatures::FRunEnd& End)
	{
		FAcSweepEnd Result;
		if (End.Kind == AcDungeonFeatures::EEnd::InsideCorner || End.Kind == AcDungeonFeatures::EEnd::OutsideCorner)
		{
			Result.bCorner = true;
			Result.OtherInward = FVector2f(Runs[End.Other].Inward);
			Result.OtherLean = static_cast<float>(Runs[End.Other].Lean);
		}
		return Result;
	};
	for (const AcDungeonFeatures::FWallRun& Run : Runs)
	{
		if (!SlotIn(*Members[0].Cell, Run.Slot, Recipe.WallSurfaces)) { continue; }
		FAcSweepRun& Swept = Variant.Runs.AddDefaulted_GetRef();
		Swept.A = FVector2f(Run.A.X, Run.A.Y);
		Swept.B = FVector2f(Run.B.X, Run.B.Y);
		Swept.Inward = FVector2f(Run.Inward);
		Swept.Lean = static_cast<float>(Run.Lean);
		Swept.Ends[0] = ToEnd(Run.StartEnd);
		Swept.Ends[1] = ToEnd(Run.EndEnd);
	}
	if (Variant.Runs.IsEmpty()) { return Sections; }
	const TArray<bool> Styled{true};
	AcDungeonSweep::SweepVariant(Variant, Styled, Recipe.Strips, Recipe.StripMaterials.Num(), Variant.Environment * 2654435761u, Sections);
	return Sections;
}

// One floor piece filled with the donor: the donor repeats at its tile size across the piece's plan bounds, each
// copy clipped to the piece (only the triangles under it) and raised to the piece's height. Appends per level, per section.
static void FillPiece(const TArray<FVector>& Piece, uint16 Slot, const FAcDungeonRecipeInputs& Recipe, TArray<TArray<FProcMeshSection>>& InOutLevels)
{
	FBox2D Plan(ForceInit);
	for (const FVector& Point : Piece) { Plan += FVector2D(Point.X * 100.0, -Point.Y * 100.0); }
	const FVector2D& Size = Recipe.FloorTileSize;
	const FVector2D& Min = Recipe.FloorTileMin;
	const double Height = Piece[0].Z * 100.0;
	TArray<int32> Triangles;
	for (int32 Column = FMath::FloorToInt32((Plan.Min.X - Min.X) / Size.X); Column <= FMath::FloorToInt32((Plan.Max.X - Min.X) / Size.X); ++Column)
	{
		for (int32 Row = FMath::FloorToInt32((Plan.Min.Y - Min.Y) / Size.Y); Row <= FMath::FloorToInt32((Plan.Max.Y - Min.Y) / Size.Y); ++Row)
		{
			// The piece in this copy's donor frame (UE cm offset; AC metres with y the other way).
			const FVector2D Offset(Column * Size.X, Row * Size.Y);
			FAcEnvCellRegion Local;
			Local.Kind = 1;
			Local.Slot = Slot;
			for (const FVector& Point : Piece) { Local.Outline.Emplace(Point.X - Offset.X / 100.0, Point.Y + Offset.Y / 100.0); }
			const FBox2D Box(Plan.Min - Offset, Plan.Max - Offset);
			for (int32 Level = 0; Level < Recipe.FloorLevels.Num(); ++Level)
			{
				InOutLevels[Level].SetNum(FMath::Max(InOutLevels[Level].Num(), Recipe.FloorLevels[Level].Num()));
				for (int32 Material = 0; Material < Recipe.FloorLevels[Level].Num(); ++Material)
				{
					Recipe.FloorIndex[Level][Material].Query(Box, Triangles);
					if (Triangles.IsEmpty()) { continue; }
					FProcMeshSection& Target = InOutLevels[Level][Material];
					const int32 First = Target.ProcVertexBuffer.Num();
					AcDungeonRegionMesh::Clip(Recipe.FloorLevels[Level][Material], Triangles, Local, Target);
					for (int32 Vertex = First; Vertex < Target.ProcVertexBuffer.Num(); ++Vertex)
					{
						Target.ProcVertexBuffer[Vertex].Position += FVector(Offset.X, Offset.Y, Height);
					}
				}
			}
		}
	}
}

// The region fill over a member's styled level floors; a piece two cells both draw goes to the first.
static TArray<TArray<FProcMeshSection>> FillMember(const FMember& Member, const FAcDungeonRecipeInputs& Recipe, TSet<FString>& InOutSeen,
	TArray<int32>& OutBackingSlots)
{
	TArray<TArray<FProcMeshSection>> Levels;
	if (Recipe.FloorLevels.IsEmpty()) { return Levels; }
	Levels.SetNum(Recipe.FloorLevels.Num());
	for (const AcDungeonFeatures::FFloorRegion& Region : Member.Features->Floors)
	{
		if (!Region.IsLevel() || !SlotIn(*Member.Cell, Region.Slot, Recipe.FloorSurfaces)) { continue; }
		for (const TArray<FVector>& Piece : Region.Pieces)
		{
			FString Signature = FString::Printf(TEXT("%.2f"), Piece[0].Z);
			for (const FVector& Point : Piece) { Signature += FString::Printf(TEXT("|%.2f,%.2f"), Point.X, Point.Y); }
			// The cell's native floor goes under the donor either way, though only the first cell lays the donor.
			OutBackingSlots.AddUnique(Region.Slot);
			bool bSeen = false;
			InOutSeen.Add(Signature, &bSeen);
			if (bSeen) { continue; }
			FillPiece(Piece, Region.Slot, Recipe, Levels);
		}
	}
	return Levels;
}

static TSharedRef<FJsonObject> MakePiece(const FString& Name, const FString& Material)
{
	const TSharedRef<FJsonObject> Piece = MakeShared<FJsonObject>();
	Piece->SetStringField(TEXT("name"), Name);
	Piece->SetStringField(TEXT("material"), Material);
	// The kits' existing lighting participation: the dressing sits on a native shell that stays drawn.
	Piece->SetBoolField(TEXT("retain_source"), true);
	// That drawn shell also answers the ray-traced shadows and GI, so the pieces build no ray-tracing geometry.
	Piece->SetBoolField(TEXT("untraced"), true);
	return Piece;
}

static TSharedPtr<const FPlacementFit, ESPMode::ThreadSafe> FitPlacement(TConstArrayView<FMember> Members, const FAcDungeonRecipeInputs& Recipe,
	TMap<const FJsonObject*, FSectionsPtr>& OutSections)
{
	const TSharedRef<FPlacementFit, ESPMode::ThreadSafe> Fit = MakeShared<FPlacementFit, ESPMode::ThreadSafe>();
	Fit->MemberRecords.SetNum(Members.Num());
	TArray<TArray<FProcMeshSection>> Courses;
	Courses.SetNum(Members.Num());
	const TArray<FProcMeshSection> Swept = SweepPlacement(Members, Recipe);
	for (int32 Material = 0; Material < Swept.Num(); ++Material)
	{
		TArray<FProcMeshSection> ByMember;
		Partition(Swept[Material], Members, ByMember);
		for (int32 Member = 0; Member < Members.Num(); ++Member)
		{
			Courses[Member].SetNum(Swept.Num());
			Courses[Member][Material] = MoveTemp(ByMember[Member]);
		}
	}
	TSet<FString> Seen;
	for (int32 Member = 0; Member < Members.Num(); ++Member)
	{
		TArray<TSharedPtr<FJsonValue>> Pieces;
		const auto AddPiece = [&Pieces, &Fit, &OutSections](TSharedRef<FJsonObject> Piece, TArray<FProcMeshSection>&& Levels)
		{
			const FSectionsPtr Built = MakeShared<const TArray<FProcMeshSection>, ESPMode::ThreadSafe>(MoveTemp(Levels));
			OutSections.Add(&Piece.Get(), Built);
			Fit->Sections.Add(&Piece.Get(), Built);
			Pieces.Add(MakeShared<FJsonValueObject>(Piece));
		};
		for (int32 Material = 0; Material < Courses[Member].Num(); ++Material)
		{
			FProcMeshSection& Section = Courses[Member][Material];
			if (Section.ProcIndexBuffer.IsEmpty() || !Recipe.StripMaterials.IsValidIndex(Material)) { continue; }
			AddPiece(MakePiece(FString::Printf(TEXT("courses_%d"), Material), Recipe.StripMaterials[Material]), {MoveTemp(Section)});
		}
		TArray<int32> BackingSlots;
		TArray<TArray<FProcMeshSection>> Floor = FillMember(Members[Member], Recipe, Seen, BackingSlots);
		const int32 Materials = Floor.IsEmpty() ? 0 : Floor[0].Num();
		for (int32 Material = 0; Material < Materials && Recipe.FloorMaterials.IsValidIndex(Material); ++Material)
		{
			// Every level down to the first the clip left empty: a piece's levels must all have triangles.
			TArray<FProcMeshSection> Levels;
			for (TArray<FProcMeshSection>& Level : Floor)
			{
				if (!Level.IsValidIndex(Material) || Level[Material].ProcIndexBuffer.IsEmpty()) { break; }
				Levels.Add(MoveTemp(Level[Material]));
			}
			if (Levels.IsEmpty()) { continue; }
			const TSharedRef<FJsonObject> Piece = MakePiece(FString::Printf(TEXT("floor_%d"), Material), Recipe.FloorMaterials[Material]);
			TArray<TSharedPtr<FJsonValue>> Swaps;
			for (int32 Level = 1; Level < Levels.Num(); ++Level) { Swaps.Add(MakeShared<FJsonValueNumber>(Recipe.FloorSwaps[Level - 1])); }
			Piece->SetArrayField(TEXT("swaps_cm"), Swaps);
			AddPiece(Piece, MoveTemp(Levels));
		}
		// Every member is bound, pieces or none: the placement is this recipe's, so the older sweep must not
		// host its courses on a member that got no share of them.
		const TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
		Record->SetArrayField(TEXT("pieces"), Pieces);
		TArray<TSharedPtr<FJsonValue>> Backing;
		for (const int32 Slot : BackingSlots) { Backing.Add(MakeShared<FJsonValueNumber>(Slot)); }
		Record->SetArrayField(TEXT("backing_slots"), Backing);
		Fit->MemberRecords[Member] = Record;
	}
	return Fit;
}

AcDungeonGeneration::FGeneratedBlock GenerateBlock(const AcDungeonGeneration::FBlockSnapshot& Block, const FAcDungeonRecipeInputs& Recipe,
	FSession* Session)
{
	AcDungeonGeneration::FGeneratedBlock Result;
	// Placements in the order their first cell appears in the file.
	TArray<FString> Order;
	TMap<FString, TArray<FMember>> Placements;
	for (const TPair<uint32, FAcEnvCell>& Pair : Block.Cells)
	{
		const FString Key = PlacementKey(Pair.Value);
		TArray<FMember>* Members = Placements.Find(Key);
		if (!Members)
		{
			Order.Add(Key);
			Members = &Placements.Add(Key);
		}
		FMember& Member = Members->AddDefaulted_GetRef();
		Member.FullCellId = Pair.Key;
		Member.Cell = &Pair.Value;
	}
	// Key every dressed placement, fit the distinct keys the session lacks in parallel, then bind in file order.
	TArray<TArray<FMember>*> Jobs;
	TArray<FSHAHash> Keys;
	for (const FString& Key : Order)
	{
		TArray<FMember>& Members = Placements[Key];
		if (!Members.ContainsByPredicate([&Recipe](const FMember& Member) { return Dresses(*Member.Cell, Recipe); })) { continue; }
		for (FMember& Member : Members)
		{
			Member.Features = Block.Features(*Member.Cell);
			Member.Key = AcDungeonFeatures::Key(*Member.Cell);
		}
		// The same structures with the same finishes fit the same, wherever and in whatever file order they appear.
		Members.Sort([](const FMember& A, const FMember& B)
		{
			return A.Cell->ShapeKey != B.Cell->ShapeKey ? A.Cell->ShapeKey < B.Cell->ShapeKey : A.FullCellId < B.FullCellId;
		});
		AcDungeonGeneration::FKeyWriter Writer;
		Writer.Word(Members.Num());
		for (const FMember& Member : Members)
		{
			Writer.Bytes(Member.Key.Hash, sizeof(Member.Key.Hash));
			Writer.Word(Member.Cell->Surfaces.Num());
			for (const uint32 Surface : Member.Cell->Surfaces) { Writer.Word(Surface); }
		}
		Keys.Add(Writer.Finish());
		Jobs.Add(&Members);
	}
	FSession Local;
	// The geometry of the placements fitted here; the session's fits only point at it.
	TArray<TMap<const FJsonObject*, FSectionsPtr>> Fitted;
	Fitted.SetNum(Jobs.Num());
	const TArray<TSharedPtr<const FPlacementFit, ESPMode::ThreadSafe>> Fits = AcDungeonGeneration::FitDistinct(Session ? *Session : Local, Keys,
		[&Jobs, &Recipe, &Fitted](int32 Job) { return FitPlacement(*Jobs[Job], Recipe, Fitted[Job]); });
	TMap<const FJsonObject*, int32> RecordIndex;
	for (int32 Job = 0; Job < Jobs.Num(); ++Job)
	{
		const TArray<FMember>& Members = *Jobs[Job];
		const TSharedPtr<const FPlacementFit, ESPMode::ThreadSafe>& Fit = Fits[Job];
		for (int32 Member = 0; Member < Members.Num(); ++Member)
		{
			const TSharedPtr<FJsonObject>& Record = Fit->MemberRecords[Member];
			if (!Record) { continue; }
			int32* Index = RecordIndex.Find(Record.Get());
			if (!Index)
			{
				Index = &RecordIndex.Add(Record.Get(), Result.Records.Add(Record));
				for (const TSharedPtr<FJsonValue>& Piece : Record->GetArrayField(TEXT("pieces")))
				{
					// A record another block bound and the service already built needs none (its geometry is freed).
					const TWeakPtr<const TArray<FProcMeshSection>, ESPMode::ThreadSafe>* Levels = Fit->Sections.Find(Piece->AsObject().Get());
					if (const FSectionsPtr Pinned = Levels ? Levels->Pin() : nullptr) { Result.Sections.Add(Piece->AsObject().Get(), Pinned); }
				}
			}
			Result.Cells.Add({Members[Member].FullCellId, *Index, {}});
		}
	}
	return Result;
}
}

FAcDungeonRecipeFamily::FAcDungeonRecipeFamily(const FSoftObjectPath& InRecipe)
	: RecipePath(InRecipe)
{
	LogName = RecipePath.GetAssetName();
	LogName.RemoveFromStart(TEXT("DA_"));
	Session = MakeShared<AcDungeonRecipeGenerator::FSession, ESPMode::ThreadSafe>();
}

FAcDungeonRecipeFamily::~FAcDungeonRecipeFamily()
{
	WaitForSnapshot();
}

void FAcDungeonRecipeFamily::WaitForSnapshot()
{
	if (SnapshotTask.IsValid())
	{
		SnapshotTask.Wait();
		SnapshotTask = {};
	}
}

#if WITH_EDITOR
static bool IsAnyArtCompiling(const UAcDungeonRecipe& Recipe)
{
	for (const FSoftObjectPath& Path : Recipe.ArtPaths())
	{
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Path.ResolveObject()); Mesh && Mesh->IsCompiling())
		{
			return true;
		}
	}
	return false;
}
#endif

bool FAcDungeonRecipeFamily::HasSettled()
{
	if (bSettled) { return true; }
	// The recipe asset first, then the art it names; both through the async admission.
	if (!RecipeLoad)
	{
		RecipeLoad = MakeUnique<FAcPresentationAssetLoad>();
		RecipeLoad->Request({RecipePath});
	}
	if (!RecipeLoad->IsComplete()) { return false; }
	const UAcDungeonRecipe* Recipe = Cast<UAcDungeonRecipe>(RecipePath.ResolveObject());
	if (!Recipe)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: no recipe at %s; its cells stay native"), *LogName, *RecipePath.ToString());
		bSettled = true;
		return true;
	}
	if (!ArtLoad)
	{
		ArtLoad = MakeUnique<FAcPresentationAssetLoad>();
		ArtLoad->Request(Recipe->ArtPaths());
	}
	if (!ArtLoad->IsComplete()) { return false; }
#if WITH_EDITOR
	// The editor compiles a freshly loaded mesh asynchronously, and the snapshot reads its render data and materials on a
	// worker: wait for those meshes rather than race their build (#8654). A cooked game never compiles meshes.
	if (!SnapshotTask.IsValid() && IsAnyArtCompiling(*Recipe)) { return false; }
#endif
	// The snapshot only reads the recipe and its loaded art, which both loads keep resident until it is done.
	if (!SnapshotTask.IsValid())
	{
		SnapshotTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Recipe, Art = Recipe->FindArt()]()
		{
			FString Error;
			TSharedPtr<const FAcDungeonRecipeInputs, ESPMode::ThreadSafe> Snapshot = Recipe->Snapshot(Art, Error);
			return FSnapshotResult(MoveTemp(Snapshot), MoveTemp(Error));
		});
	}
	if (!SnapshotTask.IsCompleted()) { return false; }
	FSnapshotResult Result = MoveTemp(SnapshotTask.GetResult());
	SnapshotTask = {};
	Inputs = MoveTemp(Result.Key);
	if (!Inputs)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: %s; its cells stay native"), *LogName, *Result.Value);
	}
	bSettled = true;
	return true;
}

IAcDungeonGenerationFamily::FJob FAcDungeonRecipeFamily::MakeJob(
	const TSharedRef<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>& Block)
{
	if (!Inputs || !AcDungeonRecipeGenerator::HasSeed(*Block, *Inputs)) { return {}; }
	return [Block, Recipe = Inputs, Fits = Session]()
	{
		return AcDungeonRecipeGenerator::GenerateBlock(*Block, *Recipe, Fits.Get());
	};
}

void FAcDungeonRecipeFamily::Dress(UAcDungeonGenerationService& Service, UStaticMeshComponent& Shell, const FAcEnvCell& Cell,
	uint32 FullCellId, int32 Record, const TMap<FName, int32>& Slots, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (!Inputs || Inputs->SkipShellTags.ContainsByPredicate([&Shell](FName Tag) { return Shell.ComponentHasTag(Tag); })) { return; }
	// A record with no pieces (its floor laid by another cell of the tile) attaches nothing: back its floor now.
	const FJsonObject* Specification = Service.FindRecord(Record);
	if (Specification && Specification->GetArrayField(TEXT("pieces")).IsEmpty())
	{
		ApplyBacking(Shell, *Specification, Slots);
		return;
	}
	for (auto It = ShellSlots.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) { It.RemoveCurrent(); }
	}
	ShellSlots.Add(&Shell, Slots);
	Service.Request(Shell, Record);
}

void FAcDungeonRecipeFamily::ApplyBacking(UStaticMeshComponent& Shell, const FJsonObject& Record, const TMap<FName, int32>& Slots) const
{
	UMaterialInterface* Backing = Inputs && !Inputs->FloorBacking.IsEmpty()
		? AcTownDecorationAssets::Resolve<UMaterialInterface>(Inputs->FloorBacking) : nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Surfaces = nullptr;
	if (!Backing || !Record.TryGetArrayField(TEXT("backing_slots"), Surfaces)) { return; }
	for (const TSharedPtr<FJsonValue>& Surface : *Surfaces)
	{
		for (const TPair<FName, int32>& Slot : Slots)
		{
			if (Slot.Value != static_cast<int32>(Surface->AsNumber())) { continue; }
			const int32 MaterialIndex = Shell.GetMaterialIndex(Slot.Key);
			if (MaterialIndex != INDEX_NONE) { UAcHoltburgPresentationComponent::AddSurface(Shell, MaterialIndex, Backing); }
		}
	}
}

FName FAcDungeonRecipeFamily::GetPieceTag() const
{
	return TEXT("MattekarDungeonRecipe");
}

FName FAcDungeonRecipeFamily::GetBindingTag(const FJsonObject& Record, int32 Index) const
{
	return FName(*(TEXT("MattekarDungeonRecipe.") + LogName));
}

void FAcDungeonRecipeFamily::OnAttached(UStaticMeshComponent& Shell, const FJsonObject& Record, const TArray<UStaticMeshComponent*>& Pieces)
{
	// The dressed floor's native slot takes the backing finish under the donor, once the donor is there.
	if (const TMap<FName, int32>* Slots = ShellSlots.Find(&Shell)) { ApplyBacking(Shell, Record, *Slots); }
}

void FAcDungeonRecipeFamily::Reload()
{
	WaitForSnapshot();
	// HasSettled reads the recipe again, as it now is (an unsaved edit included), and loads any art it newly names.
	Inputs.Reset();
	Session = MakeShared<AcDungeonRecipeGenerator::FSession, ESPMode::ThreadSafe>();
	ShellSlots.Reset();
	RecipeLoad.Reset();
	ArtLoad.Reset();
	bSettled = false;
}

void FAcDungeonRecipeFamily::ForgetFits()
{
	if (Session) { Session = MakeShared<AcDungeonRecipeGenerator::FSession, ESPMode::ThreadSafe>(); }
}

void FAcDungeonRecipeFamily::Reset()
{
	WaitForSnapshot();
	Inputs.Reset();
	Session.Reset();
	ShellSlots.Reset();
	RecipeLoad.Reset();
	ArtLoad.Reset();
	bSettled = true;
}
