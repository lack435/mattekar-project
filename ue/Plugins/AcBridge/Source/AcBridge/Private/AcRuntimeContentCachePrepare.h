// Off-thread payload preparation for UAcRuntimeContentCacheDomain: the prepared-mesh/texture record
// types and the worker functions that read an archive record and decode it into a resident-ready
// payload under the live prepared-byte budget. These run on the streaming worker threads, so they
// take no UObject/game-thread state -- only the thread-safe archive, cancellation, and budget refs.
// Extends the AcRuntimeContentCachePrivate namespace established by AcRuntimeContentCacheMeshRep.h.
// Pure code motion split out of AcRuntimeContentCacheDomain.cpp -- behavior is unchanged.

#pragma once

#include "CoreMinimal.h"

#include "AcHoltburgDetailMesh.h"         // FRenderData
#include "AcRuntimeContentArchive.h"      // FAcRuntimeContentArchive, EAcRuntimeContentKind
#include "AcRuntimeTexture.h"
#include "AcRuntimeMaterialBinding.h"     // FAcRuntimeMaterialBindingData, FAcRuntimeTextureData
#include "AcRuntimeSkeletalAssembly.h"    // FAcRuntimePaletteIndexMap
#include "AcRuntimeStaticMesh.h"          // FAcRuntimeStaticMeshData

namespace AcRuntimeContentCachePrivate
{
	// Fixed per-object accounting floors added on top of the measured allocation sizes.
	constexpr uint64 MeshObjectChargeBytes = 4096;
	constexpr uint64 MaterialObjectChargeBytes = 2048;
	constexpr uint64 TextureObjectChargeBytes = 2048;

	struct FPreparedMaterial
	{
		FAcRuntimeMaterialBindingData Binding;
		int32 TextureIndex = INDEX_NONE;
		int32 PaletteIndexMap = INDEX_NONE;   // A2b-2b: into FPreparedBoundMesh::IndexMaps, or none
		FAcTextureBorderClamp BorderClamp;
	};

	struct FPreparedBoundMesh
	{
		uint64 Key = 0;
		uint64 ChargeBytes = 0;
		FAcRuntimeStaticMeshData Mesh;
		/** Built from Mesh on the worker (BuildRenderData), whose vertices and indices are then freed. */
		AcHoltburgDetailMesh::FRenderData RenderData;
		TArray<FPreparedMaterial> Materials;
		TArray<FAcRuntimeTextureData> Textures;
		/** Textures in the form the game thread creates them from; preparing them empties Textures of its bytes. */
		TArray<FAcRuntimeTextureUpload> TextureUploads;
		// A2b-2b: per-section palette index buffers (for live recolor), decoded on the worker.
		TArray<FAcRuntimePaletteIndexMap> IndexMaps;
		FString Error;
		uint64 RejectedBudgetBytes = 0;
		/** The preparation-pool bytes this item holds until the game thread has handled it (#4507). */
		uint64 ReservedBytes = 0;
		/** What the item holds with RenderData in place of the vertices and indices ChargeBytes counts; 0 without it. */
		uint64 BuiltBytes = 0;
		/** What the created mesh holds: render data and collision body (FRenderData::GetBytes), and the object. */
		uint64 MeshBytes = 0;
		bool bCancelled = false;
		bool bBudgetRejected = false;
		bool bTextureOnly = false;
		bool bTextureForUI = true;
	};

	enum class EUnsupportedStaticMeshRecord : uint8
	{
		Absent,
		Valid,
		Malformed,
	};

	// The ACUR reason code (datpipe RuntimeContentUnsupportedReason).
	enum class EUnsupportedStaticMeshReason : uint32
	{
		None = 0,
		NoDrawableTriangles = 1,
		MissingCellStructure = 2,
		MalformedSource = 3,
	};

	// Classify the explicit unsupported-source record for a static mesh: Absent (no record),
	// Valid (a well-formed record carrying a human reason in OutReason and its code in
	// OutReasonCode), or Malformed.
	EUnsupportedStaticMeshRecord ReadUnsupportedStaticMesh(
		const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive,
		uint32 SourceId, uint32 Variant, FString& OutReason,
		EUnsupportedStaticMeshReason* OutReasonCode = nullptr);

	// Worker body: read + decode the bound static mesh closure (mesh, per-section materials, textures,
	// palette index maps) for Key into Out, charging against and rejecting past the live PreparedBudget.
	void PrepareBoundMesh(
		const TSharedRef<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive,
		const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Cancellation,
		const TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe>& PreparedBudget,
		uint64 Key, FPreparedBoundMesh& Out);

	// Retail's building pass draws image/clipmap surfaces only. Remove helper sections before
	// raster, camera collision, distance fields and Lumen cards consume the same prepared geometry.
	void ApplyBuildingSurfacePolicy(bool bBuildingSource, FPreparedBoundMesh& Prepared);

	// A glowing surface closed around one of its fixture's own lights (a brazier's flame) stops casting shadows, or it
	// swallows that light (#10022). LightPositions are the fixture's local lights in the mesh's space.
	void ApplyOwnLightShadowPolicy(TConstArrayView<FVector3f> LightPositions, FPreparedBoundMesh& Prepared);

	// Clamp a texture whose every use in this mesh is a masked section with UVs inside the unit
	// square (a cut-out card: a tree slice, a leaf, a sign). Wrapping would let bilinear and
	// anisotropic taps at the quad's edge read the texture's opposite edge, and an opaque border
	// there (a half-tree card's trunk) draws a thin line along the card's outer edge. Tiled
	// cut-outs (fences, grilles: UVs past 1) and every non-masked use keep wrapping.
	void ApplyCutoutTextureAddressing(FPreparedBoundMesh& Prepared);

	// Worker body for a standalone runtime texture (UI icon and the like): a single ACTX record with
	// no ACMB/ACSM closure, delivered as an FPreparedBoundMesh with a null mesh and one texture so the
	// same drain/commit/budget/LRU path serves it.
	void PrepareStandaloneTexture(
		const TSharedRef<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive,
		const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Cancellation,
		const TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe>& PreparedBudget,
		uint64 Key, FPreparedBoundMesh& Out);
}
