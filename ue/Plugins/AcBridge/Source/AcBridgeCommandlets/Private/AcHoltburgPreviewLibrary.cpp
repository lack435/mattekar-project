#include "AcHoltburgPreviewLibrary.h"
#include "AcInstancedLod.h"
#include "AcMeshTextureDensity.h"
#include "AcSettlementMarkerMotionComponent.h"
#include "AcWorldMaterialWeather.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Kismet/KismetSystemLibrary.h"
#include "UObject/MetaData.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "Misc/CoreMisc.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "MeshUVChannelInfo.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "Util/ColorConstants.h"
#include "Camera/CameraActor.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/RectLightComponent.h"
#include "Engine/RectLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "PhysicsEngine/BodySetup.h"

// The package for a saved asset that is about to be replaced, with any version on disk already
// loaded. A fresh package under a name that exists on disk is not fully loaded, so saving it
// loads the old asset over the replacement and writes that instead (#3433).
static UPackage* CreateLoadedAssetPackage(const FString& AssetPath)
{
	UPackage* Package = CreatePackage(*AssetPath);
	Package->FullyLoad();
	return Package;
}

// An unsaved audition mesh (per level) is a rough target on the way to promotion, not a shipping budget:
// this only refuses input that is plainly broken, such as an unreduced sculpt. The importers hold the
// saved budgets. (The old 20,000 cap, sized for grass clumps, forced larger kit meshes into pieces, #4528.)
static constexpr int32 TransientPreviewMaximumVertices = 1000000;
static constexpr int32 TransientPreviewMaximumIndices = 6000000;
// A saved asset outside the folders with budgets of their own keeps the original default: it ships.
static constexpr int32 SavedPreviewMaximumVertices = 20000;
static constexpr int32 SavedPreviewMaximumIndices = 90000;

// Every refusal names its cause as a script error: editor Python raises it as a RuntimeError carrying
// this message (PyUtil's script exception handler), and elsewhere it logs as one LogScript error, so an
// importer or audition reports which input or limit stopped the mesh (#4528). RaiseScriptError would not
// do: in the editor it reports a user error as a warning, and with no script frame it reports nothing.
static UStaticMesh* RefusePreviewMesh(const FString& Problem)
{
	FScriptExceptionHandler::Get().HandleException(ELogVerbosity::Error, *(TEXT("Preview mesh refused: ") + Problem), TEXT(""));
	return nullptr;
}

// Why this geometry cannot become a preview mesh within the budget, or empty when it can.
static FString PreviewGeometryProblem(const TArray<FVector>& Vertices, const TArray<int32>& Triangles,
	const TArray<FLinearColor>& Colors, const TArray<FVector2D>& UVs, int32 MaximumVertices, int32 MaximumIndices)
{
	if (Vertices.IsEmpty() || Triangles.IsEmpty())
	{
		return TEXT("it has no geometry");
	}
	if (Vertices.Num() > MaximumVertices)
	{
		return FString::Printf(TEXT("%d vertices, past the budget of %d (split it into pieces)"), Vertices.Num(), MaximumVertices);
	}
	if (Triangles.Num() > MaximumIndices)
	{
		return FString::Printf(TEXT("%d indices, past the budget of %d (split it into pieces)"), Triangles.Num(), MaximumIndices);
	}
	if (Triangles.Num() % 3 != 0)
	{
		return FString::Printf(TEXT("%d indices is not a whole number of triangles"), Triangles.Num());
	}
	if (Colors.Num() != Vertices.Num() || UVs.Num() != Vertices.Num())
	{
		return FString::Printf(TEXT("%d colors and %d UVs for %d vertices"), Colors.Num(), UVs.Num(), Vertices.Num());
	}
	return FString();
}

// One level's geometry as a mesh description with normals and tangents; a problem on a NaN position or
// normal, or an index outside the vertices. Normals, when given (one per vertex), are kept as authored and
// only the tangents are computed: a payload splits its vertices along every UV seam, so normals computed
// here break at each seam and light every UV island apart (#4194).
static FString BuildPreviewDescription(const TArray<FVector>& Vertices, const TArray<int32>& Triangles,
	const TArray<FLinearColor>& Colors, const TArray<FVector2D>& UVs, const TArray<FVector>* Normals,
	EAcPreviewVertexColorEncoding VertexColorEncoding, FMeshDescription& OutDescription)
{
	FStaticMeshAttributes Attributes(OutDescription);
	Attributes.Register();
	auto Positions = Attributes.GetVertexPositions();
	auto VertexColors = Attributes.GetVertexInstanceColors();
	auto VertexNormals = Attributes.GetVertexInstanceNormals();
	auto Texcoords = Attributes.GetVertexInstanceUVs();
	Texcoords.SetNumChannels(1);
	const FPolygonGroupID Group = OutDescription.CreatePolygonGroup();
	Attributes.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("foliage");
	TArray<FVertexID> Ids;
	for (const FVector& Position : Vertices)
	{
		if (Position.ContainsNaN())
		{
			return FString::Printf(TEXT("vertex %d is not finite"), Ids.Num());
		}
		const FVertexID Id = OutDescription.CreateVertex();
		Positions[Id] = FVector3f(Position);
		Ids.Add(Id);
	}
	for (int32 Offset = 0; Offset < Triangles.Num(); Offset += 3)
	{
		TArray<FVertexInstanceID> Corners;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 Index = Triangles[Offset + Corner];
			if (!Ids.IsValidIndex(Index))
			{
				return FString::Printf(TEXT("triangle index %d is outside the %d vertices"), Index, Ids.Num());
			}
			const FVertexInstanceID Id = OutDescription.CreateVertexInstance(Ids[Index]);
			FVector4f Color{Colors[Index]};
			if (VertexColorEncoding == EAcPreviewVertexColorEncoding::Authored)
			{
				// Fast and full builds both sRGB-encode the RGB (ToFColor(true)); undoing that here, as
				// the glTF importer does, lands the authored values in the vertex buffer (#4143).
				UE::Geometry::LinearColors::SRGBToLinear(Color);
			}
			VertexColors[Id] = Color;
			Texcoords.Set(Id, 0, FVector2f(UVs[Index]));
			if (Normals)
			{
				const FVector& Normal = (*Normals)[Index];
				if (Normal.ContainsNaN() || Normal.IsNearlyZero())
				{
					return FString::Printf(TEXT("vertex %d has a zero or non-finite normal"), Index);
				}
				VertexNormals[Id] = FVector3f(Normal.GetSafeNormal());
			}
			Corners.Add(Id);
		}
		OutDescription.CreateTriangle(Group, Corners);
	}
	FStaticMeshOperations::ComputeTriangleTangentsAndNormals(OutDescription);
	FStaticMeshOperations::ComputeTangentsAndNormals(OutDescription, Normals
		? EComputeNTBsFlags::Tangents | EComputeNTBsFlags::UseMikkTSpace
		: EComputeNTBsFlags::Normals | EComputeNTBsFlags::Tangents | EComputeNTBsFlags::UseMikkTSpace);
	return FString();
}

// The slot's texture-streaming metadata for a fast-built audition mesh. The fast build skips the
// texture-density analysis, so a default slot initializes at zero density and the streamer asks
// for blurred mips at any distance (#3662). A projecting material ignores the mesh UVs, so its
// physical repeat fills every channel; otherwise channel 0 carries the UV density measured across
// the levels. Distance-based streaming stays in charge either way.
static FMeshUVChannelInfo PreviewUVChannelData(TConstArrayView<const FMeshDescription*> Descriptions,
	float ProjectedRepeatCentimeters)
{
	if (ProjectedRepeatCentimeters > 0.0f)
	{
		return AcMeshTextureDensity::Projected(ProjectedRepeatCentimeters);
	}
	float WeightedDensity = 0.0f;
	float Weight = 0.0f;
	for (const FMeshDescription* Description : Descriptions)
	{
		AcMeshTextureDensity::Accumulate(*Description, INDEX_NONE, WeightedDensity, Weight);
	}
	return AcMeshTextureDensity::Measured(WeightedDensity, Weight);
}

static bool IsValidProjectedRepeat(float ProjectedRepeatCentimeters)
{
	return FMath::IsFinite(ProjectedRepeatCentimeters) && ProjectedRepeatCentimeters >= 0.0f;
}

float UAcHoltburgPreviewLibrary::GetMeshTextureDensity(const UStaticMesh* Mesh)
{
	return Mesh && Mesh->GetStaticMaterials().Num() == 1
		? Mesh->GetStaticMaterials()[0].UVChannelData.LocalUVDensities[0] : 0.0f;
}

float UAcHoltburgPreviewLibrary::OverrideMeshTextureDensity(UStaticMesh* Mesh, float DensityCentimeters)
{
	if (!Mesh || Mesh->GetStaticMaterials().Num() != 1 || !FMath::IsFinite(DensityCentimeters) || DensityCentimeters <= 0.0f)
	{
		return 0.0f;
	}
	Mesh->Modify();
	FMeshUVChannelInfo& Density = Mesh->GetStaticMaterials()[0].UVChannelData;
	Density = FMeshUVChannelInfo(DensityCentimeters);
	Density.bOverrideDensities = true;
	Mesh->UpdateUVChannelData(true);
	Mesh->MarkPackageDirty();
	return DensityCentimeters;
}

UMaterial* UAcHoltburgPreviewLibrary::PromoteHoltburgMaterial(UMaterial* Source, const FString& AssetPath)
{
    if (!Source || (!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Holtburg/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Tundra/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/OakDoors/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Docks/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/AluvianFrame/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/TimberBridge/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/IronGrating/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/SharedFortifications/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/CastleFortifications/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/WeddingPavilion/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/")) &&
          !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/SandEntrance/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Sanctuary/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryEarthen/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryDropWatchtower/")) &&
          !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryTablet/")) &&
             !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/MossGarden/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/IncunabulaBridge/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiGallery/")) &&
          !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiWideRoomSpines/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiCeiling/")) &&
          !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidBasin/")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidGeyser/")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHiveEgg/")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiGroundClaws/")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHiveDripstone/")) &&
          !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiLightOrgan/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/TombOfTheDead/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel/")) &&
            !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiMembraneDoor/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/DesertSandstone/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/LichenPillars/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/FringedBulbs/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/AncientMenhirs/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/CloudScenery/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/MossBlooms/Materials/")) &&
		!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/MarshRushes/Materials/")) &&
		!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/MarshParasols/Materials/")) &&
		!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/MarshSnags/Materials/")) &&
		!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/FlowerStalks/Materials/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/SpottedFans/Materials/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/BeachPalm/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/CrystalPlatforms/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/SettlementPortalMarker/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/FlamePillar/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/RoadArrowSign/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/HelpMarker/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/NoticeBoard/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/TownNetworkScrolls/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Aluvian/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/LytelthorpeLogCottage/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/RiverBridge/"))) ||
        !FPackageName::IsValidLongPackageName(AssetPath)) { return nullptr; }
    // Issue #2770: a promoted world master either composes the weather stage or declares why not.
    // An importer may promote without recompiling, so read the graph's current parameters.
    Source->UpdateCachedExpressionData();
    if (const FString Problem = AcWorldMaterialWeather::Check(*Source, AssetPath); !Problem.IsEmpty())
    {
        // Logged as a script error naming the two ways out; every importer treats nullptr as fatal.
        UKismetSystemLibrary::RaiseScriptError(TEXT("PromoteHoltburgMaterial refused: ") + Problem);
        return nullptr;
    }
    UPackage* Package = CreateLoadedAssetPackage(AssetPath);
    UMaterial* Material = DuplicateObject<UMaterial>(Source, Package,
        FName(*FPackageName::GetLongPackageAssetName(AssetPath)));
    if (!Material) { return nullptr; }
    // Package metadata does not travel with DuplicateObject, and promoting over an existing asset
    // keeps that package's old tag, so the importer's declaration replaces it either way.
    if (const FString Exemption = AcWorldMaterialWeather::GetExemption(*Source); !Exemption.IsEmpty())
    {
        Package->GetMetaData().SetValue(Material, AcWorldMaterialWeather::ExemptionKey, *Exemption);
    }
    else
    {
        Package->GetMetaData().RemoveValue(Material, AcWorldMaterialWeather::ExemptionKey);
    }
    Material->ClearFlags(RF_Transient);
    Material->SetFlags(RF_Public | RF_Standalone);
    FAssetRegistryModule::AssetCreated(Material);
    Material->MarkPackageDirty();
    return Material;
}

static void WritePivotChannels(FMeshDescription& Description, const TArray<FVector4>& PivotPhase,
	const TArray<float>* Opening = nullptr)
{
	FStaticMeshAttributes Attributes(Description);
	TVertexInstanceAttributesRef<FVector2f> Coordinates = Attributes.GetVertexInstanceUVs();
	Coordinates.SetNumChannels(Opening ? 4 : 3);
	for (const FVertexInstanceID Corner : Description.VertexInstances().GetElementIDs())
	{
		const int32 Vertex = Description.GetVertexInstanceVertex(Corner).GetValue();
		const FVector4& Pivot = PivotPhase[Vertex];
		Coordinates.Set(Corner, 1, FVector2f(Pivot.X, Pivot.Y));
		Coordinates.Set(Corner, 2, FVector2f(Pivot.Z, Pivot.W));
		if (Opening)
		{
			Coordinates.Set(Corner, 3, FVector2f((*Opening)[Vertex], 0.f));
		}
	}
}

static UStaticMesh* CreatePreviewMesh(
	const TArray<FVector>& Vertices, const TArray<int32>& Triangles,
	const TArray<FLinearColor>& Colors, const TArray<FVector2D>& UVs, const TArray<FVector>* Normals,
	UMaterialInterface* Material, const FString& AssetPath, float ProjectedRepeatCentimeters,
	EAcPreviewVertexColorEncoding VertexColorEncoding, const TArray<FVector4>* PivotPhase = nullptr)
{
	const bool bCragstoneAsset = AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/")) ||
		AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryDropWatchtower/"));
	const bool bSandEntranceAsset = AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/SandEntrance/"));
	const bool bGharundimTentAsset = AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/TentF06/")) ||
		AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/TentEDC/"));
	const bool bCaveAsset = AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Cave11A9/"));
	const bool bMossAsset = AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/MossGarden/"));
	// The reinforced room is carved, not modelled: a wall bay or the floor holds its fitted stones in one draw.
	const bool bCarvedRoomAsset = AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel/")) ||
		AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/TombOfTheDead/"));
	const bool bTunnelAsset = AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/"));
	const bool bTavernAsset = AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/"));
	const bool bTowerHouseAsset = AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/TowerHouse/"));
	const bool bArcanumAsset = AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Holtburg/Arcanum/"));
	// Authored props (the bonsai, and Meshy props fitted at a larger detail budget, as the carved garden
	// fountain is at 40,000 triangles) bring their own detail LOD; the importer saves bounded distance LODs.
	const bool bAuthoredPropAsset = AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_")) ||
		AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/OakDoors/SM_")) ||
		AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/CrystalPlatforms/SM_"));
	const bool bArchitectureAsset = bTavernAsset ||
		AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/"));
	// Finish batching keeps the tower roof in one draw; the importer reduces this
	// high-detail source before saving four bounded runtime LODs.
	const int32 MaximumVertices = bMossAsset ? 100000 : (bCaveAsset ? 65536 : ((bArcanumAsset || bCarvedRoomAsset) ? 300000 : ((bTowerHouseAsset || bAuthoredPropAsset || bCragstoneAsset) ? 100000 : (bArchitectureAsset ? 65536 : (AssetPath.IsEmpty() ? TransientPreviewMaximumVertices : SavedPreviewMaximumVertices)))));
	const int32 MaximumIndices = bMossAsset ? 300000 : ((bCaveAsset || bTunnelAsset) ? 150000 : ((bArcanumAsset || bCarvedRoomAsset) ? 900000 : ((bTowerHouseAsset || bAuthoredPropAsset || bCragstoneAsset) ? 300000 : (bArchitectureAsset ? 45000 : (AssetPath.IsEmpty() ? TransientPreviewMaximumIndices : SavedPreviewMaximumIndices)))));
	const FString Where = AssetPath.IsEmpty() ? FString(TEXT("an unsaved mesh")) : AssetPath;
	if (!Material)
	{
		return RefusePreviewMesh(Where + TEXT(": no material"));
	}
	if (!IsValidProjectedRepeat(ProjectedRepeatCentimeters))
	{
		return RefusePreviewMesh(FString::Printf(TEXT("%s: projected repeat %g is negative or not finite"), *Where,
			ProjectedRepeatCentimeters));
	}
	if (const FString Problem = PreviewGeometryProblem(Vertices, Triangles, Colors, UVs, MaximumVertices, MaximumIndices);
		!Problem.IsEmpty())
	{
		return RefusePreviewMesh(Where + TEXT(": ") + Problem);
	}
	if (Normals && Normals->Num() != Vertices.Num())
	{
		return RefusePreviewMesh(FString::Printf(TEXT("%s: %d normals for %d vertices"), *Where, Normals->Num(), Vertices.Num()));
	}
	FMeshDescription Description;
	if (const FString Problem = BuildPreviewDescription(Vertices, Triangles, Colors, UVs, Normals, VertexColorEncoding,
		Description); !Problem.IsEmpty())
	{
		return RefusePreviewMesh(Where + TEXT(": ") + Problem);
	}
	if (PivotPhase)
	{
		if (PivotPhase->Num() != Vertices.Num())
		{
			return RefusePreviewMesh(Where + TEXT(": expected a pivot and phase for each vertex"));
		}
		WritePivotChannels(Description, *PivotPhase);
	}
	const bool bAsset = !AssetPath.IsEmpty();
	if (bAsset && ((!AssetPath.StartsWith(TEXT("/Game/Mattekar/RuntimeContent/HoltburgRoads/")) &&
		!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/Spring/SM_")) &&
		!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Docks/")) &&
		!bAuthoredPropAsset &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/MineralGeysers/SM_AmberGeyser") &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/MineralGeysers/SM_GreenGeyser") &&
		!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/TimberBridge/")) &&
		!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/IronGrating/")) &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_RetainingBoards") &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_BrokenTimber") &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_PassageDoorFrame") &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_RampCleats") &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_BankScree") &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_GallerySpoil") &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_LampBracket") &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_LampHoist") &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_LampHoistMount") &&
		AssetPath != TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/SM_EarthThreshold") &&
		!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/Quartz/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/SettlementPortalMarker/")) &&
         !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/FlamePillar/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Holtburg/LifeStone/")) &&
        !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/")) &&
          !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/")) &&
          !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/WeddingPavilion/")) &&
            !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Sanctuary/")) &&
             !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryEarthen/")) &&
              !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryDropWatchtower/")) &&
             !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryTablet/")) &&
              !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/MossGarden/")) &&
          !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive/")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/")) &&
            !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiGallery/")) &&
          !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidBasin/")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidGeyser/")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHiveEgg/")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiGroundClaws/")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHiveDripstone/")) &&
          !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiLightOrgan/")) &&
            !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiMembraneDoor/")) &&
            !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiCeiling/")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertWindGrass")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryTuftClump")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryShrubCluster")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDeadScrub")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertIronstoneChips")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertMineralFragments")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertWeatheredSlab")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertQuartzCluster")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertWildflowers")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSpearRosette")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HerbMyrrh")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertCurledLeafLitter")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertPalmFrondLitter")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/DesertPavement/SM_DesertPavement_")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/DesertHerbs/SM_DesertDryFrond_")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/DesertWindfall/SM_Desert")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/DesertPans/SM_Desert")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/DesertSandstone/")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/LichenPillars/")) &&
           !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/FringedBulbs/")) &&
            !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/AncientMenhirs/")) &&
            !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/MossBlocks/")) &&
             !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/BeachPalm/")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/FoldingScreen/")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/LowTable/")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/GlazedUrn/")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/WallScrolls/")) &&
			!AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/ObsidianPlains/")) &&
            !AssetPath.StartsWith(TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/")) && !bTavernAsset && !bArcanumAsset && !bCarvedRoomAsset && !bCragstoneAsset && !bGharundimTentAsset && !bCaveAsset && !bSandEntranceAsset) ||
		!FPackageName::IsValidLongPackageName(AssetPath)))
	{
		return RefusePreviewMesh(Where + TEXT(": not a folder a saved preview mesh may write"));
	}
	UPackage* Package = bAsset ? CreateLoadedAssetPackage(AssetPath) : GetTransientPackage();
	UStaticMesh* Mesh = NewObject<UStaticMesh>(Package,
		bAsset ? FName(*FPackageName::GetLongPackageAssetName(AssetPath)) : NAME_None,
		bAsset ? RF_Public | RF_Standalone : RF_Transient);
	FStaticMaterial Slot(Material, TEXT("foliage"));
	// A saved asset's full build measures its own UV density; only a projection's repeat replaces that.
	if (!bAsset || ProjectedRepeatCentimeters > 0.0f)
	{
		const FMeshDescription* const Descriptions[] = {&Description};
		Slot.UVChannelData = PreviewUVChannelData(Descriptions, ProjectedRepeatCentimeters);
	}
	Mesh->GetStaticMaterials().Add(MoveTemp(Slot));
	// The fast build drops its CPU index copy unless asked before building, and camera
	// queries cook triangles from it. Enabling CPU access later runs the editor's full
	// rebuild on the live render data, which stops the mesh drawing. Saved assets take
	// the normal build: the editor keeps CPU data and the cook bakes their collision.
	Mesh->bAllowCPUAccess = !bAsset;
	if (bTavernAsset || bTowerHouseAsset)
	{
		Mesh->CreateBodySetup();
		Mesh->GetBodySetup()->CollisionTraceFlag = CTF_UseComplexAsSimple;
		Mesh->GetBodySetup()->bDoubleSidedGeometry = true;
	}
	if (bAsset || Normals)
	{
		Mesh->SetNumSourceModels(1);
		FMeshBuildSettings& BuildSettings = Mesh->GetSourceModel(0).BuildSettings;
		if (PivotPhase)
		{
			BuildSettings.bGenerateLightmapUVs = false;
		}
		if (Normals)
		{
			// The saved asset's full build (and its cook) would otherwise recompute the normals just kept.
			BuildSettings.bRecomputeNormals = false;
		}
		if (bAsset)
		{
			// Half-float UVs are off by up to a quarter texel on a 1024 atlas and band on fine wood grain
			// (#4352); nothing here is lightmapped, so the extra lightmap channel is only memory. The
			// importers' set_lods copies LOD0's settings onto each distance LOD it adds.
			BuildSettings.bUseFullPrecisionUVs = true;
			BuildSettings.bGenerateLightmapUVs = false;
		}
	}
	UStaticMesh::FBuildMeshDescriptionsParams Params;
	Params.bFastBuild = !bAsset;
	Params.bBuildSimpleCollision = false;
	Params.bMarkPackageDirty = bAsset;
	const TArray<const FMeshDescription*> Descriptions = {&Description};
	if (!Mesh->BuildFromMeshDescriptions(Descriptions, Params))
	{
		return RefusePreviewMesh(Where + TEXT(": the mesh build failed"));
	}
	if (bAsset) { FAssetRegistryModule::AssetCreated(Mesh); }
	return Mesh;
}

UStaticMesh* UAcHoltburgPreviewLibrary::CreateSuspendedMesh(const FAcPreviewMeshLod& Level,
	UMaterialInterface* Material, const FString& AssetPath)
{
	return CreatePreviewMesh(Level.Vertices, Level.Triangles, Level.Colors, Level.UVs, nullptr, Material,
		AssetPath, 0.0f, EAcPreviewVertexColorEncoding::Authored, &Level.PivotPhase);
}

UStaticMesh* UAcHoltburgPreviewLibrary::CreateGrassMesh(
	const TArray<FVector>& Vertices, const TArray<int32>& Triangles,
	const TArray<FLinearColor>& Colors, const TArray<FVector2D>& UVs,
	UMaterialInterface* Material, const FString& AssetPath, float ProjectedRepeatCentimeters,
	EAcPreviewVertexColorEncoding VertexColorEncoding)
{
	return CreatePreviewMesh(Vertices, Triangles, Colors, UVs, nullptr, Material, AssetPath, ProjectedRepeatCentimeters,
		VertexColorEncoding);
}

UStaticMesh* UAcHoltburgPreviewLibrary::CreatePropMesh(
	const TArray<FVector>& Vertices, const TArray<int32>& Triangles,
	const TArray<FLinearColor>& Colors, const TArray<FVector2D>& UVs, const TArray<FVector>& Normals,
	UMaterialInterface* Material, const FString& AssetPath, EAcPreviewVertexColorEncoding VertexColorEncoding)
{
	return CreatePreviewMesh(Vertices, Triangles, Colors, UVs, &Normals, Material, AssetPath, 0.0f, VertexColorEncoding);
}

UStaticMesh* UAcHoltburgPreviewLibrary::BuildAppleBlossom(const TArray<FAcPreviewMeshLod>& Levels,
	const TArray<FAcBlossomShoot>& Shoots, UMaterialInterface* Material)
{
	if (!Material || Levels.Num() != 4 || Shoots.IsEmpty())
	{
		return nullptr;
	}
	TArray<FMeshDescription> Data;
	Data.SetNum(Levels.Num());
	TArray<const FMeshDescription*> Descriptions;
	for (int32 Index = 0; Index < Levels.Num(); ++Index)
	{
		const FAcPreviewMeshLod& Level = Levels[Index];
		if (Level.Normals.Num() != Level.Vertices.Num() || Level.PivotPhase.Num() != Level.Vertices.Num() ||
			Level.Opening.Num() != Level.Vertices.Num() ||
			!(Level.ScreenSize > 0.f && (Index == 0 ? Level.ScreenSize == 1.f : Level.ScreenSize < Levels[Index - 1].ScreenSize)))
		{
			return RefusePreviewMesh(TEXT("Invalid crown LOD attributes"));
		}
		FMeshDescription& Description = Data[Index];
		FString Problem = PreviewGeometryProblem(Level.Vertices, Level.Triangles, Level.Colors, Level.UVs, 16000, 30000);
		if (Problem.IsEmpty())
		{
			Problem = BuildPreviewDescription(Level.Vertices, Level.Triangles, Level.Colors, Level.UVs, &Level.Normals,
				EAcPreviewVertexColorEncoding::Authored, Description);
		}
		if (!Problem.IsEmpty())
		{
			return RefusePreviewMesh(Problem);
		}
		WritePivotChannels(Description, Level.PivotPhase, &Level.Opening);
		Descriptions.Add(&Description);
	}
	UPackage* Package = CreateLoadedAssetPackage(TEXT("/Game/Mattekar/Rendition/Biome/P2/Spring/SM_AppleBlossom"));
	UStaticMesh* Mesh = NewObject<UStaticMesh>(Package, TEXT("SM_AppleBlossom"), RF_Public | RF_Standalone);
	Mesh->GetStaticMaterials().Emplace(Material, FName(TEXT("foliage")));
	Mesh->SetNumSourceModels(Levels.Num());
	Mesh->bAutoComputeLODScreenSize = false;
	for (int32 Index = 0; Index < Levels.Num(); ++Index)
	{
		FStaticMeshSourceModel& Model = Mesh->GetSourceModel(Index);
		Model.BuildSettings.bRecomputeNormals = false;
		Model.BuildSettings.bUseFullPrecisionUVs = true;
		Model.BuildSettings.bGenerateLightmapUVs = false;
		Model.ReductionSettings.PercentTriangles = 1.0f;
		Model.ReductionSettings.PercentVertices = 1.0f;
		Model.ReductionSettings.MaxDeviation = 0.0f;
		Model.ReductionSettings.BaseLODModel = Index;
		Model.ScreenSize.Default = Levels[Index].ScreenSize;
	}
	UStaticMesh::FBuildMeshDescriptionsParams Params;
	Params.bFastBuild = false;
	Params.bBuildSimpleCollision = false;
	Params.bCommitMeshDescription = true;
	if (!Mesh->BuildFromMeshDescriptions(Descriptions, Params))
	{
		return nullptr;
	}
	for (int32 Index = 0; Index < Levels.Num(); ++Index)
	{
		const int32 ExpectedTriangles = Levels[Index].Triangles.Num() / 3;
		const int32 BuiltTriangles = Mesh->GetNumTriangles(Index);
		if (BuiltTriangles != ExpectedTriangles)
		{
			return RefusePreviewMesh(FString::Printf(
				TEXT("Apple blossom LOD%d built %d triangles instead of authored %d"),
				Index, BuiltTriangles, ExpectedTriangles));
		}
	}
	auto AddSocket = [Mesh](FName Name, const FVector& Centre, const FString& Tag)
	{
		UStaticMeshSocket* Socket = NewObject<UStaticMeshSocket>(Mesh);
		Socket->SocketName = Name;
		Socket->RelativeLocation = Centre;
		Socket->Tag = Tag;
		Mesh->Sockets.Add(Socket);
	};
	AddSocket(FName(TEXT("AcBlossomCrown")), FVector::ZeroVector, TEXT("species=apple"));
	for (int32 Index = 0; Index < Shoots.Num(); ++Index)
	{
		const FAcBlossomShoot& Shoot = Shoots[Index];
		AddSocket(FName(*FString::Printf(TEXT("Shoot_%03d"), Index)), Shoot.Centre,
			FString::Printf(TEXT("phase=%.6f;weight=%.6f;opening=%.6f"), Shoot.Phase, Shoot.Weight, Shoot.Opening));
		AddSocket(FName(*FString::Printf(TEXT("Pivot_%03d"), Index)), Shoot.Pivot, FString());
	}
	FAssetRegistryModule::AssetCreated(Mesh);
	return Mesh;
}

UStaticMesh* UAcHoltburgPreviewLibrary::CreatePreviewMeshLods(
	const TArray<FAcPreviewMeshLod>& Levels, UMaterialInterface* Material, float ProjectedRepeatCentimeters,
	EAcPreviewVertexColorEncoding VertexColorEncoding)
{
	if (!Material)
	{
		return RefusePreviewMesh(TEXT("an unsaved mesh: no material"));
	}
	if (!IsValidProjectedRepeat(ProjectedRepeatCentimeters))
	{
		return RefusePreviewMesh(FString::Printf(TEXT("an unsaved mesh: projected repeat %g is negative or not finite"),
			ProjectedRepeatCentimeters));
	}
	if (Levels.IsEmpty() || Levels.Num() > MAX_STATIC_MESH_LODS)
	{
		return RefusePreviewMesh(FString::Printf(TEXT("an unsaved mesh: %d levels; a static mesh holds 1 to %d"),
			Levels.Num(), MAX_STATIC_MESH_LODS));
	}
	TArray<FMeshDescription> Descriptions;
	Descriptions.SetNum(Levels.Num());
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		const FAcPreviewMeshLod& Lod = Levels[Level];
		const bool bOrdered = Level == 0 ? Lod.ScreenSize == 1.0f
			: Lod.ScreenSize > 0.0f && Lod.ScreenSize < Levels[Level - 1].ScreenSize;
		if (!bOrdered)
		{
			return RefusePreviewMesh(FString::Printf(TEXT("an unsaved mesh: level %d takes over at screen size %g; the first "
				"takes over at 1 and each later one below the one before"), Level, Lod.ScreenSize));
		}
		FString Problem = PreviewGeometryProblem(Lod.Vertices, Lod.Triangles, Lod.Colors, Lod.UVs,
			TransientPreviewMaximumVertices, TransientPreviewMaximumIndices);
		if (Problem.IsEmpty())
		{
			Problem = BuildPreviewDescription(Lod.Vertices, Lod.Triangles, Lod.Colors, Lod.UVs, nullptr, VertexColorEncoding,
				Descriptions[Level]);
		}
		if (!Problem.IsEmpty())
		{
			return RefusePreviewMesh(FString::Printf(TEXT("an unsaved mesh: level %d: %s"), Level, *Problem));
		}
	}
	TArray<const FMeshDescription*> Pointers;
	for (const FMeshDescription& Description : Descriptions)
	{
		Pointers.Add(&Description);
	}
	UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	FStaticMaterial Slot(Material, TEXT("foliage"));
	Slot.UVChannelData = PreviewUVChannelData(Pointers, ProjectedRepeatCentimeters);
	Mesh->GetStaticMaterials().Add(MoveTemp(Slot));
	// As CreateGrassMesh: camera queries need the CPU index copy, asked for before the build.
	Mesh->bAllowCPUAccess = true;
	UStaticMesh::FBuildMeshDescriptionsParams Params;
	Params.bFastBuild = true;
	Params.bBuildSimpleCollision = false;
	Params.bMarkPackageDirty = false;
	if (!Mesh->BuildFromMeshDescriptions(Pointers, Params))
	{
		return RefusePreviewMesh(TEXT("an unsaved mesh: the mesh build failed"));
	}
	// The fast build spaces its levels at 0.75^n; the authored thresholds replace those before any
	// component draws the mesh.
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		Mesh->GetRenderData()->ScreenSize[Level].Default = Levels[Level].ScreenSize;
	}
	return Mesh;
}

// PerInstanceRandom hashes the component's seed with the instance index. Left at zero, the engine seeds a new
// component from its object path, which differs with every spawn, so two copies of one mesh staged in turn (a
// LOD capture's finer and coarser stills) drew different tints and patterns (#8903). Seeding from the mesh gives
// every preview copy of a mesh the same variation, run after run.
static int32 PreviewInstancingSeed(const UStaticMesh& Mesh)
{
	const int32 Seed = static_cast<int32>(GetTypeHash(Mesh.GetPathName()));
	return Seed != 0 ? Seed : 1;
}

// The instanced copy both preview builders share. The component takes Frame; Transforms are world-space
// instances, stored relative to it.
static UInstancedStaticMeshComponent* SpawnInstancedPreview(UWorld* World, UStaticMesh* Mesh, const FTransform& Frame,
	const TArray<FTransform>& Transforms, bool bReplaceExisting, int32 ForcedLod, bool bStaticMobility)
{
	if (!World || World->WorldType != EWorldType::PIE || !Mesh || ForcedLod < -1) { return nullptr; }
	const FName Tag(TEXT("MattekarHoltburgGrassPreview"));
	if (bReplaceExisting)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->ActorHasTag(Tag)) { It->Destroy(); }
		}
	}
	if (Transforms.IsEmpty()) { return nullptr; }
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AActor* Actor = World->SpawnActor<AActor>(Parameters);
	if (!Actor) { return nullptr; }
	Actor->Tags.Add(Tag);
	Actor->SetActorEnableCollision(false);
	// Automatic levels match placed world art (AcInstancedLod::NewComponent); a forced level needs a plain ISMC.
	UInstancedStaticMeshComponent* Component = ForcedLod < 0 ?
		AcInstancedLod::NewComponent(*Actor) :
		NewObject<UInstancedStaticMeshComponent>(Actor, NAME_None, RF_Transient);
	if (!Component) { Actor->Destroy(); return nullptr; }
	Component->SetFlags(RF_Transient);
	// Before registration and the first instance: the engine only picks a seed while this is zero.
	Component->InstancingRandomSeed = PreviewInstancingSeed(*Mesh);
	Component->SetForcedLodModel(ForcedLod + 1);
	if (ForcedLod >= 0)
	{
		// The proxy clamps a forced level to the mesh's MinLOD; an inspection of a finer level overrides it.
		Component->bOverrideMinLOD = true;
		Component->MinLOD = ForcedLod;
	}
	Actor->SetRootComponent(Component);
	Actor->AddInstanceComponent(Component);
	Component->SetWorldTransform(Frame);
	Component->SetMobility(bStaticMobility ? EComponentMobility::Static : EComponentMobility::Movable);
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetGenerateOverlapEvents(false);
	Component->SetCanEverAffectNavigation(false);
	Component->SetStaticMesh(Mesh);
	Component->RegisterComponent();
	Component->AddInstances(Transforms, false, true);
	if (ForcedLod < 0)
	{
		// Automatic levels swap where placed art does.
		AcInstancedLod::MatchComponentSwaps(*Component);
	}
	return Component;
}

UInstancedStaticMeshComponent* UAcHoltburgPreviewLibrary::CreateGrassPreview(
	UWorld* World, UStaticMesh* Mesh, const TArray<FTransform>& Transforms, bool bReplaceExisting, int32 ForcedLod,
	bool bStaticMobility)
{
	return SpawnInstancedPreview(World, Mesh, FTransform::Identity, Transforms, bReplaceExisting, ForcedLod,
		bStaticMobility);
}

UInstancedStaticMeshComponent* UAcHoltburgPreviewLibrary::CreatePreviewCopy(
	UWorld* World, UStaticMesh* Mesh, const FTransform& Frame, const TArray<FTransform>& Transforms, int32 ForcedLod)
{
	return SpawnInstancedPreview(World, Mesh, Frame, Transforms, false, ForcedLod, false);
}

UActorComponent* UAcHoltburgPreviewLibrary::AttachSettlementMarkerMotion(UStaticMeshComponent* Source,
	UInstancedStaticMeshComponent* Figure, float AuthoredFootHeightCentimeters)
{
	return Source && Figure
		? UAcSettlementMarkerMotionComponent::Attach(*Source, *Figure, AuthoredFootHeightCentimeters) : nullptr;
}

bool UAcHoltburgPreviewLibrary::CopyCustomPrimitiveData(const UPrimitiveComponent* Source, UPrimitiveComponent* Target)
{
	if (!Source || !Target)
	{
		return false;
	}
	const TArray<float>& Live = Source->GetCustomPrimitiveData().Data;
	if (Target->GetCustomPrimitiveData().Data == Live)
	{
		return false;
	}
	// A shorter source leaves trailing floats on the material's parameter defaults, which only a
	// reset can restore: setting values never shrinks the runtime array.
	if (Target->GetCustomPrimitiveData().Data.Num() > Live.Num())
	{
		Target->ResetCustomPrimitiveData();
		Target->MarkRenderStateDirty();
	}
	Target->SetCustomPrimitiveDataFloatArray(0, TConstArrayView<float>(Live));
	return true;
}

TArray<float> UAcHoltburgPreviewLibrary::GetCustomPrimitiveData(const UPrimitiveComponent* Component)
{
	return Component ? Component->GetCustomPrimitiveData().Data : TArray<float>();
}

ACameraActor* UAcHoltburgPreviewLibrary::CreateCloseupCamera(UWorld* World, const FTransform& Transform)
{
    if (!World || World->WorldType != EWorldType::PIE) { return nullptr; }
    FActorSpawnParameters Parameters;
    Parameters.ObjectFlags |= RF_Transient;
    Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ACameraActor* Camera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), Transform, Parameters);
    if (Camera) { Camera->SetActorEnableCollision(false); }
    return Camera;
}

URectLightComponent* UAcHoltburgPreviewLibrary::CreatePreviewRectLight(UWorld* World, const FTransform& Transform)
{
	if (!World || World->WorldType != EWorldType::PIE) { return nullptr; }
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ARectLight* Light = World->SpawnActor<ARectLight>(ARectLight::StaticClass(), Transform, Parameters);
	URectLightComponent* Component = Light ? Cast<URectLightComponent>(Light->GetLightComponent()) : nullptr;
	if (Component) { Component->SetMobility(EComponentMobility::Movable); }
	return Component;
}
