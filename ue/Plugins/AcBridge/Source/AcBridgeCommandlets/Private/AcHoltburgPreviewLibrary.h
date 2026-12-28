#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "AcHoltburgPreviewLibrary.generated.h"

/**
 * What a material's VertexColor reads from an authored mesh's vertex RGB (#4143). Alpha reaches it
 * unchanged either way.
 */
UENUM(BlueprintType)
enum class EAcPreviewVertexColorEncoding : uint8
{
	/** The authored values, as a glTF or FBX import delivers them, so an audition shows what its glTF promotion ships. */
	Authored,
	/**
	 * The values sRGB-encoded (0.5 reads 0.737), as the engine's build encodes raw mesh-description
	 * colours. Only for the importers and auditions tuned through it, so they rebuild byte-identical.
	 */
	LegacySrgb,
};

/** One authored level of a transient audition mesh (UAcHoltburgPreviewLibrary::CreatePreviewMeshLods). */
USTRUCT(BlueprintType)
struct FAcPreviewMeshLod
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	TArray<FVector> Vertices;

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	TArray<int32> Triangles;

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	TArray<FLinearColor> Colors;

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	TArray<FVector2D> UVs;

	/** Fitted blossom LODs keep the normals and the host bough's pivot (metres) and phase (turns). */
	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	TArray<FVector> Normals;

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	TArray<FVector4> PivotPhase;

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	TArray<float> Opening;

	/** The screen size at which this level takes over: 1 for the first, then strictly decreasing. */
	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	float ScreenSize = 1.0f;
};

USTRUCT(BlueprintType)
struct FAcBlossomShoot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	FVector Centre = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	FVector Pivot = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	float Phase = 0.0f;

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	float Weight = 0.0f;

	UPROPERTY(BlueprintReadWrite, Category = "Mattekar|Art Preview")
	float Opening = 0.0f;
};

/** Holtburg mesh authoring and unsaved auditions in the editor play world. */
UCLASS()
class ACBRIDGECOMMANDLETS_API UAcHoltburgPreviewLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/** Derive a lighter, leafless render mesh from the existing tree's wood. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Import")
	static class UStaticMesh* BuildBareTree(class UStaticMesh* Source, int32 Level, bool bUvLeaves,
		bool bLeafSection, float Thickening, float AttachmentToleranceCm = 8.0f);

	/** Save the apple's fitted crown with its authored LOD chain and petal release points. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
	static class UStaticMesh* BuildAppleBlossom(const TArray<FAcPreviewMeshLod>& Levels,
		const TArray<FAcBlossomShoot>& Shoots, class UMaterialInterface* Material);

	/** A fitting with per-vertex local suspension points (cm) in UV1.xy and UV2.x, and phase in UV2.y. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Import")
	static class UStaticMesh* CreateSuspendedMesh(const FAcPreviewMeshLod& Level,
		class UMaterialInterface* Material, const FString& AssetPath);

    UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Import")
    static class UMaterial* PromoteHoltburgMaterial(class UMaterial* Source, const FString& AssetPath);

    /**
     * Wait for outstanding shader compilation, then report whether every distinct quality level of
     * the material (or instance) on the running platform has a complete shader map with no compile
     * errors. Qualities that share the default resource are checked once, and the active quality
     * setting is left alone. Needs a process that renders. A base pass over D3D12's 64-resource
     * limit fails one lighting-policy permutation with an empty error list; the shader map then
     * lacks that shader type and the affected blocks render the grey default material while other
     * permutations still compile.
     * IsComplete catches exactly that, so the terrain importers can refuse to publish a master
     * that would go grey. Returns one line per incomplete or failed resource; empty means the
     * material is safe to publish. (A plain array return, because the Python binding collapses
     * a bool-plus-out-param signature to None on failure and would hide the reasons.)
     */
    UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Import")
    static TArray<FString> VerifyMaterialShaderMaps(class UMaterialInterface* Material);

	/**
	 * Start compiling every shader the materials need and return at once, so a VerifyMaterialShaderMaps of each
	 * then waits for work that runs side by side instead of one material after another.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Import")
	static void SubmitMaterialShaderMaps(const TArray<class UMaterialInterface*>& Materials);

	/** Single-slot streaming density in cm per UV unit; zero if unavailable. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Art Import")
	static float GetMeshTextureDensity(const class UStaticMesh* Mesh);

	/** Author a single-slot streaming density override without forcing mip residency. Returns zero on invalid input. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Import")
	static float OverrideMeshTextureDensity(class UStaticMesh* Mesh, float DensityCentimeters);

    UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
    static class UProceduralMeshComponent* CreateBuildingDetailPreview(class UStaticMeshComponent* Source);

	/**
	 * A one-slot mesh from authored geometry: an unsaved, fast-built audition mesh, or a saved asset
	 * under an allowed path. Texture streaming reads the slot's UV density, which the fast build never
	 * measures, so an unsaved mesh measures its own from the UVs (#3662). A material that projects its
	 * textures instead of reading the UVs passes ProjectedRepeatCentimeters, the world centimetres one
	 * texture repeat covers; that physical density then overrides the measurement (saved assets too).
	 * 0 measures; a negative or non-finite repeat is refused. VertexColorEncoding says what the
	 * material reads from Colors' RGB; unsaved and saved meshes read the same. An unsaved mesh holds
	 * up to 1,000,000 vertices and 6,000,000 indices, a guard against broken input rather than a
	 * budget. A refusal returns nullptr and raises a script error naming the input or limit (Python
	 * gets a RuntimeError with it, #4528).
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
	static class UStaticMesh* CreateGrassMesh(
		const TArray<FVector>& Vertices, const TArray<int32>& Triangles,
		const TArray<FLinearColor>& Colors, const TArray<FVector2D>& UVs,
		class UMaterialInterface* Material, const FString& AssetPath = TEXT(""),
		float ProjectedRepeatCentimeters = 0.0f,
		EAcPreviewVertexColorEncoding VertexColorEncoding = EAcPreviewVertexColorEncoding::Authored);

	/**
	 * CreateGrassMesh with the payload's own vertex normals (one per vertex), kept as authored: a placed
	 * prop's payload splits its vertices along every UV seam, and normals computed from those split
	 * vertices break at each seam and light every UV island apart (#4194). Saved assets keep them through
	 * their full build and cook (the source model does not recompute normals).
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
	static class UStaticMesh* CreatePropMesh(
		const TArray<FVector>& Vertices, const TArray<int32>& Triangles,
		const TArray<FLinearColor>& Colors, const TArray<FVector2D>& UVs, const TArray<FVector>& Normals,
		class UMaterialInterface* Material, const FString& AssetPath,
		EAcPreviewVertexColorEncoding VertexColorEncoding = EAcPreviewVertexColorEncoding::Authored);

	/**
	 * An unsaved audition mesh with authored levels of detail, all built in one fast build as
	 * CreateGrassMesh builds one. Copying levels onto a fast-built transient afterwards
	 * (StaticMeshEditorSubsystem.SetLodFromStaticMesh) runs the editor's full rebuild, after which
	 * it draws nothing (#3387). Each level holds CreateGrassMesh's transient budget and its own
	 * screen size; an invalid level or ordering is refused as CreateGrassMesh refuses. Texture streaming density
	 * follows CreateGrassMesh: measured across the levels' UVs, or ProjectedRepeatCentimeters, and so
	 * does VertexColorEncoding.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
	static class UStaticMesh* CreatePreviewMeshLods(const TArray<FAcPreviewMeshLod>& Levels,
		class UMaterialInterface* Material, float ProjectedRepeatCentimeters = 0.0f,
		EAcPreviewVertexColorEncoding VertexColorEncoding = EAcPreviewVertexColorEncoding::Authored);

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
	static class ACameraActor* CreateCloseupCamera(class UWorld* World, const FTransform& Transform);

	/** A transient, movable rect light in a PIE world, for auditioning a light a kit would own. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
	static class URectLightComponent* CreatePreviewRectLight(class UWorld* World, const FTransform& Transform);

	/**
	 * A transient, collision-free instanced copy of Mesh at Transforms. ForcedLod -1 picks each
	 * instance's level automatically through AcInstancedLod::NewComponent (matching placed world art:
	 * GPU-scene instanced when ac.Foliage.GpuInstancing is 1, hierarchical when 0); a zero-based
	 * ForcedLod draws exactly that level on a plain instanced component (#4114), with its MinLOD
	 * overridden to that level so the mesh's own MinLOD cannot clamp it coarser. Set bStaticMobility
	 * when the preview never moves after creation and needs static-only rendering features such as
	 * dithered LOD transitions. A level the mesh has not streamed in still draws the finest resident one.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
	static class UInstancedStaticMeshComponent* CreateGrassPreview(
		class UWorld* World, class UStaticMesh* Mesh, const TArray<FTransform>& Transforms,
		bool bReplaceExisting = true, int32 ForcedLod = -1, bool bStaticMobility = false);

	/**
	 * CreateGrassPreview for a copy of an existing placement: the component takes Frame (the source
	 * component's world transform) and Transforms are world-space instances. An instanced component's
	 * Local space is its own frame, not each instance's, so a copy at the world origin shades a material
	 * that reads Local space (the Tomb kit's normals and view vector) differently from its source (#4535).
	 * Never replaces other copies.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
	static class UInstancedStaticMeshComponent* CreatePreviewCopy(
		class UWorld* World, class UStaticMesh* Mesh, const FTransform& Frame, const TArray<FTransform>& Transforms,
		int32 ForcedLod = -1);

	/**
	 * Mirror Source's live custom primitive data onto Target, the presentation copy of it. The
	 * streamer writes runtime values (fixture glow in float 0, interior cell ambient in float 1)
	 * that never reach the serialized defaults Python can see, so an audition copy calls this
	 * when bound and each tick. Returns whether Target changed.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
	static bool CopyCustomPrimitiveData(const class UPrimitiveComponent* Source, class UPrimitiveComponent* Target);

	/** A component's live custom primitive data, which Python cannot otherwise read. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
	static TArray<float> GetCustomPrimitiveData(const class UPrimitiveComponent* Component);

	/** Bind the authored figure to the selected marker's client-owned float/spin cursor. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Art Preview")
	static class UActorComponent* AttachSettlementMarkerMotion(class UStaticMeshComponent* Source,
		class UInstancedStaticMeshComponent* Figure, float AuthoredFootHeightCentimeters);
};
