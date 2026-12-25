#pragma once
#include "AcHoltburgDetailMesh.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "MeshDescription.h"
#include "StaticMeshResources.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
namespace AcChimneyFlues { struct FFit; }

// Remastered Holtburg building detail: a generated visual mesh (stone relief, thatch, framing,
// trim) that replaces the rendering of a large source shell. The work is split so the expensive
// part never runs on the game thread: Capture copies the shell on the game thread, Generate and
// PrepareMesh are pure and run on a worker, BuildMesh creates the static mesh from the prepared
// render data and Install attaches it.
namespace AcHoltburgBuildings
{
	struct FShellSection
	{
		uint32 Surface = 0;
		int32 Slot = 0;
		uint32 FirstIndex = 0;
		uint32 NumTriangles = 0;
		bool bHasMaterial = false;
	};

	// Game-thread copy of a source shell's LOD0, independent of the asset from then on.
	struct FShell
	{
		const AcChimneyFlues::FFit* Chimney = nullptr;
		FString SourcePath;
		FBoxSphereBounds Bounds{ForceInit};
		TArray<FVector3f> Positions;
		TArray<FVector3f> Normals;
		TArray<FVector3f> Tangents;
		TArray<FVector2f> Uvs;
		TArray<uint32> Indices;
		TArray<FShellSection> Sections;
	};

	// Per-section material parameters, applied at install time over the shell's own materials.
	struct FSectionRecipe
	{
		int32 Role = 0;
		uint32 Surface = 0;
		int32 SourceSlot = INDEX_NONE; // INDEX_NONE: framing section, no source material to copy
		bool bDetailMaterial = false;   // false: the section keeps the shell's material for this slot
		bool bHasSurfaceRepeat = false;
		FLinearColor SurfaceRepeat{FLinearColor::Black};
		float StoneTrim = 0.0f;
	};

	// Worker output: the finished detail geometry plus what Install needs to dress it.
	struct FDetail
	{
		const AcChimneyFlues::FFit* OpenChimney = nullptr;
		FMeshDescription Description; // Generate's geometry; PrepareMesh turns it into RenderData
		AcHoltburgDetailMesh::FRenderData RenderData; // consumed by the one BuildMesh
		TArray<FSectionRecipe> Recipes;
		int32 Triangles = 0;
		double GenerateMs = 0.0;
		double PrepareMs = 0.0;
		FString SkipReason; // non-empty: the shell keeps rendering itself
		bool bSkipIsWarning = false; // a budget or build failure rather than an ineligible shell
	};

	int32 SurfaceRole(uint32 Surface);

	// Smaller shells keep rendering themselves.
	bool IsLargeEnough(const UStaticMesh& Shell);

	// Null when this component gets no Holtburg detail (not a shared building model, wrong rendition,
	// size or CPU access). A shared building model is dressed the same wherever it stands (#7845).
	TSharedPtr<FShell> Capture(const UStaticMeshComponent& Source, uint8 Rendition, uint32 ModelId);

	// Pure: safe on any thread. Never returns null; a rejected shell carries SkipReason.
	TSharedPtr<FDetail> Generate(const FShell& Shell);

	// Any thread, after Generate: the detail's render data, replacing its description. A failed
	// build becomes a warning SkipReason.
	void PrepareMesh(FDetail& Detail);

	// Game thread. Creates the transient static mesh from the prepared render data, consuming it;
	// null on failure or when the detail was skipped or not prepared.
	UStaticMesh* BuildMesh(UObject& Outer, FDetail& Detail);

	// Game thread. Attaches Mesh as the shell's visual, dresses its sections from the recipes and
	// hides the shell's own rendering (collision unchanged). Returns false when Mesh is unusable.
	// DetailMaterial parents the detail sections' MIDs: the building master, or its tier MIC.
	bool Install(UStaticMeshComponent& Source, UStaticMesh& Mesh, const TArray<FSectionRecipe>& Recipes,
		UMaterialInterface& DetailMaterial, const AcChimneyFlues::FFit* OpenChimney = nullptr);
}
