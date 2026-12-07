#include "AcDungeonSweepBuilder.h"

#include "Engine/StaticMesh.h"
#include "Math/RandomStream.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"

// The canonical wall face is UE x = -500 (the modules' frame); a point's depth is its distance off it.
static constexpr float AcSweepWallCm = 500.0f;
// Stone blocks in one course sit at one height; a gap this large between block centres starts a course.
static constexpr float AcSweepCourseGapCm = 5.0f;
// Welding tolerance when finding a block's connected geometry (cm).
static constexpr float AcSweepWeldCm = 0.01f;

bool AcDungeonSweep::ReadStrip(const UStaticMesh& Mesh, TArray<FStripSourceSection>& OutSections)
{
	OutSections.Reset();
	const FStaticMeshRenderData* RenderData = Mesh.GetRenderData();
	if (!RenderData || RenderData->LODResources.IsEmpty())
	{
		return false;
	}
	const FStaticMeshLODResources& Lod = RenderData->LODResources[0];
	const FPositionVertexBuffer& PositionBuffer = Lod.VertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& VertexBuffer = Lod.VertexBuffers.StaticMeshVertexBuffer;
	const FColorVertexBuffer& ColorBuffer = Lod.VertexBuffers.ColorVertexBuffer;
	if (!PositionBuffer.GetVertexData() || !VertexBuffer.GetTangentData() || !VertexBuffer.GetTexCoordData())
	{
		return false; // the strip was not imported with CPU access
	}
	TArray<uint32> Indices;
	Lod.IndexBuffer.GetCopy(Indices);
	const bool bHasColors = ColorBuffer.GetNumVertices() == PositionBuffer.GetNumVertices() && ColorBuffer.GetVertexData();
	const TArray<FStaticMaterial>& Materials = Mesh.GetStaticMaterials();
	for (const FStaticMeshSection& Section : Lod.Sections)
	{
		FStripSourceSection& Out = OutSections.AddDefaulted_GetRef();
		Out.MaterialIndex = Section.MaterialIndex;
		Out.bBedding = Materials.IsValidIndex(Section.MaterialIndex) &&
			Materials[Section.MaterialIndex].MaterialSlotName.ToString().Contains(TEXT("Bedding"));
		TMap<uint32, uint32> Local;
		for (uint32 Corner = 0; Corner < Section.NumTriangles * 3; ++Corner)
		{
			const uint32 Global = Indices[Section.FirstIndex + Corner];
			uint32* Existing = Local.Find(Global);
			if (!Existing)
			{
				Existing = &Local.Add(Global, static_cast<uint32>(Out.Positions.Num()));
				Out.Positions.Add(PositionBuffer.VertexPosition(Global));
				Out.Uvs.Add(VertexBuffer.GetVertexUV(Global, 0));
				Out.Colors.Add(bHasColors ? ColorBuffer.VertexColor(Global) : FColor::White);
			}
			Out.Indices.Add(*Existing);
		}
	}
	return !OutSections.IsEmpty();
}

namespace
{
	/** Union-find over a section's points, welded by position, joined through its triangles. */
	struct FAcSweepComponents
	{
		TArray<int32> Parent;

		explicit FAcSweepComponents(int32 Count)
		{
			Parent.SetNumUninitialized(Count);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Parent[Index] = Index;
			}
		}

		int32 Find(int32 Index)
		{
			while (Parent[Index] != Index)
			{
				Parent[Index] = Parent[Parent[Index]];
				Index = Parent[Index];
			}
			return Index;
		}

		void Join(int32 First, int32 Second)
		{
			Parent[Find(First)] = Find(Second);
		}
	};

	struct FAcSweepBlock
	{
		float Low = TNumericLimits<float>::Max();
		float High = TNumericLimits<float>::Lowest();
		float Bottom = TNumericLimits<float>::Max();
		float Top = TNumericLimits<float>::Lowest();
		int32 Flags = 0;
	};
}

bool AcDungeonSweep::AnalyzeStrip(TConstArrayView<FStripSourceSection> Source, FStrip& OutStrip)
{
	OutStrip = FStrip();
	float BeddingEnd = 0.0f;
	bool bHasBedding = false;
	// Per section: each point's block, and every stone block across sections for course grouping.
	TArray<TArray<int32>> PointBlocks;
	TArray<FAcSweepBlock> Blocks;
	TArray<bool> BlockIsBedding;
	for (const FStripSourceSection& Section : Source)
	{
		FAcSweepComponents Components(Section.Positions.Num());
		TMap<FIntVector, int32> Welded;
		for (int32 Point = 0; Point < Section.Positions.Num(); ++Point)
		{
			const FVector3f& Position = Section.Positions[Point];
			const FIntVector Key(FMath::RoundToInt(Position.X / AcSweepWeldCm), FMath::RoundToInt(Position.Y / AcSweepWeldCm),
				FMath::RoundToInt(Position.Z / AcSweepWeldCm));
			if (const int32* Twin = Welded.Find(Key))
			{
				Components.Join(Point, *Twin);
			}
			else
			{
				Welded.Add(Key, Point);
			}
		}
		for (int32 Corner = 0; Corner + 2 < Section.Indices.Num(); Corner += 3)
		{
			Components.Join(static_cast<int32>(Section.Indices[Corner]), static_cast<int32>(Section.Indices[Corner + 1]));
			Components.Join(static_cast<int32>(Section.Indices[Corner]), static_cast<int32>(Section.Indices[Corner + 2]));
		}
		TMap<int32, int32> BlockOfRoot;
		TArray<int32>& Owners = PointBlocks.AddDefaulted_GetRef();
		Owners.SetNumUninitialized(Section.Positions.Num());
		for (int32 Point = 0; Point < Section.Positions.Num(); ++Point)
		{
			const int32 Root = Components.Find(Point);
			int32* Block = BlockOfRoot.Find(Root);
			if (!Block)
			{
				Block = &BlockOfRoot.Add(Root, Blocks.Num());
				Blocks.AddDefaulted();
				BlockIsBedding.Add(Section.bBedding);
			}
			FAcSweepBlock& Span = Blocks[*Block];
			const FVector3f& Position = Section.Positions[Point];
			Span.Low = FMath::Min(Span.Low, Position.Y);
			Span.High = FMath::Max(Span.High, Position.Y);
			Span.Bottom = FMath::Min(Span.Bottom, Position.Z);
			Span.Top = FMath::Max(Span.Top, Position.Z);
			Owners[Point] = *Block;
			if (Section.bBedding)
			{
				bHasBedding = true;
				BeddingEnd = FMath::Max(BeddingEnd, Position.Y);
			}
			OutStrip.MaximumDepth = FMath::Max(OutStrip.MaximumDepth, Position.X + AcSweepWallCm);
			OutStrip.Top = FMath::Max(OutStrip.Top, Position.Z);
		}
	}
	if (!bHasBedding || BeddingEnd <= 1.0f)
	{
		return false;
	}
	OutStrip.Length = BeddingEnd;
	// Courses: stone blocks grouped by their centre height. A course's lowest and highest blocks
	// along the wall open and close it; the bedding is one piece that both opens and closes.
	TArray<int32> Stones;
	for (int32 Block = 0; Block < Blocks.Num(); ++Block)
	{
		if (BlockIsBedding[Block])
		{
			Blocks[Block].Flags = FirstBlock | LastBlock;
		}
		else
		{
			Stones.Add(Block);
		}
	}
	auto Centre = [&Blocks](int32 Block) { return (Blocks[Block].Bottom + Blocks[Block].Top) * 0.5f; };
	Stones.Sort([&Centre](int32 First, int32 Second) { return Centre(First) < Centre(Second); });
	for (int32 Begin = 0; Begin < Stones.Num();)
	{
		int32 End = Begin + 1;
		while (End < Stones.Num() && Centre(Stones[End]) - Centre(Stones[End - 1]) < AcSweepCourseGapCm)
		{
			++End;
		}
		int32 Opening = Stones[Begin];
		int32 Closing = Stones[Begin];
		for (int32 Index = Begin; Index < End; ++Index)
		{
			Opening = Blocks[Stones[Index]].Low < Blocks[Opening].Low ? Stones[Index] : Opening;
			Closing = Blocks[Stones[Index]].High > Blocks[Closing].High ? Stones[Index] : Closing;
		}
		Blocks[Opening].Flags |= FirstBlock;
		Blocks[Closing].Flags |= LastBlock;
		Begin = End;
	}
	for (int32 SectionIndex = 0; SectionIndex < Source.Num(); ++SectionIndex)
	{
		const FStripSourceSection& In = Source[SectionIndex];
		FStripSection& Out = OutStrip.Sections.AddDefaulted_GetRef();
		Out.MaterialIndex = In.MaterialIndex;
		Out.Uvs = In.Uvs;
		Out.Colors = In.Colors;
		Out.Indices = In.Indices;
		Out.Points.Reserve(In.Positions.Num());
		Out.Blocks.Reserve(In.Positions.Num());
		for (int32 Point = 0; Point < In.Positions.Num(); ++Point)
		{
			const FVector3f& Position = In.Positions[Point];
			const FAcSweepBlock& Span = Blocks[PointBlocks[SectionIndex][Point]];
			Out.Points.Add(FVector3f(Position.X + AcSweepWallCm, Position.Y, Position.Z));
			Out.Blocks.Add(FVector3f(Span.Low, Span.High, static_cast<float>(Span.Flags)));
		}
	}
	return true;
}

float AcDungeonSweep::Reach(const FAcSweepEnd& End, const FVector2f& Inward, const FVector2f& Out, float Depth,
	float Height, float Lean)
{
	if (!End.bCorner)
	{
		return 0.0f;
	}
	// The neighbour's inward normal in UE (AC y mirrored), against this run's inward and out directions.
	const FVector2f Other(End.OtherInward.X, -End.OtherInward.Y);
	const float NormalOut = FVector2f::DotProduct(Other, Out);
	if (FMath::IsNearlyZero(NormalOut))
	{
		return 0.0f;
	}
	// The mitre is where the two dressed faces meet; each face is sheared by its own wall's lean.
	const float OffsetSelf = Depth + Lean * Height;
	const float OffsetOther = Depth + End.OtherLean * Height;
	return (OffsetOther - OffsetSelf * FVector2f::DotProduct(Other, Inward)) / NormalOut;
}

void AcDungeonSweep::SweepVariant(const FAcSweepVariant& Variant, TConstArrayView<bool> StyledSlots,
	TConstArrayView<FStrip> Strips, int32 MaterialCount, uint32 Seed, TArray<FProcMeshSection>& OutSections)
{
	OutSections.Reset();
	OutSections.SetNum(MaterialCount);
	if (Strips.IsEmpty())
	{
		return;
	}
	for (int32 RunIndex = 0; RunIndex < Variant.Runs.Num(); ++RunIndex)
	{
		const FAcSweepRun& Run = Variant.Runs[RunIndex];
		if (!StyledSlots.IsValidIndex(Run.Slot) || !StyledSlots[Run.Slot])
		{
			continue;
		}
		// Cell-local AC metres -> UE local centimetres (y mirrored).
		const FVector2f Start(Run.A.X * 100.0f, -Run.A.Y * 100.0f);
		const FVector2f Finish(Run.B.X * 100.0f, -Run.B.Y * 100.0f);
		const float Length = FVector2f::Distance(Start, Finish);
		if (Length < 1.0f)
		{
			continue;
		}
		const FVector2f Along = (Finish - Start) / Length;
		const FVector2f Inward(Run.Inward.X, -Run.Inward.Y);
		const FVector2f Outs[2] = {-Along, Along};
		float MaximumDepth = 0.0f;
		float Top = 0.0f;
		for (const FStrip& Strip : Strips)
		{
			MaximumDepth = FMath::Max(MaximumDepth, Strip.MaximumDepth);
			Top = FMath::Max(Top, Strip.Top);
		}
		// How far each end reaches past the run at most (an outside corner), so the strips cover it.
		float Reaches[2] = {0.0f, 0.0f};
		for (int32 EndIndex = 0; EndIndex < 2; ++EndIndex)
		{
			for (const float Depth : {0.0f, MaximumDepth})
			{
				for (const float Height : {0.0f, Top})
				{
					Reaches[EndIndex] = FMath::Max(Reaches[EndIndex],
						Reach(Run.Ends[EndIndex], Inward, Outs[EndIndex], Depth, Height, Run.Lean));
				}
			}
		}
		const float First = -Reaches[0];
		const float Span = Length + Reaches[1] - First;
		// Strips by the run's seed until the span is covered, then the set scaled to fit it exactly.
		FRandomStream Random(static_cast<int32>(Seed ^ (static_cast<uint32>(RunIndex + 1) * 2654435761u)));
		TArray<int32, TInlineAllocator<16>> Chosen;
		float Total = 0.0f;
		while (Total < Span)
		{
			const int32 Strip = Random.RandRange(0, Strips.Num() - 1);
			Chosen.Add(Strip);
			Total += Strips[Strip].Length;
		}
		const float LastLength = Strips[Chosen.Last()].Length;
		if (Chosen.Num() > 1 && Total - Span > Span - (Total - LastLength))
		{
			Chosen.Pop();
			Total -= LastLength;
		}
		const float Scale = Span / Total;
		const FVector3f Along3(Along.X, Along.Y, 0.0f);
		const FVector3f Inward3(Inward.X, Inward.Y, 0.0f);
		const FVector3f Origin(Start.X, Start.Y, 0.0f);
		float Offset = 0.0f;
		for (int32 Piece = 0; Piece < Chosen.Num(); ++Piece)
		{
			const FStrip& Strip = Strips[Chosen[Piece]];
			const bool bFirstPiece = Piece == 0;
			const bool bLastPiece = Piece == Chosen.Num() - 1;
			for (const FStripSection& Source : Strip.Sections)
			{
				if (!OutSections.IsValidIndex(Source.MaterialIndex))
				{
					continue;
				}
				FProcMeshSection& Target = OutSections[Source.MaterialIndex];
				const uint32 Base = static_cast<uint32>(Target.ProcVertexBuffer.Num());
				for (int32 Point = 0; Point < Source.Points.Num(); ++Point)
				{
					const FVector3f& Local = Source.Points[Point];
					const FVector3f& Block = Source.Blocks[Point];
					const int32 Flags = FMath::RoundToInt(Block.Z);
					const float Low = First + (Offset + Block.X) * Scale;
					const float High = First + (Offset + Block.Y) * Scale;
					float AlongCm = First + (Offset + Local.Y) * Scale;
					// A course's opening and closing blocks are re-fitted to the run's ends: mitred at a
					// corner, square elsewhere, their stagger taken out either way.
					const float NewLow = bFirstPiece && (Flags & FirstBlock)
						? -Reach(Run.Ends[0], Inward, Outs[0], Local.X, Local.Z, Run.Lean) : Low;
					const float NewHigh = bLastPiece && (Flags & LastBlock)
						? Length + Reach(Run.Ends[1], Inward, Outs[1], Local.X, Local.Z, Run.Lean) : High;
					if (High - Low > KINDA_SMALL_NUMBER)
					{
						AlongCm = NewLow + (AlongCm - Low) / (High - Low) * (NewHigh - NewLow);
					}
					const float Depth = Local.X + Run.Lean * Local.Z;
					FProcMeshVertex& Out = Target.ProcVertexBuffer.AddDefaulted_GetRef();
					Out.Position = FVector(Origin + Inward3 * Depth + Along3 * AlongCm + FVector3f(0.0f, 0.0f, Local.Z));
					Out.Normal = FVector::ZeroVector;
					Out.Tangent = FProcMeshTangent(FVector(Along3), false);
					Out.Color = Source.Colors[Point];
					Out.UV0 = FVector2D(Source.Uvs[Point]);
				}
				for (const uint32 Index : Source.Indices)
				{
					Target.ProcIndexBuffer.Add(Base + Index);
				}
			}
			Offset += Strip.Length;
		}
	}
	// Smooth area-weighted normals over the deformed geometry (UE's front face: (C - A) x (B - A)).
	for (FProcMeshSection& Section : OutSections)
	{
		TArray<FProcMeshVertex>& Vertices = Section.ProcVertexBuffer;
		for (int32 Corner = 0; Corner + 2 < Section.ProcIndexBuffer.Num(); Corner += 3)
		{
			const uint32 A = Section.ProcIndexBuffer[Corner];
			const uint32 B = Section.ProcIndexBuffer[Corner + 1];
			const uint32 C = Section.ProcIndexBuffer[Corner + 2];
			const FVector Face = FVector::CrossProduct(Vertices[C].Position - Vertices[A].Position,
				Vertices[B].Position - Vertices[A].Position);
			Vertices[A].Normal += Face;
			Vertices[B].Normal += Face;
			Vertices[C].Normal += Face;
		}
		FBox Bounds(ForceInit);
		for (FProcMeshVertex& Vertex : Vertices)
		{
			Vertex.Normal = Vertex.Normal.GetSafeNormal();
			Bounds += Vertex.Position;
		}
		Section.SectionLocalBox = Bounds;
		Section.bEnableCollision = false;
	}
}
