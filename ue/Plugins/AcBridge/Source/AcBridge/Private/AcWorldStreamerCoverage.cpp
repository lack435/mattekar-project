// UAcWorldStreamer::DescribeEnvCellShell: what a built cell's shell draws now, for ac.DungeonCoverage
// (docs/dungeon-coverage-audit.md). It reads the result of the normal build, so it sees every kit that ran.
#include "AcWorldStreamer.h"

#include "AcAssetLibrary.h"
#include "AcHoltburgPresentationComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstance.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"

// A retail surface counts as covered where an addition lies within this reach in front of it (a floor lining,
// a ceiling's beams, a wall's panelling) or just behind it (a lining laid flush). Rules grow as fits teach them.
static constexpr double CoverReachCm = 40.0;
static constexpr double CoverBehindCm = 5.0;
// A shell triangle is sampled on a grid of about this many square centimetres a point, at most MaxCoverSteps
// to an edge.
static constexpr double CoverSampleCm2 = 20000.0;
static constexpr int32 MaxCoverSteps = 4;
// Upward normals at least this steep are floor, downward ones ceiling, the rest wall.
static constexpr double CoverFloorNormalZ = 0.7;

/** A saved mesh's path; a mesh built at run time (a generated piece) by its tags, else its class. */
static FString DescribeAddition(const UPrimitiveComponent& Component)
{
	if (const UStaticMeshComponent* MeshComponent = Cast<UStaticMeshComponent>(&Component))
	{
		const UStaticMesh* Mesh = MeshComponent->GetStaticMesh();
		if (Mesh && Mesh->IsAsset())
		{
			return Mesh->GetPathName();
		}
	}
	TArray<FString> Tags;
	for (const FName& Tag : Component.ComponentTags)
	{
		if (Tags.Num() == 2) { break; }
		Tags.Add(Tag.ToString());
	}
	return Tags.IsEmpty() ? Component.GetClass()->GetName() : TEXT("generated:") + FString::Join(Tags, TEXT("/"));
}

/** Part of a placed light slot: it or what it hangs from carries the slot tag (a torch, its flame). */
static bool IsLightSlotPart(const USceneComponent& Component)
{
	for (const USceneComponent* Part = &Component; Part; Part = Part->GetAttachParent())
	{
		if (Part->ComponentHasTag(TEXT("MattekarPrefabLightSlot"))) { return true; }
	}
	return false;
}

namespace
{
/** One placement of a visible addition's triangles (three corners each, in the addition's own space). */
struct FCoverPiece
{
	TSharedRef<TArray<FVector>> Corners;
	FTransform Placement;
	FBox Bounds;
	double BehindCm = CoverBehindCm;
};
}

/** LOD0's triangles of a mesh whose CPU copy is present (the editor keeps it; a run-time mesh keeps its own),
 * with each triangle's averaged vertex normal and material index when asked. */
static bool ReadTriangles(const UStaticMesh& Mesh, TArray<FVector>& OutCorners, TArray<FVector>* OutNormals = nullptr,
	TArray<int32>* OutMaterials = nullptr)
{
	const FStaticMeshRenderData* Data = Mesh.GetRenderData();
	if (!Data || Data->LODResources.IsEmpty())
	{
		return false;
	}
	const FStaticMeshLODResources& Lod = Data->LODResources[0];
	const FPositionVertexBuffer& Positions = Lod.VertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& Vertices = Lod.VertexBuffers.StaticMeshVertexBuffer;
	const FIndexArrayView Indices = Lod.IndexBuffer.GetArrayView();
	if (!Positions.GetVertexData() || Indices.Num() < 3 || (OutNormals && !Vertices.GetTangentData()))
	{
		return false;
	}
	for (const FStaticMeshSection& Section : Lod.Sections)
	{
		for (uint32 Triangle = 0; Triangle < Section.NumTriangles; ++Triangle)
		{
			const uint32 First = Section.FirstIndex + Triangle * 3;
			if (First + 2 >= static_cast<uint32>(Indices.Num()))
			{
				return false;
			}
			FVector Normal{FVector::ZeroVector};
			for (uint32 Corner = 0; Corner < 3; ++Corner)
			{
				const uint32 Index = Indices[First + Corner];
				if (Index >= Positions.GetNumVertices())
				{
					return false;
				}
				OutCorners.Add(FVector(Positions.VertexPosition(Index)));
				if (OutNormals)
				{
					Normal += FVector(Vertices.VertexTangentZ(Index));
				}
			}
			if (OutNormals)
			{
				OutNormals->Add(Normal.GetSafeNormal());
			}
			if (OutMaterials)
			{
				OutMaterials->Add(Section.MaterialIndex);
			}
		}
	}
	return true;
}

/** Every visible addition's triangles where they stand, read once per mesh. */
static TArray<FCoverPiece> GatherCoverPieces(TConstArrayView<const UPrimitiveComponent*> Additions, const UStaticMeshComponent& Shell)
{
	TMap<const UObject*, TSharedPtr<TArray<FVector>>> Geometry;
	TArray<FCoverPiece> Pieces;
	const auto Place = [&Pieces](const TSharedRef<TArray<FVector>>& Corners, const FTransform& Placement, double BehindCm = CoverBehindCm)
	{
		if (!Corners->IsEmpty())
		{
			Pieces.Add(FCoverPiece{Corners, Placement, FBox(*Corners).TransformBy(Placement).ExpandBy(1.0), BehindCm});
		}
	};
	for (const UPrimitiveComponent* Addition : Additions)
	{
		if (const UStaticMeshComponent* MeshComponent = Cast<UStaticMeshComponent>(Addition))
		{
			const UStaticMesh* Mesh = MeshComponent->GetStaticMesh();
			if (!Mesh)
			{
				continue;
			}
			TSharedPtr<TArray<FVector>>& Corners = Geometry.FindOrAdd(Mesh);
			if (!Corners)
			{
				Corners = MakeShared<TArray<FVector>>();
				if (!ReadTriangles(*Mesh, *Corners))
				{
					Corners->Reset();
				}
			}
			if (const UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(MeshComponent))
			{
				for (int32 Instance = 0; Instance < Instanced->GetInstanceCount(); ++Instance)
				{
					FTransform Placement;
					if (Instanced->GetInstanceTransform(Instance, Placement, true))
					{
						Place(Corners.ToSharedRef(), Placement);
					}
				}
				continue;
			}
			// This full replacement cuts recesses and lifts the roof up to 49 cm into its own solid.
			// Trace to the actual triangles, only on this shell's fitted piece, including at its openings.
			const bool bExcavated = MeshComponent->GetAttachParent() == &Shell && MeshComponent->ComponentHasTag(TEXT("MattekarEarthTunnelJunction"));
			Place(Corners.ToSharedRef(), MeshComponent->GetComponentTransform(), bExcavated ? 55.0 : CoverBehindCm);
		}
		else if (const UProceduralMeshComponent* Procedural = Cast<UProceduralMeshComponent>(Addition))
		{
			TSharedRef<TArray<FVector>> Corners = MakeShared<TArray<FVector>>();
			UProceduralMeshComponent& Readable = const_cast<UProceduralMeshComponent&>(*Procedural);
			for (int32 SectionIndex = 0; SectionIndex < Readable.GetNumSections(); ++SectionIndex)
			{
				const FProcMeshSection* Section = Readable.GetProcMeshSection(SectionIndex);
				if (!Section || !Section->bSectionVisible)
				{
					continue;
				}
				for (const uint32 Index : Section->ProcIndexBuffer)
				{
					Corners->Add(Section->ProcVertexBuffer.IsValidIndex(Index) ? Section->ProcVertexBuffer[Index].Position : FVector::ZeroVector);
				}
				Corners->SetNum(Corners->Num() / 3 * 3);
			}
			Place(Corners, Procedural->GetComponentTransform());
		}
	}
	return Pieces;
}

/** Whether the world-space segment crosses one of the piece's triangles. */
static bool Crosses(const FCoverPiece& Piece, const FVector& Start, const FVector& End)
{
	if (!FMath::LineBoxIntersection(Piece.Bounds, Start, End, End - Start))
	{
		return false;
	}
	const FVector LocalStart = Piece.Placement.InverseTransformPosition(Start);
	const FVector LocalEnd = Piece.Placement.InverseTransformPosition(End);
	const FVector Low = LocalStart.ComponentMin(LocalEnd) - FVector(0.5);
	const FVector High = LocalStart.ComponentMax(LocalEnd) + FVector(0.5);
	const TArray<FVector>& Corners = *Piece.Corners;
	for (int32 First = 0; First + 2 < Corners.Num(); First += 3)
	{
		const FVector& A = Corners[First];
		const FVector& B = Corners[First + 1];
		const FVector& C = Corners[First + 2];
		if (FMath::Max3(A.X, B.X, C.X) < Low.X || FMath::Min3(A.X, B.X, C.X) > High.X ||
			FMath::Max3(A.Y, B.Y, C.Y) < Low.Y || FMath::Min3(A.Y, B.Y, C.Y) > High.Y ||
			FMath::Max3(A.Z, B.Z, C.Z) < Low.Z || FMath::Min3(A.Z, B.Z, C.Z) > High.Z)
		{
			continue;
		}
		FVector Point;
		FVector Normal;
		if (FMath::SegmentTriangleIntersection(LocalStart, LocalEnd, A, B, C, Point, Normal))
		{
			return true;
		}
	}
	return false;
}

/** The shell's floor, wall and ceiling area and how much of each is restyled (while the shell draws) or covered by a
 * visible addition. A replacement model is an addition like any other, so a role it leaves out reads uncovered. */
static bool MeasureCover(const UStaticMeshComponent& Shell, const TSet<int32>& RestyledMaterials, bool bShellDrawn,
	TConstArrayView<const UPrimitiveComponent*> Additions, FAcEnvCellShellView& OutView)
{
	const UStaticMesh* Mesh = Shell.GetStaticMesh();
	TArray<FVector> Corners;
	TArray<FVector> Normals;
	TArray<int32> Materials;
	if (!Mesh || !ReadTriangles(*Mesh, Corners, &Normals, &Materials))
	{
		return false;
	}
	const TArray<FCoverPiece> Pieces = GatherCoverPieces(Additions, Shell);
	const FTransform& ToWorld = Shell.GetComponentTransform();
	for (int32 Triangle = 0; Triangle < Normals.Num(); ++Triangle)
	{
		const FVector A = ToWorld.TransformPosition(Corners[Triangle * 3]);
		const FVector Edge1 = ToWorld.TransformPosition(Corners[Triangle * 3 + 1]) - A;
		const FVector Edge2 = ToWorld.TransformPosition(Corners[Triangle * 3 + 2]) - A;
		const double AreaCm2 = 0.5 * FVector::CrossProduct(Edge1, Edge2).Size();
		const FVector Normal = ToWorld.TransformVector(Normals[Triangle]).GetSafeNormal();
		if (AreaCm2 < 1.0 || Normal.IsNearlyZero())
		{
			continue;
		}
		FAcEnvCellShellView::FCover& Role = Normal.Z >= CoverFloorNormalZ ? OutView.Floor :
			Normal.Z <= -CoverFloorNormalZ ? OutView.Ceiling : OutView.Wall;
		Role.Area += AreaCm2 / 10000.0;
		if (bShellDrawn && RestyledMaterials.Contains(Materials[Triangle]))
		{
			Role.Covered += AreaCm2 / 10000.0;
			continue;
		}
		// The centroids of an even Steps x Steps split of the triangle, each standing for an equal share.
		const int32 Steps = FMath::Clamp(FMath::CeilToInt32(FMath::Sqrt(AreaCm2 / CoverSampleCm2)), 1, MaxCoverSteps);
		const double Share = AreaCm2 / 10000.0 / (Steps * Steps);
		const auto Sample = [&Role, &Pieces, &A, &Edge1, &Edge2, &Normal, Steps, Share](double U, double V)
		{
			const FVector Point = A + Edge1 * (U / Steps) + Edge2 * (V / Steps);
			const FVector Start = Point + Normal * CoverReachCm;
			for (const FCoverPiece& Piece : Pieces)
			{
				if (Crosses(Piece, Start, Point - Normal * Piece.BehindCm))
				{
					Role.Covered += Share;
					return;
				}
			}
		};
		for (int32 Row = 0; Row < Steps; ++Row)
		{
			for (int32 Column = 0; Row + Column < Steps; ++Column)
			{
				Sample(Row + 1.0 / 3.0, Column + 1.0 / 3.0);
				if (Row + Column + 1 < Steps)
				{
					Sample(Row + 2.0 / 3.0, Column + 2.0 / 3.0);
				}
			}
		}
	}
	return true;
}

bool UAcWorldStreamer::DescribeEnvCellShell(uint32 FullCellId, FAcEnvCellShellView& OutView)
{
	const FAcEnvCell* Cell = EnvCellsByCell.Find(FullCellId);
	AActor* Actor = FindEnvCellShellActor(FullCellId);
	UStaticMeshComponent* Shell = Actor ? Cast<UStaticMeshComponent>(Actor->GetRootComponent()) : nullptr;
	if (!Cell || !Shell || !Assets)
	{
		return false;
	}
	OutView = FAcEnvCellShellView{};
	OutView.bShellDrawn = Shell->IsVisible();
	OutView.bReplaced = UAcHoltburgPresentationComponent::ReplacesSource(*Shell);
	TSet<int32> RestyledMaterials;
	if (const TMap<FName, int32>* Slots = Assets->EnvCellShapeSlots.Find(Cell->ShapeKey))
	{
		for (const TPair<FName, int32>& Slot : *Slots)
		{
			const int32 MaterialIndex = Shell->GetMaterialIndex(Slot.Key);
			if (MaterialIndex == INDEX_NONE || !Cell->Surfaces.IsValidIndex(Slot.Value))
			{
				continue;
			}
			FAcEnvCellShellView::FSlot& Out = OutView.Slots.AddDefaulted_GetRef();
			Out.SurfaceIndex = Slot.Value;
			Out.Surface = Cell->Surfaces[Slot.Value];
			const UMaterialInterface* Material = Shell->GetMaterial(MaterialIndex);
			const UMaterialInterface* Native = Assets->ResolveSurfaceMIC(Out.Surface);
			const UMaterialInstance* Instance = Cast<UMaterialInstance>(Material);
			// A run-time instance names the saved material it derives from.
			const UMaterialInterface* Saved = Material;
			while (Saved && !Saved->IsAsset())
			{
				const UMaterialInstance* Derived = Cast<UMaterialInstance>(Saved);
				Saved = Derived ? Derived->Parent.Get() : nullptr;
			}
			// Native: the cell's own surface instance, a wrapper over it, or any instance of the native surface
			// shaders (the surface tier rebuilds a slot's instance on the current tier's variant).
			Out.bNative = Material == Native || (Instance && Instance->Parent == Native) ||
				(Saved && Assets->SurfaceShaderVariants.ContainsByPredicate([Saved](const TObjectPtr<UMaterialInterface>& Variant)
				{
					return Variant == Saved;
				}));
			Out.Material = Saved ? Saved->GetPathName() : Material ? Material->GetPathName() : FString();
			if (!Out.bNative)
			{
				RestyledMaterials.Add(MaterialIndex);
			}
		}
		OutView.Slots.Sort([](const FAcEnvCellShellView::FSlot& A, const FAcEnvCellShellView::FSlot& B)
		{
			return A.SurfaceIndex < B.SurfaceIndex;
		});
	}
	TInlineComponentArray<UPrimitiveComponent*> Primitives(Actor);
	TArray<const UPrimitiveComponent*> Additions;
	for (const UPrimitiveComponent* Primitive : Primitives)
	{
		if (Primitive != Shell && Primitive->IsVisible())
		{
			const bool bFixture = IsLightSlotPart(*Primitive);
			(bFixture ? OutView.Fixtures : OutView.Pieces).Add(DescribeAddition(*Primitive));
			if (!bFixture)
			{
				Additions.Add(Primitive);
			}
		}
	}
	// A room spanning several cells is often dressed from one of them (a roof cell's ceiling over the cell below), so
	// the pieces of other cells can cover this one's surfaces too. They are not this cell's pieces.
	const auto AddNeighbourPieces = [this, Actor, &Additions](uint32 NeighbourCellId)
	{
		const AActor* Neighbour = FindEnvCellShellActor(NeighbourCellId);
		if (!Neighbour || Neighbour == Actor)
		{
			return;
		}
		TInlineComponentArray<UPrimitiveComponent*> NeighbourPrimitives(Neighbour);
		for (const UPrimitiveComponent* Primitive : NeighbourPrimitives)
		{
			if (Primitive != Neighbour->GetRootComponent() && Primitive->IsVisible() && !IsLightSlotPart(*Primitive))
			{
				Additions.AddUnique(Primitive);
			}
		}
	};
	// The cells this one opens onto.
	for (const FAcEnvCellPortal& Portal : Cell->Portals)
	{
		if (Portal.OtherCell != 0xFFFF)
		{
			AddNeighbourPieces((FullCellId & 0xFFFF0000u) | Portal.OtherCell);
		}
	}
	// The other structures of its tile placement (the same environment in the same frame), which need not open onto
	// it: a window bridge's underside has no portal to the bays that pave its deck. The audit builds the same set.
	TArray<uint32> LandblockCells;
	GetLandblockEnvCellIds(FullCellId >> 16, LandblockCells);
	for (const uint32 Other : LandblockCells)
	{
		const FAcEnvCell* OtherCell = Other != FullCellId ? EnvCellsByCell.Find(Other) : nullptr;
		if (OtherCell && OtherCell->ShapeKey >> 16 == Cell->ShapeKey >> 16 && OtherCell->AcPos.Equals(Cell->AcPos, 0.001) &&
			OtherCell->AcRot.Equals(Cell->AcRot, 0.00001))
		{
			AddNeighbourPieces(Other);
		}
	}
	OutView.bCoverRead = MeasureCover(*Shell, RestyledMaterials, OutView.bShellDrawn, Additions, OutView);
	OutView.Pieces.Sort();
	OutView.Fixtures.Sort();
	TInlineComponentArray<ULightComponent*> Lights(Actor);
	for (const ULightComponent* Light : Lights)
	{
		OutView.Lights += Light->IsVisible() ? 1 : 0;
	}
	return true;
}
