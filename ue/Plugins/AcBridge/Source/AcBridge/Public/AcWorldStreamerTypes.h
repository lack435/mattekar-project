#pragma once

#include "AcWaterArtifacts.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/StaticArray.h"
#include "Containers/UnrealString.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Templates/TypeHash.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class IFileHandle;
class UMaterialInterface;
class UMeshComponent;
class UStaticMesh;

/** Cached terrain control and coverage planes for the streamed environment. */
struct FAcEnvironmentSurfaceSemanticTile
{
	TArray<uint8> IndexPlane;
	TArray<uint8> WeightPlane;
	TArray<uint8> CoveragePlane;
	uint64 LastUseSerial = 0;
	bool bValid = false;
	bool bCoverageRecordPresent = false;
};

namespace AcSurfaceTier
{
	/** On a component whose own MIDs (not surface-weather wrappers) follow the surface shader tier:
	 *  their creator builds them from the tier MIC, and a tier change rebases them (issue #2701). */
	inline const TCHAR* const OwnedMaterialsTag = TEXT("AcSurfaceTierOwned");
}

enum class EAcStaticSnowSpatialKindV1 : uint8
{
	StaticComponent,
	HismGroup,
};

/** The land a placement standing over water takes its snow climate from. */
struct FAcShoreSnowSite
{
	uint32 LandblockWord = 0;
	FVector AcLocalOrigin = FVector::ZeroVector;
};

/** Immutable placement facts consumed by the bounded P6A static-snow history and ADR 0029 P2C
 *  registration migration. Key remains the durable per-placement history identity; the group
 *  fields describe the component/HISM lifetime without changing that identity. */
struct FAcStaticSnowPlacementSample
{
	uint64 Key = 0;
	uint64 StableGroupKey = 0;
	uint64 StreamGeneration = 0;
	uint32 LandblockWord = 0;
	uint32 PlacementId = 0;
	uint32 GroupPlacementCount = 0;
	EAcStaticSnowSpatialKindV1 SpatialKind = EAcStaticSnowSpatialKindV1::StaticComponent;
	FVector AcLocalOrigin = FVector::ZeroVector;
	float OrientationRetention = 1.0f;
	// Conservative authored-response seam. P6A material ownership can replace 1.0 per placement/slot
	// later without changing history identity or falling back to player-local state.
	float ResponseRetention = 1.0f;
	/** FAcStaticSnowBinding::WinterRestingFloor. */
	float WinterRestingFloor = 0.0f;
	/** FAcStaticSnowBinding::ShoreSite. */
	TOptional<FAcShoreSnowSite> ShoreSite;
};

/** WorldStreamer-owned original component offered to ADR 0030 for motion-field opt-in only. */
struct FBiomeOriginalMotionBindingV1
{
	uint64 StableGroupKey = 0;
	uint64 StreamGeneration = 0;
	uint32 LandblockWord = 0;
	uint32 OriginalComponentIdentity = 0;
	TWeakObjectPtr<UMeshComponent> Component;
	TWeakObjectPtr<UStaticMesh> Mesh;
	FBoxSphereBounds Bounds;

	bool IsValid() const
	{
		return StableGroupKey != 0 && StreamGeneration != 0 && LandblockWord <= 0xFEFE &&
			OriginalComponentIdentity != 0 && Component.IsValid() && Mesh.IsValid();
	}
};

struct FAcWeatherMaterialKey
{
	uint32 LandblockWord = 0;
	UMaterialInterface* Source = nullptr;
	uint8 ResponseClass = 0;
	// 0 = ordinary wrapper, 1 = per-HISM-instance snow data, 2 = forced-dry EnvCell wrapper.
	uint8 SnowBindingClass = 0;
	uint8 BiomeMotionClass = 0;
	uint8 BiomeMotionArchetypeClass = 0;
	// Nonzero for mirrored actors whose mutable snow/enclosure scalars must never share a MID.
	uint32 InstanceKey = 0;
	FName WeatherProfile;
	uint64 ShaderGeneration = 0;
	bool operator==(const FAcWeatherMaterialKey& Other) const
	{
		return LandblockWord == Other.LandblockWord && Source == Other.Source &&
			ResponseClass == Other.ResponseClass && SnowBindingClass == Other.SnowBindingClass &&
			BiomeMotionClass == Other.BiomeMotionClass &&
			BiomeMotionArchetypeClass == Other.BiomeMotionArchetypeClass &&
			InstanceKey == Other.InstanceKey && WeatherProfile == Other.WeatherProfile &&
			ShaderGeneration == Other.ShaderGeneration;
	}
};

inline uint32 GetTypeHash(const FAcWeatherMaterialKey& Key)
{
	return HashCombine(HashCombine(HashCombine(HashCombine(HashCombine(HashCombine(HashCombine(HashCombine(
		::GetTypeHash(Key.LandblockWord), PointerHash(Key.Source)),
		::GetTypeHash(Key.ResponseClass)), ::GetTypeHash(Key.SnowBindingClass)),
		::GetTypeHash(Key.BiomeMotionClass)), ::GetTypeHash(Key.BiomeMotionArchetypeClass)),
		::GetTypeHash(Key.InstanceKey)),
		static_cast<uint32>(Key.WeatherProfile.GetComparisonIndex().ToUnstableInt())),
		::GetTypeHash(Key.ShaderGeneration));
}

/**
 * One static scene object placed in a landblock (a building or prop), read from the cell
 * DAT's LandblockInfo via datpipe (Content/AcAssets/landblock_objects.json). Unlike live
 * objects these never appear in the bridge object table; the streamer spawns them per
 * in-range landblock. Position/orientation are in AC's frame (landblock-local meters,
 * right-handed Z-up); the C=(x,-y,z) transform is applied at spawn, same as live objects.
 */
struct FAcScenePlacement
{
	uint32 PlacementId = 0;              // stable within landblock; zero means legacy/missing identity
	uint32 ModelId = 0;                 // full model id: 0x0200XXXX Setup or 0x0100XXXX GfxObj
	FVector AcPos = FVector::ZeroVector; // AC landblock-local meters (x, y, z)
	FQuat AcRot = FQuat::Identity;       // AC quaternion, stored (x, y, z, w)
	float Scale = 1.0f;                  // per-object scale (1.0 for buildings/stabs; varies for scenery)
};

/** The distinct model ids of one placement list, in first-seen order. The per-frame residency
 *  keep-alive touches each model once through this instead of once per placement (a scenery
 *  block carries hundreds of placements of a few models). A parsed placement list is immutable,
 *  so a matching count identifies the same list. */
struct FAcDistinctPlacementModels
{
	int32 PlacementCount = -1;
	TArray<uint32> Models;
};

/**
 * One landblock's height grid from datpipe's terrain_world.bin (ADR 0003): the per-vertex
 * height-table indices for a 9x9 grid (VertexDim*VertexDim entries, x-major: index = x*VertexDim + y,
 * matching Exporter.BuildLandblock). The runtime generates the heightmesh from this on stream-in (no
 * per-landblock UE asset). The raw terrain ushort is retained too: bits 2-6 are the client-authored
 * terrain type used by the weather domain for local snow/dust/ash climates.
 */
struct FAcLandblockTerrain
{
	TArray<uint8> Height;   // height-table indices, 81 entries
	TArray<uint16> Terrain; // raw terrain words, 81 entries (type = bits 2-6)
};

/**
 * Rebase-stable volcanic ground envelope bound to a volcanic landblock's terrain MID.
 * Built once on LoadTerrainWorld from the Aerlinthe island study plus every active lava/ash
 * cluster ({25, 26}) across Dereth.
 */
struct FAcVolcanicGroundEnvelope
{
	float CenterXcm = 0.0f;
	float CenterYcm = 0.0f;
	float RadiusXcm = 0.0f;
	float RadiusYcm = 0.0f;
	float Feather = 0.35f;
	// The island's caldera snow field (firn patches and drift relief in a polar frame about the
	// mask centre) is tuned to its 2 km caldera; on a small cluster it draws a sunburst in the snow.
	bool bCalderaSnowField = false;
};

/**
 * One dungeon/interior cell from datpipe's landblock_envcells.json (ADR 0003 P3): the shape key
 * (which unique CellStruct mesh), its landblock-local placement Frame, the cell's Surfaces list
 * (the tileset the runtime maps onto the shape mesh's material slots), and the cell's VisibleCells
 * PVS (cell indices in the same landblock that are visible from this one). The runtime streams the
 * player's current cell + its visible set, placing the geometry mesh with the same C=(x,-y,z)
 * transform as objects.
 */
/** One opening of an EnvCell (landblock_envcell_portals.bin, #3398): the cell it links to and the
 *  opening polygon's cell-local box and, from ACEP v6, its plane. */
struct FAcEnvCellPortal
{
	uint16 OtherCell = 0;                 // cell index in the same landblock; 0xFFFF = the outside
	uint16 PolygonId = 0;                 // the opening polygon in the cell's shape (#4432 generator input)
	bool bHasBounds = false;              // false when the export could not read the polygon
	bool bEarthOpening = false;           // ACEP v4: complete supported earth-kit portal profile
	uint8 EarthOpeningIndex = 0;          // with bEarthOpening: names this opening in its shape, same in every placement
	FVector Min = FVector::ZeroVector;    // cell-local AC metres, right-handed Z-up
	FVector Max = FVector::ZeroVector;
	bool bHasPlane = false;               // ACEP v6 and the polygon is planar (#4483)
	FVector PlaneNormal = FVector::ZeroVector; // with bHasPlane: unit, in the polygon's winding (either side)
	double PlaneDistance = 0.0;           // with bHasPlane: PlaneNormal . point for every point of the polygon
};

/** A complete paired opening recognized at install time (ACEP v2). AC local metres. */
struct FAcEnvCellArch
{
	uint8 Profile = 0;
	FVector Center = FVector::ZeroVector;
	FVector2D Normal = FVector2D::ZeroVector;
	float Width = 0.0f;
	float Height = 0.0f;
	float Depth = 0.0f;
	uint16 FloorSlot = 0;
	TArray<uint16> StyleSlots;
	TArray<uint16> MaskSlots;
};

/**
 * A complete convex horizontal region of a shape. AC local metres, CCW. Derived at run time from the patches
 * (AcEnvCellPatch::Regions, ACEP v5); an older install's ACEP v3/v4 file carries its own.
 */
struct FAcEnvCellRegion
{
	uint8 Kind = 0; // 1 = upward floor, 2 = full square downward ceiling
	uint16 Slot = 0;
	float Height = 0.0f;
	TArray<FVector2D> Outline;
};

/** Install-recognized earth style profile (ACEP v4), not a shape/cell allowlist. */
struct FAcEnvCellTunnel
{
	uint8 Part = 0; // 1 bend, 2 inlet, 3 outlet, 4 straight
	TArray<uint16> MaskSlots;
};

/** Install-local convex planar face in an orthonormal frame (ACEP v5), AC metres. */
struct FAcEnvCellPatch
{
	uint16 Slot = 0;
	FVector Normal = FVector::UpVector;
	float Distance = 0.0f;
	TArray<FVector2D> Outline;
};

struct FAcEnvCell
{
	uint32 ShapeKey = 0;                  // (EnvironmentId.low16 << 16) | CellStructure -> envcell shape mesh
	FVector AcPos = FVector::ZeroVector;  // EnvCell.Position.Origin, landblock-local meters
	FQuat AcRot = FQuat::Identity;        // EnvCell.Position.Orientation (x, y, z, w)
	TArray<int32> Visible;                // VisibleCells: cell indices in this landblock's PVS
	TArray<FAcScenePlacement> Statics;    // interior static objects (furniture), landblock-local frames
	TArray<uint32> Surfaces;              // this cell's Surfaces (tileset); envcell_shapes.json maps slot -> index
	TArray<FAcEnvCellPortal> Portals;     // empty when the portal sidecar is absent
	FAcEnvCellArch Arch;
	TArray<FAcEnvCellRegion> Regions;
	FAcEnvCellTunnel Tunnel;
	TArray<FAcEnvCellPatch> Patches;
	bool bSeenOutsideKnown = false;        // true only when the source explicitly carried EnvCellFlags
	bool bSeenOutside = false;            // SeenOutside (EnvCellFlags 0x1): a surface-building cell the outdoor
	                                      // world is visible from/into -- vs an enclosed dungeon cell that hides
	                                      // the landscape. Governs whether this cell suppresses the overworld and
	                                      // whether it streams while the player is outdoors (client SmartBox @0x453B40).

	bool TryGetSeenOutside(bool& bOutSeenOutside) const
	{
		bOutSeenOutside = bSeenOutsideKnown && bSeenOutside;
		return bSeenOutsideKnown;
	}
};

/**
 * A packed placement-manifest blob (datpipe PlacementBin.cs: "ACPL" scene objects/scenery, "ACEC"
 * envcells) -- the whole-world replacement for the single-JSON manifests, which do not scale (a
 * whole-world scenery JSON is ~2 GB; the .bin is ~137 MB and never resident). Only the per-landblock
 * offset table is loaded up front; a block's payload is seek-read + parsed when it enters the
 * streaming window and dropped when it leaves. Empty Table = not bin-backed (JSON fallback active).
 */
struct FAcPlacementBin
{
	/** One landblock's payload: file offset, record (or cell) count, payload byte length. */
	struct FSpan
	{
		int64 Offset = 0;
		uint32 Count = 0;
		uint32 Bytes = 0;
		bool bHasBuildings = false; // ACEC v4 only: block has >=1 SeenOutside surface cell (table flag) so the
		                            // streamer can stream surface interiors without parsing dungeon-only blocks.
	};
	FString Path;                 // absolute .bin path, kept for the per-block seek-reads
	TMap<uint32, FSpan> Table;    // landblock word (0xXXYY) -> payload span
	uint32 Version = 0;
	uint32 PlacementRecordBytes = 0;
	bool bHasPlacementIds = false;
	/** The blob, held open between the reads of one tick: a crossing reads some fifty blocks, and opening the file
	 *  for each was most of its cost (#9385). Never held for longer, because Windows refuses to replace an open
	 *  file and an export may run beside the game. Game-thread only; see FAcPlacementHold. */
	mutable TSharedPtr<IFileHandle> File;
	bool bHoldFile = false;
	bool IsBacked() const { return Table.Num() > 0; }
};

/** Keeps a placement blob open from its first read in this scope to the scope's end. */
class FAcPlacementHold final
{
public:
	explicit FAcPlacementHold(FAcPlacementBin& InBin) : Bin(InBin) { Bin.bHoldFile = true; }
	~FAcPlacementHold()
	{
		Bin.bHoldFile = false;
		Bin.File.Reset();
	}
	FAcPlacementHold(const FAcPlacementHold&) = delete;
	FAcPlacementHold& operator=(const FAcPlacementHold&) = delete;

private:
	FAcPlacementBin& Bin;
};

/**
 * ADR 0031 P2C immutable TerrainClassic baseline prepared for one ownership region. A nonzero
 * owner epoch is reserved for the later visible transaction; this slice does not mutate a MID.
 */
struct FAcWaterTerrainOwnershipBindingV1
{
	FAcWaterDigest AcwmArtifactIdentity;
	FAcWaterDigest BodyId;
	FAcWaterDigest RegionId;
	// Compact material identity. Zero is unbound, one is the shared terrain-derived
	// body, and authored bodies use their validated ACWB index plus two.
	uint32 WakeOwner = 0;
	uint64 CandidateGeneration = 0;
	uint64 StreamGeneration = 0;
	uint64 OwnerEpoch = 0;
	uint32 SourceLandblock = 0;
	uint32 BoundLandblock = 0;
	uint32 GridSide = 0;
	int32 MinimumXcm = 0;
	int32 MinimumYcm = 0;
	int32 MaximumXcm = 0;
	int32 MaximumYcm = 0;
	TArray<uint8> Coverage;
	TArray<uint8> Validity;
	TArray<uint8> RouteBoundary;
	// ADR 0031 P4B: per-sample normalized shore distance for shore foam (0 = shoreline, 255 = far).
	TArray<uint8> ShoreBand;
	uint8 OwnerBit = 0;
	/** Cardinal edge order: -X, +X, -Y, +Y. P2C prepares the all-Classic baseline. */
	TStaticArray<uint8, 4> NeighborOwnerBits{};
	/** Issue #1164: true when this binding was derived at runtime from the landblock's terrain
	 *  record (the sea and standing-water types 0x11..0x14, plus any 0x10 the offline
	 *  reconstruction left unmanaged) rather than read from an ACWM region. The planes are the
	 *  same shape and the handoff is the same transaction; only the producer differs. */
	bool bTerrainDerived = false;

	bool IsPreparedTerrainClassic() const;
};

enum class EAcWaterLandblockLifecycleV1 : uint8
{
	ClassicReady,
	Unrealizing,
	WorldGone,
};

/** Typed ADR 0031 ownership event. Unrealizing is a synchronous, no-render-between fence:
 *  Water must relinquish its dedicated owner before WorldStreamer destroys the terrain actor. */
struct FAcWaterLandblockLifecycleEventV1
{
	EAcWaterLandblockLifecycleV1 Kind = EAcWaterLandblockLifecycleV1::ClassicReady;
	uint32 Landblock = 0;
	uint64 StreamGeneration = 0;
};

/** What a built cell's shell draws now (ac.DungeonCoverage): its slots' materials and its visible additions. */
struct FAcEnvCellShellView
{
	struct FSlot
	{
		/** The slot's index into the cell's surfaces, and that surface. */
		int32 SurfaceIndex = INDEX_NONE;
		uint32 Surface = 0;
		/** The slot wears its native surface material (or a wrapper over it). */
		bool bNative = true;
		FString Material;
	};
	bool bShellDrawn = true;
	/** A remaster draws its own model in the shell's place. */
	bool bReplaced = false;
	TArray<FSlot> Slots;
	/** Each visible addition on the shell actor: a saved mesh's path, else its first tag or class. */
	TArray<FString> Pieces;
	/** The visible parts of the light slots placed on the shell (rule and table lights), described the same way. */
	TArray<FString> Fixtures;
	int32 Lights = 0;
	/** How much of one role of the retail shell (floor, wall or ceiling) a remaster covers, in square metres. */
	struct FCover
	{
		double Area = 0.0;
		double Covered = 0.0;
	};
	/** The shell's triangles were readable, so Floor, Wall and Ceiling hold its areas. A surface counts as covered
	 * where a visible addition (a replacement model included) on this cell or a cell it opens onto lies just in front
	 * of it, or, while the shell draws,
	 * where its slot is restyled. */
	bool bCoverRead = false;
	FCover Floor;
	FCover Wall;
	FCover Ceiling;
};
