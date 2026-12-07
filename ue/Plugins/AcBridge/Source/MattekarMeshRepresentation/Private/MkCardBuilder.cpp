// Vendored + un-gated from engine .../MeshUtilities/Private/MeshCardRepresentationUtilities.cpp
// for the runtime Lumen mesh-card prototype (issue #1009). Wrapped in namespace MattekarMeshRep so
// its many free functions never collide with the stock editor MeshUtilities module in an editor
// build; it reuses the embree scene vendored in MkEmbreeScene.h. The parallel-build cvar is dropped
// (always parallel), the cook-memory estimator is dropped, and the entry point becomes a runtime
// free function that the public GenerateStaticMeshCards wrapper calls.
#include "MkEmbreeScene.h"
#include "MattekarMeshRepresentation.h"

#include "Async/ParallelFor.h"
#include "Containers/BinaryHeap.h"
#include "DistanceFieldAtlas.h"
#include "MeshCardBuild.h"
#include "MeshUtilitiesCommon.h" // GetTangentBasisFrisvad (Runtime/MeshUtilitiesCommon)
#include "StaticMeshResources.h"
#include <cmath>

namespace MattekarMeshRep
{

namespace MeshCardGen
{
	int32 constexpr NumAxisAlignedDirections = 6;
	int32 constexpr MaxCardsPerMesh = 32;
};

// Vendored from MeshCardRepresentation.cpp's cvar accessors (the r.MeshCardRepresentation.*
// tuning knobs are ECVF_ReadOnly). Hardcoded to their engine defaults for the runtime prototype,
// so this module does not re-register the editor module's console variables.
static float GetCardMinDensity() { return 0.2f; }
static float GetCardNormalTreshold() { return 0.25f; }
static bool GetCardDebugMode() { return false; }
static int32 GetCardDebugSurfelDirection() { return -1; }

class FGenerateCardMeshContext
{
public:
	const FString& MeshName;
	const FEmbreeScene& EmbreeScene;
	FCardRepresentationData& OutData;

	FGenerateCardMeshContext(const FString& InMeshName, const FEmbreeScene& InEmbreeScene, FCardRepresentationData& InOutData) :
		MeshName(InMeshName),
		EmbreeScene(InEmbreeScene),
		OutData(InOutData)
	{}

	// The reversed (room-side) pass of a both-windings build: keep a surfel only where someone
	// can see it (IsSurfelSeen). RoomScene holds the building's rooms; null when it has none.
	bool bKeepOnlySeenSurfels = false;
	const FEmbreeScene* RoomScene = nullptr;
};

// The nearest hit of one ray in a scene past TNear: its distance and the front-face normal.
static bool TraceNearest(const FEmbreeScene& Scene, const FVector3f& Origin, const FVector3f& Direction, float TNear,
	float& OutDistance, FVector3f& OutNormal)
{
	FEmbreeRay EmbreeRay;
	EmbreeRay.ray.org_x = Origin.X;
	EmbreeRay.ray.org_y = Origin.Y;
	EmbreeRay.ray.org_z = Origin.Z;
	EmbreeRay.ray.dir_x = Direction.X;
	EmbreeRay.ray.dir_y = Direction.Y;
	EmbreeRay.ray.dir_z = Direction.Z;
	EmbreeRay.ray.tnear = TNear;
	EmbreeRay.ray.tfar = FLT_MAX;
	EmbreeRay.ray.mask = 0xFFFFFFFF;
#if USE_EMBREE_MAJOR_VERSION >= 4
	FEmbreeRayQueryContext EmbreeContext;
	rtcInitRayQueryContext(&EmbreeContext);
	RTCIntersectArguments Arguments;
	rtcInitIntersectArguments(&Arguments);
	Arguments.context = &EmbreeContext;
	rtcIntersect1(Scene.Scene, &EmbreeRay, &Arguments);
#else
	FEmbreeIntersectionContext EmbreeContext;
	rtcInitIntersectContext(&EmbreeContext);
	rtcIntersect1(Scene.Scene, &EmbreeContext, &EmbreeRay);
#endif
	if (EmbreeRay.hit.geomID == RTC_INVALID_GEOMETRY_ID || EmbreeRay.hit.primID == RTC_INVALID_GEOMETRY_ID)
	{
		return false;
	}
	OutDistance = EmbreeRay.ray.tfar;
	OutNormal = FVector3f(EmbreeRay.GetHitNormal());
	return true;
}

struct FIntBox
{
	FIntBox()
		: Min(INT32_MAX)
		, Max(-INT32_MAX)
	{}

	FIntBox(const FIntVector& InMin, const FIntVector& InMax)
		: Min(InMin)
		, Max(InMax)
	{}

	void Init()
	{
		Min = FIntVector(INT32_MAX);
		Max = FIntVector(-INT32_MAX);
	}

	void Add(const FIntVector& Point)
	{
		Min = FIntVector(FMath::Min(Min.X, Point.X), FMath::Min(Min.Y, Point.Y), FMath::Min(Min.Z, Point.Z));
		Max = FIntVector(FMath::Max(Max.X, Point.X), FMath::Max(Max.Y, Point.Y), FMath::Max(Max.Z, Point.Z));
	}

	FIntVector2 GetFaceXY() const
	{
		return FIntVector2(Max.X + 1 - Min.X, Max.Y + 1 - Min.Y);
	}

	int32 GetFaceArea() const
	{
		return (Max.X + 1 - Min.X) * (Max.Y + 1 - Min.Y);
	}

	bool Contains(const FIntBox& Other) const
	{
		if (Other.Min.X >= Min.X && Other.Max.X <= Max.X
			&& Other.Min.Y >= Min.Y && Other.Max.Y <= Max.Y
			&& Other.Min.Z >= Min.Z && Other.Max.Z <= Max.Z)
		{
			return true;
		}

		return false;
	}

	FIntVector GetAxisDistanceFromBox(const FIntBox& Box)
	{
		const FIntVector CenterDelta2 = (Max - Min) - (Box.Max - Box.Min);
		const FIntVector ExtentSum2 = (Max + Min) + (Box.Max + Box.Min);

		FIntVector AxisDistance;
		AxisDistance.X = FMath::Max(FMath::Abs(CenterDelta2.X) - ExtentSum2.X, 0) / 2;
		AxisDistance.Y = FMath::Max(FMath::Abs(CenterDelta2.Y) - ExtentSum2.Y, 0) / 2;
		AxisDistance.Z = FMath::Max(FMath::Abs(CenterDelta2.Z) - ExtentSum2.Z, 0) / 2;
		return AxisDistance;
	}

	FIntVector GetAxisDistanceFromPoint(const FIntVector& Point)
	{
		FIntVector AxisDistance;
		AxisDistance.X = FMath::Max(FMath::Max(Min.X - Point.X, Point.X - Max.X), 0);
		AxisDistance.Y = FMath::Max(FMath::Max(Min.Y - Point.Y, Point.Y - Max.Y), 0);
		AxisDistance.Z = FMath::Max(FMath::Max(Min.Z - Point.Z, Point.Z - Max.Z), 0);
		return AxisDistance;
	}

	FVector3f GetCenter() const
	{
		return FVector3f(Max + Min) * 0.5f;
	}

	FIntVector Min;
	FIntVector Max;
};

#if USE_EMBREE

typedef uint16 FSurfelIndex;
constexpr FSurfelIndex INVALID_SURFEL_INDEX = UINT16_MAX;

struct FSurfel
{
	FIntVector Coord;

	// Card's min near plane distance from this surfel
	int32 MinRayZ;

	// Percentage of rays which hit something in this cell
	float Coverage;

	// Coverage weighted by the visibility of this surfel from outside the mesh, decides how important is to cover this surfel
	float WeightedCoverage;
};

struct FSurfelScenePerDirection
{
	TArray<FSurfel> Surfels;
	FLumenCardBuildDebugData DebugData;

	void Init()
	{
		DebugData.Init();
		Surfels.Reset();
	}
};

struct FSurfelScene
{
	FSurfelScenePerDirection Directions[MeshCardGen::NumAxisAlignedDirections];
	int32 NumSurfels = 0;
};

struct FAxisAlignedDirectionBasis
{
	FMatrix44f LocalToWorldRotation;
	FVector3f LocalToWorldOffset;
	FIntVector VolumeSize;
	float VoxelSize;

	FVector3f TransformSurfel(FIntVector SurfelCoord) const
	{
		return LocalToWorldRotation.TransformPosition(FVector3f(SurfelCoord.X + 0.5f, SurfelCoord.Y + 0.5f, SurfelCoord.Z)) * VoxelSize + LocalToWorldOffset;
	}
};

struct FClusteringParams
{
	float VoxelSize = 0.0f;
	float MinClusterCoverage = 0.0f;
	float MinOuterClusterCoverage = 0.0f;
	float MinDensityPerCluster = 0.0f;
	int32 MaxLumenMeshCards = 0;
	bool bDebug = false;
	bool bSingleThreadedBuild = true;

	FAxisAlignedDirectionBasis ClusterBasis[MeshCardGen::NumAxisAlignedDirections];
};

FVector3f AxisAlignedDirectionIndexToNormal(int32 AxisAlignedDirectionIndex)
{
	const int32 AxisIndex = AxisAlignedDirectionIndex / 2;

	FVector3f Normal(0.0f, 0.0f, 0.0f);
	Normal[AxisIndex] = AxisAlignedDirectionIndex & 1 ? 1.0f : -1.0f;
	return Normal;
}

class FSurfelCluster
{
public:
	FIntBox Bounds;
	TArray<FSurfelIndex> SurfelIndices;

	int32 NearPlane = 0;
	float Coverage = 0.0f;

	// Coverage weighted by visibility
	float WeightedCoverage = 0.0f;

	// Best surfels to add to this cluster
	FSurfelIndex BestSurfelIndex = INVALID_SURFEL_INDEX;
	float BestSurfelDistance = FLT_MAX;

	void Init(int32 InNearPlane)
	{
		Bounds.Init();
		SurfelIndices.Reset();
		NearPlane = InNearPlane;
		Coverage = 0.0f;
		WeightedCoverage = 0.0f;
		BestSurfelIndex = INVALID_SURFEL_INDEX;
		BestSurfelDistance = FLT_MAX;
	}

	bool IsValid(const FClusteringParams& ClusteringParams) const
	{
		return WeightedCoverage >= (NearPlane == 0 ? ClusteringParams.MinOuterClusterCoverage : ClusteringParams.MinClusterCoverage)
			&& GetDensity() > ClusteringParams.MinDensityPerCluster;
	}

	float GetDensity() const
	{
		const float Density = Coverage / (float)Bounds.GetFaceArea();
		return Density;
	}

	void AddSurfel(const FSurfelScenePerDirection& SurfelScene, FSurfelIndex SurfelToAddIndex);
};

void FSurfelCluster::AddSurfel(const FSurfelScenePerDirection& SurfelScene, FSurfelIndex SurfelIndex)
{
	const FSurfel& Surfel = SurfelScene.Surfels[SurfelIndex];
	if (Surfel.Coord.Z >= NearPlane && Surfel.MinRayZ <= NearPlane)
	{
		SurfelIndices.Add(SurfelIndex);
		Bounds.Add(Surfel.Coord);
		Coverage += Surfel.Coverage;
		WeightedCoverage += Surfel.WeightedCoverage;

		// Check if all surfels are visible after add
		check(NearPlane <= Bounds.Min.Z);
	}
}

struct FSurfelSample
{
	FVector3f Position;
	FVector3f Normal;
	int32 MinRayZ;
	int32 CellZ;
};

struct FSurfelVisibility
{
	float Visibility;
	bool bValid;
};

// Trace rays over the hemisphere and discard surfels which mostly hit back faces
FSurfelVisibility ComputeSurfelVisibility(
	const FGenerateCardMeshContext& Context,
	const TArray<FSurfelSample>& SurfelSamples,
	uint32 SurfelSamplesOffset,
	uint32 SurfelSamplesNum,
	const TArray<FVector3f>& RayDirectionsOverHemisphere,
	FLumenCardBuildDebugData& DebugData)
{
	uint32 SurfelSampleIndex = 0;
	uint32 NumHits = 0;
	uint32 NumBackFaceHits = 0;
	const float SurfaceRayBias = 0.1f;
	float VisibilitySum = 0.0f;

	for (int32 RayIndex = 0; RayIndex < RayDirectionsOverHemisphere.Num(); ++RayIndex)
	{
		const FSurfelSample& SurfelSample = SurfelSamples[SurfelSampleIndex + SurfelSamplesOffset];
		const FMatrix44f SurfaceBasis = GetTangentBasisFrisvad(SurfelSample.Normal);
		const FVector3f RayOrigin = SurfelSample.Position;
		const FVector3f RayDirection = SurfaceBasis.TransformVector(RayDirectionsOverHemisphere[RayIndex]);

		FEmbreeRay EmbreeRay;
		EmbreeRay.ray.org_x = RayOrigin.X;
		EmbreeRay.ray.org_y = RayOrigin.Y;
		EmbreeRay.ray.org_z = RayOrigin.Z;
		EmbreeRay.ray.dir_x = RayDirection.X;
		EmbreeRay.ray.dir_y = RayDirection.Y;
		EmbreeRay.ray.dir_z = RayDirection.Z;
		EmbreeRay.ray.tnear = SurfaceRayBias;
		EmbreeRay.ray.tfar = FLT_MAX;
		EmbreeRay.ray.mask = 0xFFFFFFFF;

#if USE_EMBREE_MAJOR_VERSION >= 4
		FEmbreeRayQueryContext EmbreeContext;
		rtcInitRayQueryContext(&EmbreeContext);
		RTCIntersectArguments args;
		rtcInitIntersectArguments(&args);
		args.context = &EmbreeContext;
		rtcIntersect1(Context.EmbreeScene.Scene, &EmbreeRay, &args);
#else
		FEmbreeIntersectionContext EmbreeContext;
		rtcInitIntersectContext(&EmbreeContext);
		rtcIntersect1(Context.EmbreeScene.Scene, &EmbreeContext, &EmbreeRay);
#endif

		if (EmbreeRay.hit.geomID != RTC_INVALID_GEOMETRY_ID && EmbreeRay.hit.primID != RTC_INVALID_GEOMETRY_ID)
		{
			++NumHits;
			if (FVector::DotProduct((FVector)RayDirection, (FVector)EmbreeRay.GetHitNormal()) > 0.0f && !EmbreeContext.IsHitTwoSided())
			{
				++NumBackFaceHits;
			}
			else
			{
				VisibilitySum += 0.0f;
			}
		}
		else
		{
			VisibilitySum += 1.0f;
		}

#if 0
		FLumenCardBuildDebugData::FRay& SurfelRay = DebugData.SurfelRays.AddDefaulted_GetRef();
		SurfelRay.RayStart = RayOrigin;
		SurfelRay.RayEnd = RayOrigin + RayDirection * (EmbreeRay.ray.tfar < FLT_MAX ? EmbreeRay.ray.tfar : 200.0f);
		SurfelRay.bHit = EmbreeRay.ray.tfar < FLT_MAX;
#endif

		SurfelSampleIndex = (SurfelSampleIndex + 1) % SurfelSamplesNum;
	}

	const bool bInsideGeometry =
		NumHits > 0.8f * RayDirectionsOverHemisphere.Num()
		&& NumBackFaceHits > 0.2f * RayDirectionsOverHemisphere.Num();

	FSurfelVisibility SurfelVisibility;
	SurfelVisibility.Visibility = VisibilitySum / RayDirectionsOverHemisphere.Num();
	SurfelVisibility.bValid = !bInsideGeometry;
	return SurfelVisibility;
}

// Whether anyone sees a room-side surfel (FRuntimeMeshGeometry::bCardsFromBothWindings): of rays
// over its hemisphere, at least a quarter leave the shell (open air: a freestanding wall's far
// face) or first reach a room surface facing back at it (a cottage roof above a room with no
// ceiling). A surfel right behind a room's own wall or ceiling (the ray meets that surface's back)
// or sealed inside the shell (the ray meets the shell) is seen by no one, and its room cards
// would only add surface-cache demand (#4095). Room rays start 5 cm behind the surfel, so a room
// surface coplanar with the shell, or a few centimetres beyond it, still counts as in front.
static bool IsSurfelSeen(
	const FGenerateCardMeshContext& Context,
	const TArray<FSurfelSample>& SurfelSamples,
	uint32 SurfelSamplesOffset,
	uint32 SurfelSamplesNum,
	const TArray<FVector3f>& RayDirectionsOverHemisphere)
{
	constexpr float RoomRayPullbackCm = 5.0f;
	constexpr float SurfaceRayBias = 0.1f;
	int32 NumSeen = 0;
	for (int32 RayIndex = 0; RayIndex < RayDirectionsOverHemisphere.Num(); ++RayIndex)
	{
		const FSurfelSample& Sample = SurfelSamples[SurfelSamplesOffset + RayIndex % SurfelSamplesNum];
		const FMatrix44f SurfaceBasis = GetTangentBasisFrisvad(Sample.Normal);
		const FVector3f Direction = SurfaceBasis.TransformVector(RayDirectionsOverHemisphere[RayIndex]);

		float ShellDistance = FLT_MAX;
		FVector3f ShellNormal;
		if (!TraceNearest(Context.EmbreeScene, Sample.Position, Direction, SurfaceRayBias, ShellDistance, ShellNormal))
		{
			ShellDistance = FLT_MAX;
		}
		float RoomDistance = 0.0f;
		FVector3f RoomNormal;
		if (Context.RoomScene &&
			TraceNearest(*Context.RoomScene, Sample.Position - Sample.Normal * RoomRayPullbackCm, Direction, 0.0f,
				RoomDistance, RoomNormal) &&
			RoomDistance - RoomRayPullbackCm < ShellDistance)
		{
			// A room surface facing the ray belongs to a room that sees this surfel.
			if (FVector3f::DotProduct(Direction, RoomNormal) < 0.0f)
			{
				++NumSeen;
			}
			continue;
		}
		if (ShellDistance == FLT_MAX)
		{
			++NumSeen;
		}
	}
	return NumSeen * 4 >= RayDirectionsOverHemisphere.Num();
}

/**
 * Voxelize mesh by casting multiple rays per cell
 */
void GenerateSurfelsForDirection(
	const FGenerateCardMeshContext& Context,
	const FAxisAlignedDirectionBasis& ClusterBasis,	
	const TArray<FVector3f>& RayDirectionsOverHemisphere,
	const FClusteringParams& ClusteringParams,
	FSurfelScenePerDirection& SurfelScenePerDirection)
{
	const float NormalWeightTreshold = GetCardNormalTreshold();
	const FVector3f RayDirection = ClusterBasis.LocalToWorldRotation.GetScaledAxis(EAxis::Type::Z);

	const uint32 NumSurfelSamples = 32;
	const uint32 MinSurfelSamples = 1;

	TArray<FSurfelSample> SurfelSamples;
	TArray<uint32> NumSurfelSamplesPerCell;
	TArray<uint32> SurfelSamplesOffsetPerCell;

	for (int32 CoordY = 0; CoordY < ClusterBasis.VolumeSize.Y; ++CoordY)
	{
		for (int32 CoordX = 0; CoordX < ClusterBasis.VolumeSize.X; ++CoordX)
		{
			SurfelSamples.Reset();
			NumSurfelSamplesPerCell.SetNum(ClusterBasis.VolumeSize.Z);
			SurfelSamplesOffsetPerCell.SetNum(ClusterBasis.VolumeSize.Z);
			for (int32 CoordZ = 0; CoordZ < ClusterBasis.VolumeSize.Z; ++CoordZ)
			{
				NumSurfelSamplesPerCell[CoordZ] = 0;
				SurfelSamplesOffsetPerCell[CoordZ] = 0;
			}

			// Trace multiple rays per cell and mark cells which need to spawn a surfel
			for (uint32 SampleIndex = 0; SampleIndex < NumSurfelSamples; ++SampleIndex)
			{
				FVector3f Jitter;
				Jitter.X = (SampleIndex + 0.5f) / NumSurfelSamples;
				Jitter.Y = (double)ReverseBits(SampleIndex) / (double)0x100000000LL;

				FVector3f RayOrigin = ClusterBasis.LocalToWorldRotation.TransformPosition(FVector3f(CoordX + Jitter.X, CoordY + Jitter.Y, 0.0f)) * ClusteringParams.VoxelSize + ClusterBasis.LocalToWorldOffset;

				// Need to pullback to make sure that ray will start outside of geometry, as voxels may be smaller than mesh 
				// due to voxel size rounding or they may start exactly at edge of geometry
				const float NearPlaneOffset = 2.0f * ClusteringParams.VoxelSize;
				RayOrigin -= RayDirection * NearPlaneOffset;

				// Cell index where any geometry was last found
				int32 LastHitCoordZ = -2;
				int32 SkipPrimId = RTC_INVALID_GEOMETRY_ID;
				float RayTNear = 0.0f;

				while (LastHitCoordZ + 1 < ClusterBasis.VolumeSize.Z)
				{
					FEmbreeRay EmbreeRay;
					EmbreeRay.ray.org_x = RayOrigin.X;
					EmbreeRay.ray.org_y = RayOrigin.Y;
					EmbreeRay.ray.org_z = RayOrigin.Z;
					EmbreeRay.ray.dir_x = RayDirection.X;
					EmbreeRay.ray.dir_y = RayDirection.Y;
					EmbreeRay.ray.dir_z = RayDirection.Z;
					EmbreeRay.ray.tnear = RayTNear;
					EmbreeRay.ray.tfar = FLT_MAX;
					EmbreeRay.ray.mask = 0xFFFFFFFF;

#if USE_EMBREE_MAJOR_VERSION >= 4
					FEmbreeRayQueryContext EmbreeContext;
					rtcInitRayQueryContext(&EmbreeContext);
					EmbreeContext.SkipPrimId = SkipPrimId;
					RTCIntersectArguments args;
					rtcInitIntersectArguments(&args);
					args.context = &EmbreeContext;
					rtcIntersect1(Context.EmbreeScene.Scene, &EmbreeRay, &args);
#else
					FEmbreeIntersectionContext EmbreeContext;
					rtcInitIntersectContext(&EmbreeContext);
					EmbreeContext.SkipPrimId = SkipPrimId;
					rtcIntersect1(Context.EmbreeScene.Scene, &EmbreeContext, &EmbreeRay);
#endif

					if (EmbreeRay.hit.geomID != RTC_INVALID_GEOMETRY_ID && EmbreeRay.hit.primID != RTC_INVALID_GEOMETRY_ID)
					{
						const int32 HitCoordZ = FMath::Clamp((EmbreeRay.ray.tfar - NearPlaneOffset) / ClusteringParams.VoxelSize, 0, ClusterBasis.VolumeSize.Z - 1);

						FVector SurfaceNormal = (FVector)EmbreeRay.GetHitNormal();
						float NdotD = FVector::DotProduct((FVector)-RayDirection, SurfaceNormal);

						// Handle two sided hits
						if (NdotD < 0.0f && EmbreeContext.IsHitTwoSided())
						{
							NdotD = -NdotD;
							SurfaceNormal = -SurfaceNormal;
						}

						const bool bPassProjectionTest = NdotD >= NormalWeightTreshold;
						if (bPassProjectionTest && HitCoordZ >= 0 && HitCoordZ > LastHitCoordZ + 1 && HitCoordZ < ClusterBasis.VolumeSize.Z)
						{
							FSurfelSample& SurfelSample = SurfelSamples.AddDefaulted_GetRef();
							SurfelSample.Position = RayOrigin + RayDirection * EmbreeRay.ray.tfar;
							SurfelSample.Normal = (FVector3f)SurfaceNormal;
							SurfelSample.CellZ = HitCoordZ;
							SurfelSample.MinRayZ = 0;

							if (LastHitCoordZ >= 0)
							{
								SurfelSample.MinRayZ = FMath::Max(SurfelSample.MinRayZ, LastHitCoordZ + 1);
							}
						}

						// Move ray to the next intersection
						LastHitCoordZ = HitCoordZ;
						// Sometimes EmbreeRay.ray.tnear was further than EmbreeRay.ray.tfar causing an infinite loop
						const float SafeTFar = FMath::Max(EmbreeRay.ray.tfar, EmbreeRay.ray.tnear);
						RayTNear = std::nextafter(FMath::Max(NearPlaneOffset + (LastHitCoordZ + 1) * ClusteringParams.VoxelSize, SafeTFar), std::numeric_limits<float>::infinity());
						SkipPrimId = EmbreeRay.hit.primID;
					}
					else
					{
						break;
					}
				}
			}

			// Sort surfel candidates and compact arrays
			{
				struct FSortByZ
				{
					FORCEINLINE bool operator()(const FSurfelSample& A, const FSurfelSample& B) const
					{
						if (A.CellZ != B.CellZ)
						{
							return A.CellZ < B.CellZ;
						}

						if (A.MinRayZ != B.MinRayZ)
						{
							return A.MinRayZ > B.MinRayZ;
						}

						if (A.Position.X != B.Position.X)
						{
							return A.Position.X < B.Position.X;
						}

						if (A.Position.Y != B.Position.Y)
						{
							return A.Position.Y < B.Position.Y;
						}

						return A.Position.Z < B.Position.Z;
					}
				};

				SurfelSamples.Sort(FSortByZ());

				for (int32 SampleIndex = 0; SampleIndex < SurfelSamples.Num(); ++SampleIndex)
				{
					const FSurfelSample& SurfelSample = SurfelSamples[SampleIndex];
					++NumSurfelSamplesPerCell[SurfelSample.CellZ];
				}

				for (int32 CoordZ = 1; CoordZ < ClusterBasis.VolumeSize.Z; ++CoordZ)
				{
					SurfelSamplesOffsetPerCell[CoordZ] = SurfelSamplesOffsetPerCell[CoordZ - 1] + NumSurfelSamplesPerCell[CoordZ - 1];
				}
			}

			// Convert surfel candidates into actual surfels
			for (int32 CoordZ = 0; CoordZ < ClusterBasis.VolumeSize.Z; ++CoordZ)
			{
				const int32 CellNumSurfelSamples = NumSurfelSamplesPerCell[CoordZ];
				const int32 CellSurfelSamplesOffset = SurfelSamplesOffsetPerCell[CoordZ];

				int32 SurfelSampleSpanBegin = 0;
				int32 SurfelSampleSpanSize = 0;

				bool bAnySurfelAdded = false;
				while (SurfelSampleSpanBegin + 1 < CellNumSurfelSamples)
				{
					// Find continuous spans of equal MinRayZ
					// Every such span will spawn one surfel
					SurfelSampleSpanSize = 0;
					for (int32 SampleIndex = SurfelSampleSpanBegin; SampleIndex < CellNumSurfelSamples; ++SampleIndex)
					{
						if (SurfelSamples[SampleIndex].MinRayZ == SurfelSamples[SurfelSampleSpanBegin].MinRayZ)
						{
							++SurfelSampleSpanSize;
						}
						else
						{
							break;
						}
					}

					if (SurfelSampleSpanSize >= MinSurfelSamples)
					{
						FSurfelVisibility SurfelVisibility = ComputeSurfelVisibility(
							Context,
							SurfelSamples,
							CellSurfelSamplesOffset + SurfelSampleSpanBegin,
							SurfelSampleSpanSize,
							RayDirectionsOverHemisphere,
							SurfelScenePerDirection.DebugData);

						const float Coverage = SurfelSampleSpanSize / float(NumSurfelSamples);

						if (SurfelVisibility.bValid && Context.bKeepOnlySeenSurfels)
						{
							SurfelVisibility.bValid = IsSurfelSeen(Context, SurfelSamples,
								CellSurfelSamplesOffset + SurfelSampleSpanBegin, SurfelSampleSpanSize,
								RayDirectionsOverHemisphere);
						}

						if (SurfelVisibility.bValid)
						{
							const int32 MedianMinRayZ = SurfelSamples[CellSurfelSamplesOffset + SurfelSampleSpanBegin].MinRayZ;

							FSurfel& Surfel = SurfelScenePerDirection.Surfels.AddDefaulted_GetRef();
							Surfel.Coord = FIntVector(CoordX, CoordY, CoordZ);
							Surfel.MinRayZ = MedianMinRayZ;
							Surfel.Coverage = Coverage;
							Surfel.WeightedCoverage = Coverage * (SurfelVisibility.Visibility + 1.0f);
							check(Surfel.Coord.Z > Surfel.MinRayZ || Surfel.MinRayZ == 0);
						}

						if (ClusteringParams.bDebug)
						{
							FLumenCardBuildDebugData::FSurfel& DebugSurfel = SurfelScenePerDirection.DebugData.Surfels.AddDefaulted_GetRef();
							DebugSurfel.Position = ClusterBasis.TransformSurfel(FIntVector(CoordX, CoordY, CoordZ));
							DebugSurfel.Normal = -RayDirection;
							DebugSurfel.Coverage = Coverage;
							DebugSurfel.Visibility = SurfelVisibility.Visibility;
							DebugSurfel.SourceSurfelIndex = SurfelScenePerDirection.Surfels.Num() - 1;
							DebugSurfel.Type = SurfelVisibility.bValid ? FLumenCardBuildDebugData::ESurfelType::Valid : FLumenCardBuildDebugData::ESurfelType::Invalid;
							bAnySurfelAdded = true;
						}
					}

					SurfelSampleSpanBegin += SurfelSampleSpanSize;
				}

#define DEBUG_ADD_ALL_SURFELS 0
#if DEBUG_ADD_ALL_SURFELS
				if (ClusteringParams.bDebug && !bAnySurfelAdded)
				{
					FLumenCardBuildDebugData::FSurfel& DebugSurfel = SurfelScenePerDirection.DebugData.Surfels.AddDefaulted_GetRef();
					DebugSurfel.Position = ClusterBasis.TransformSurfel(FIntVector(CoordX, CoordY, CoordZ));
					DebugSurfel.Normal = -RayDirection;
					DebugSurfel.Coverage = 1.0f;
					DebugSurfel.Visibility = 1.0f;
					DebugSurfel.SourceSurfelIndex = SurfelScenePerDirection.Surfels.Num() - 1;
					DebugSurfel.Type = FLumenCardBuildDebugData::ESurfelType::Invalid;
				}
#endif
			}
		}
	}
}

void InitClusteringParams(FClusteringParams& ClusteringParams, const FBox& MeshCardsBounds, int32 MaxVoxels, int32 MaxLumenMeshCards)
{
	const float TargetVoxelSize = 10.0f;

	const FVector3f MeshCardsBoundsSize = 2.0f * (FVector3f)MeshCardsBounds.GetExtent();
	const float MaxMeshCardsBounds = MeshCardsBoundsSize.GetMax();

	// Target object space detail size
	const float MaxSizeInVoxels = FMath::Clamp(MaxMeshCardsBounds / TargetVoxelSize + 0.5f, 1, MaxVoxels);
	const float VoxelSize = FMath::Max(TargetVoxelSize, MaxMeshCardsBounds / MaxSizeInVoxels);

	FIntVector SizeInVoxels;
	SizeInVoxels.X = FMath::Clamp(FMath::RoundToFloat(MeshCardsBoundsSize.X / VoxelSize), 1, MaxVoxels);
	SizeInVoxels.Y = FMath::Clamp(FMath::RoundToFloat(MeshCardsBoundsSize.Y / VoxelSize), 1, MaxVoxels);
	SizeInVoxels.Z = FMath::Clamp(FMath::RoundToFloat(MeshCardsBoundsSize.Z / VoxelSize), 1, MaxVoxels);

	const FVector3f VoxelBoundsCenter = (FVector3f)MeshCardsBounds.GetCenter();
	const FVector3f VoxelBoundsExtent = FVector3f(SizeInVoxels) * VoxelSize * 0.5f;
	const FVector3f VoxelBoundsMin = VoxelBoundsCenter - VoxelBoundsExtent;
	const FVector3f VoxelBoundsMax = VoxelBoundsCenter + VoxelBoundsExtent;

	for (int32 AxisAlignedDirectionIndex = 0; AxisAlignedDirectionIndex < MeshCardGen::NumAxisAlignedDirections; ++AxisAlignedDirectionIndex)
	{
		FAxisAlignedDirectionBasis& ClusterBasis = ClusteringParams.ClusterBasis[AxisAlignedDirectionIndex];
		ClusterBasis.VoxelSize = VoxelSize;

		FVector3f XAxis = FVector3f(1.0f, 0.0f, 0.0f);
		FVector3f YAxis = FVector3f(0.0f, 1.0f, 0.0f);
		switch (AxisAlignedDirectionIndex / 2)
		{
		case 0:
			XAxis = FVector3f(0.0f, 1.0f, 0.0f);
			YAxis = FVector3f(0.0f, 0.0f, 1.0f);
			break;

		case 1:
			XAxis = FVector3f(1.0f, 0.0f, 0.0f);
			YAxis = FVector3f(0.0f, 0.0f, 1.0f);
			break;

		case 2:
			XAxis = FVector3f(1.0f, 0.0f, 0.0f);
			YAxis = FVector3f(0.0f, 1.0f, 0.0f);
			break;
		}

		FVector3f ZAxis = AxisAlignedDirectionIndexToNormal(AxisAlignedDirectionIndex);

		ClusterBasis.LocalToWorldRotation = FMatrix44f(XAxis, YAxis, -ZAxis, FVector3f::ZeroVector);

		ClusterBasis.LocalToWorldOffset = VoxelBoundsMin;
		if (AxisAlignedDirectionIndex & 1)
		{
			ClusterBasis.LocalToWorldOffset[AxisAlignedDirectionIndex / 2] = VoxelBoundsMax[AxisAlignedDirectionIndex / 2];
		}

		switch (AxisAlignedDirectionIndex / 2)
		{
		case 0:
			ClusterBasis.VolumeSize.X = SizeInVoxels.Y;
			ClusterBasis.VolumeSize.Y = SizeInVoxels.Z;
			ClusterBasis.VolumeSize.Z = SizeInVoxels.X;
			break;

		case 1:
			ClusterBasis.VolumeSize.X = SizeInVoxels.X;
			ClusterBasis.VolumeSize.Y = SizeInVoxels.Z;
			ClusterBasis.VolumeSize.Z = SizeInVoxels.Y;
			break;

		case 2:
			ClusterBasis.VolumeSize.X = SizeInVoxels.X;
			ClusterBasis.VolumeSize.Y = SizeInVoxels.Y;
			ClusterBasis.VolumeSize.Z = SizeInVoxels.Z;
			break;
		}
	}

	const float AverageFaceArea = 2.0f * (SizeInVoxels.X * SizeInVoxels.Y + SizeInVoxels.X * SizeInVoxels.Z + SizeInVoxels.Y * SizeInVoxels.Z) / 6.0f;

	ClusteringParams.VoxelSize = VoxelSize;
	ClusteringParams.MinDensityPerCluster = GetCardMinDensity();
	ClusteringParams.MinDensityPerCluster = GetCardMinDensity() / 3.0f;
	ClusteringParams.MinClusterCoverage = 15.0f;
	ClusteringParams.MinOuterClusterCoverage = FMath::Min(ClusteringParams.MinClusterCoverage, 0.5f * AverageFaceArea);
	ClusteringParams.MaxLumenMeshCards = MaxLumenMeshCards;
	ClusteringParams.bDebug = GetCardDebugMode();
	// Vendored: the engine built the six directions in parallel on the task graph. Here every
	// build already runs on the bounded, lowest-priority representation pool (or under the
	// precompute walker's own fan-out), so the per-direction fan-out only multiplied the core
	// count a cold first visit could occupy. One build, one core.
	ClusteringParams.bSingleThreadedBuild = true;
}

// ReversedContext (nullable) is the same mesh with every triangle's winding reversed, in its own
// embree scene (FRuntimeMeshGeometry::bCardsFromBothWindings): its surfels join each direction's
// list, so the clustering below sees the faces of both windings, each traced one-sided.
void InitSurfelScene(
	const FGenerateCardMeshContext& Context,
	const FGenerateCardMeshContext* ReversedContext,
	const FBox& MeshCardsBounds,
	int32 MaxLumenMeshCards,
	uint8 CardDirectionMask,
	FSurfelScene& SurfelScene,
	FClusteringParams& ClusteringParams)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(GenerateSurfels);

	if (Context.EmbreeScene.NumTrianglesTotal == 0)
	{
		return;
	}

	// Generate random ray directions over a hemisphere
	constexpr uint32 NumRayDirectionsOverHemisphere = 32;
	TArray<FVector3f> RayDirectionsOverHemisphere;
	{
		FRandomStream RandomStream(0);
		GenerateStratifiedUniformHemisphereSamples(NumRayDirectionsOverHemisphere, RandomStream, RayDirectionsOverHemisphere);
	}

	const int32 DebugSurfelDirection = GetCardDebugSurfelDirection();

	// Limit max number of surfels to prevent generation time from exploding, as dense two sided meshes can generate many more surfels than simple walls
	int32 TargetNumSufels = 10000;
	float MaxVoxels = 64;

	do
	{
		InitClusteringParams(ClusteringParams, MeshCardsBounds, MaxVoxels, MaxLumenMeshCards);

		ParallelFor(TEXT("InitSurfelScene.PF"), MeshCardGen::NumAxisAlignedDirections, 1,
			[&](int32 AxisAlignedDirectionIndex)
			{
				// A direction outside the caller's mask gets no surfels, so no cluster and no
				// card (issue #1177: the terrain heightsheet drops its never-sampled underside).
				// #7307: an exiting engine skips the rest; GenerateCardRepresentationDataImpl discards it.
				const bool bDirectionWanted = (CardDirectionMask & (1u << AxisAlignedDirectionIndex)) != 0
					&& !MattekarMeshRepresentation::AreRepresentationBuildsStoppedForExit();
				if (bDirectionWanted &&(DebugSurfelDirection < 0 || DebugSurfelDirection == AxisAlignedDirectionIndex))
				{
					FSurfelScenePerDirection& SurfelScenePerDirection = SurfelScene.Directions[AxisAlignedDirectionIndex];
					SurfelScenePerDirection.Init();

					GenerateSurfelsForDirection(
						Context,
						ClusteringParams.ClusterBasis[AxisAlignedDirectionIndex],
						RayDirectionsOverHemisphere,
						ClusteringParams,
						SurfelScenePerDirection
					);
					if (ReversedContext)
					{
						GenerateSurfelsForDirection(
							*ReversedContext,
							ClusteringParams.ClusterBasis[AxisAlignedDirectionIndex],
							RayDirectionsOverHemisphere,
							ClusteringParams,
							SurfelScenePerDirection
						);
					}
				}
			}, ClusteringParams.bSingleThreadedBuild ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);

		SurfelScene.NumSurfels = 0;
		for (const FSurfelScenePerDirection& SurfelScenePerDirection : SurfelScene.Directions)
		{
			SurfelScene.NumSurfels += SurfelScenePerDirection.Surfels.Num();
		}

		MaxVoxels = MaxVoxels / 2;
	} while (SurfelScene.NumSurfels > TargetNumSufels && MaxVoxels > 1);

	if (ClusteringParams.bDebug)
	{
		for (int32 AxisAlignedDirectionIndex = 0; AxisAlignedDirectionIndex < MeshCardGen::NumAxisAlignedDirections; ++AxisAlignedDirectionIndex)
		{
			FLumenCardBuildDebugData& MergedDebugData = Context.OutData.MeshCardsBuildData.DebugData;
			FLumenCardBuildDebugData& DirectionDebugData = SurfelScene.Directions[AxisAlignedDirectionIndex].DebugData;

			const int32 SurfelOffset = MergedDebugData.Surfels.Num();

			MergedDebugData.Surfels.Append(DirectionDebugData.Surfels);
			MergedDebugData.SurfelRays.Append(DirectionDebugData.SurfelRays);

			for (FSurfelIndex SurfelIndex = SurfelOffset; SurfelIndex < MergedDebugData.Surfels.Num(); ++SurfelIndex)
			{
				MergedDebugData.Surfels[SurfelIndex].SourceSurfelIndex += SurfelOffset;
			}
		}
	}
}

struct FMeshCardsPerDirection
{
	TArray<FSurfelCluster> Clusters;
};

struct FMeshCards
{
	FMeshCardsPerDirection Directions[MeshCardGen::NumAxisAlignedDirections];
	float WeightedSurfaceCoverage = 0.0f;
	float SurfaceArea = 0.0f;
	int32 NumSurfels = 0;
	int32 NumClusters = 0;
};

void UpdateMeshCardsCoverage(const FSurfelScene& SurfelScene, const FClusteringParams& ClusteringParams, FMeshCards& MeshCards)
{
	MeshCards.WeightedSurfaceCoverage = 0.0f;
	MeshCards.SurfaceArea = 0.0f;
	MeshCards.NumSurfels = 0;
	MeshCards.NumClusters = 0;

	for (int32 AxisAlignedDirectionIndex = 0; AxisAlignedDirectionIndex < MeshCardGen::NumAxisAlignedDirections; ++AxisAlignedDirectionIndex)
	{
		TArray<FSurfelCluster>& Clusters = MeshCards.Directions[AxisAlignedDirectionIndex].Clusters;
		const TArray<FSurfel>& Surfels = SurfelScene.Directions[AxisAlignedDirectionIndex].Surfels;

		for (FSurfelCluster& Cluster : Clusters)
		{
			MeshCards.WeightedSurfaceCoverage += Cluster.WeightedCoverage;
			MeshCards.SurfaceArea += Cluster.Bounds.GetFaceArea();
		}

		MeshCards.NumSurfels += Surfels.Num();
		MeshCards.NumClusters += Clusters.Num();
	}
}

/**
 * Assign surfels to a single cluster
 */
void BuildCluster(
	int32 NearPlane,
	const FSurfelScenePerDirection& SurfelScene,
	TBitArray<>& SurfelAssignedToAnyCluster,
	FSurfelCluster& Cluster)
{
	Cluster.Init(NearPlane);

	for (int32 SurfelIndex = 0; SurfelIndex < SurfelScene.Surfels.Num(); ++SurfelIndex)
	{
		if (!SurfelAssignedToAnyCluster[SurfelIndex])
		{
			Cluster.AddSurfel(SurfelScene, SurfelIndex);
		}
	}
}

/**
 * Add cluster to the cluster list
 */
void CommitCluster(TArray<FSurfelCluster>& Clusters, TBitArray<>& SurfelAssignedToAnyCluster, FSurfelCluster const& Cluster)
{
	for (int32 SurfelIndex : Cluster.SurfelIndices)
	{
		SurfelAssignedToAnyCluster[SurfelIndex] = true;
	}
	Clusters.Add(Cluster);
}

/**
 * Sort clusters by importance and limit number of clusters based on the set target
 */
void LimitClusters(const FClusteringParams& ClusteringParams, const FSurfelScene& SurfelScene, FMeshCards& MeshCards)
{
	int32 NumClusters = 0;

	for (int32 AxisAlignedDirectionIndex = 0; AxisAlignedDirectionIndex < MeshCardGen::NumAxisAlignedDirections; ++AxisAlignedDirectionIndex)
	{
		TArray<FSurfelCluster>& Clusters = MeshCards.Directions[AxisAlignedDirectionIndex].Clusters;
		const TArray<FSurfel>& Surfels = SurfelScene.Directions[AxisAlignedDirectionIndex].Surfels;

		struct FSortByClusterWeightedCoverage
		{
			FORCEINLINE bool operator()(const FSurfelCluster& A, const FSurfelCluster& B) const
			{
				if (A.WeightedCoverage != B.WeightedCoverage)
				{
					return A.WeightedCoverage > B.WeightedCoverage;
				}

				const FVector3f CenterA = A.Bounds.GetCenter();
				const FVector3f CenterB = B.Bounds.GetCenter();
				
				if (CenterA.X != CenterB.X)
				{
					return CenterA.X < CenterB.X;
				}

				if (CenterA.Y != CenterB.Y)
				{
					return CenterA.Y < CenterB.Y;
				}

				return CenterA.Z < CenterB.Z;
			}
		};

		Clusters.Sort(FSortByClusterWeightedCoverage());
		NumClusters += Clusters.Num();
	}

	while (NumClusters > ClusteringParams.MaxLumenMeshCards)
	{
		float SmallestClusterWeightedCoverage = FLT_MAX;
		int32 SmallestClusterDirectionIndex = 0;

		for (int32 AxisAlignedDirectionIndex = 0; AxisAlignedDirectionIndex < MeshCardGen::NumAxisAlignedDirections; ++AxisAlignedDirectionIndex)
		{
			const TArray<FSurfelCluster>& Clusters = MeshCards.Directions[AxisAlignedDirectionIndex].Clusters;
			if (Clusters.Num() > 0)
			{
				const FSurfelCluster& Cluster = Clusters.Last();
				if (Cluster.WeightedCoverage < SmallestClusterWeightedCoverage)
				{
					SmallestClusterDirectionIndex = AxisAlignedDirectionIndex;
					SmallestClusterWeightedCoverage = Cluster.WeightedCoverage;
				}
			}
		}

		FMeshCardsPerDirection& MeshCardsPerDirection = MeshCards.Directions[SmallestClusterDirectionIndex];
		MeshCardsPerDirection.Clusters.Pop();
		--NumClusters;
	}
}

/**
 * Cover mesh using a set of clusters(cards)
 */
void BuildSurfelClusters(const FBox& MeshBounds, const FGenerateCardMeshContext& Context, const FSurfelScene& SurfelScene, const FClusteringParams& ClusteringParams, FMeshCards& MeshCards)
{
	TBitArray<> SurfelAssignedToAnyClusterArray[MeshCardGen::NumAxisAlignedDirections];
	for (int32 AxisAlignedDirectionIndex = 0; AxisAlignedDirectionIndex < MeshCardGen::NumAxisAlignedDirections; ++AxisAlignedDirectionIndex)
	{
		SurfelAssignedToAnyClusterArray[AxisAlignedDirectionIndex].Init(false, SurfelScene.Directions[AxisAlignedDirectionIndex].Surfels.Num());
	}

	ParallelFor(TEXT("BuildMeshCards.PF"), MeshCardGen::NumAxisAlignedDirections, 1,
		[&](int32 AxisAlignedDirectionIndex)
		{
			if (MattekarMeshRepresentation::AreRepresentationBuildsStoppedForExit())
			{
				return; // #7307: discarded by GenerateCardRepresentationDataImpl
			}
			const FSurfelScenePerDirection& SurfelScenePerDirection = SurfelScene.Directions[AxisAlignedDirectionIndex];
			TArray<FSurfelCluster>& Clusters = MeshCards.Directions[AxisAlignedDirectionIndex].Clusters;
			TBitArray<>& SurfelAssignedToAnyCluster = SurfelAssignedToAnyClusterArray[AxisAlignedDirectionIndex];
			const FAxisAlignedDirectionBasis& ClusterBasis = ClusteringParams.ClusterBasis[AxisAlignedDirectionIndex];

			FSurfelCluster TempCluster;
			BuildCluster(/*NearPlane*/ 0, SurfelScenePerDirection, SurfelAssignedToAnyCluster, TempCluster);

			if (TempCluster.IsValid(ClusteringParams))
			{
				CommitCluster(Clusters, SurfelAssignedToAnyCluster, TempCluster);
			}

			// Assume that two sided is foliage and revert to a simpler box projection
			if (!Context.EmbreeScene.bMostlyTwoSided)
			{
				FSurfelCluster BestCluster;

				bool bCanAddCluster = true;
				while (bCanAddCluster)
				{
					BestCluster.Init(-1);

					for (int32 NearPlane = 1; NearPlane < ClusterBasis.VolumeSize.Z; ++NearPlane)
					{
						BuildCluster(NearPlane, SurfelScenePerDirection, SurfelAssignedToAnyCluster, TempCluster);

						if (TempCluster.IsValid(ClusteringParams) && TempCluster.WeightedCoverage > BestCluster.WeightedCoverage)
						{
							BestCluster = TempCluster;
						}
					}

					bCanAddCluster = BestCluster.IsValid(ClusteringParams);
					if (bCanAddCluster)
					{
						CommitCluster(Clusters, SurfelAssignedToAnyCluster, BestCluster);
					}
				}
			}

		}, ClusteringParams.bSingleThreadedBuild ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);

	LimitClusters(ClusteringParams, SurfelScene, MeshCards);
}

void SerializeLOD(
	const FGenerateCardMeshContext& Context,
	const FClusteringParams& ClusteringParams,
	const FSurfelScene& SurfelScene,
	FMeshCards const& MeshCards,
	const FBox& MeshCardsBounds,
	FMeshCardsBuildData& MeshCardsBuildData)
{
	int32 SourceSurfelOffset = 0;

	for (int32 AxisAlignedDirectionIndex = 0; AxisAlignedDirectionIndex < MeshCardGen::NumAxisAlignedDirections; ++AxisAlignedDirectionIndex)
	{
		const FAxisAlignedDirectionBasis& ClusterBasis = ClusteringParams.ClusterBasis[AxisAlignedDirectionIndex];
		const FSurfelScenePerDirection& SurfelScenePerDirection = SurfelScene.Directions[AxisAlignedDirectionIndex];
		const TArray<FSurfel>& Surfels = SurfelScenePerDirection.Surfels;
		const TArray<FSurfelCluster>& Clusters = MeshCards.Directions[AxisAlignedDirectionIndex].Clusters;

		TBitArray<> DebugSurfelInCluster;
		TBitArray<> DebugSurfelInAnyCluster(false, Surfels.Num());

		const FBox3f LocalMeshCardsBounds = FBox3f(MeshCardsBounds.ShiftBy((FVector)-ClusterBasis.LocalToWorldOffset).TransformBy(FMatrix(ClusterBasis.LocalToWorldRotation.GetTransposed())));

		for (const FSurfelCluster& Cluster : Clusters)
		{
			// Set card to cover voxels, with a 0.5 voxel margin for the near/far plane
			FVector3f ClusterBoundsMin = (FVector3f(Cluster.Bounds.Min) - FVector3f(0.0f, 0.0f, 0.5f)) * ClusteringParams.VoxelSize;
			FVector3f ClusterBoundsMax = (FVector3f(Cluster.Bounds.Max) + FVector3f(1.0f, 1.0f, 1.5f)) * ClusteringParams.VoxelSize;

			// Clamp to mesh bounds
			// Leave small margin for Z as LOD/displacement may move it outside of bounds
			static float MarginZ = 10.0f;
			ClusterBoundsMin.X = FMath::Max(ClusterBoundsMin.X, LocalMeshCardsBounds.Min.X);
			ClusterBoundsMin.Y = FMath::Max(ClusterBoundsMin.Y, LocalMeshCardsBounds.Min.Y);
			ClusterBoundsMin.Z = FMath::Max(ClusterBoundsMin.Z, LocalMeshCardsBounds.Min.Z - MarginZ);
			ClusterBoundsMax.X = FMath::Min(ClusterBoundsMax.X, LocalMeshCardsBounds.Max.X);
			ClusterBoundsMax.Y = FMath::Min(ClusterBoundsMax.Y, LocalMeshCardsBounds.Max.Y);
			ClusterBoundsMax.Z = FMath::Min(ClusterBoundsMax.Z, LocalMeshCardsBounds.Max.Z + MarginZ);

			const FVector3f ClusterBoundsOrigin = (ClusterBoundsMax + ClusterBoundsMin) * 0.5f;
			const FVector3f ClusterBoundsExtent = (ClusterBoundsMax - ClusterBoundsMin) * 0.5f;
			const FVector3f MeshClusterBoundsOrigin = ClusterBasis.LocalToWorldRotation.TransformPosition(ClusterBoundsOrigin) + ClusterBasis.LocalToWorldOffset;

			FLumenCardBuildData BuiltData;
			BuiltData.OBB.Origin = MeshClusterBoundsOrigin;
			BuiltData.OBB.Extent = ClusterBoundsExtent;
			BuiltData.OBB.AxisX = ClusterBasis.LocalToWorldRotation.GetScaledAxis(EAxis::X);
			BuiltData.OBB.AxisY = ClusterBasis.LocalToWorldRotation.GetScaledAxis(EAxis::Y);
			BuiltData.OBB.AxisZ = -ClusterBasis.LocalToWorldRotation.GetScaledAxis(EAxis::Z);
			BuiltData.AxisAlignedDirectionIndex = AxisAlignedDirectionIndex;
			MeshCardsBuildData.CardBuildData.Add(BuiltData);

			if (ClusteringParams.bDebug)
			{
				DebugSurfelInCluster.Reset();
				DebugSurfelInCluster.Add(false, Surfels.Num());

				FLumenCardBuildDebugData::FSurfelCluster& DebugCluster = MeshCardsBuildData.DebugData.Clusters.AddDefaulted_GetRef();
				DebugCluster.Surfels.Reserve(DebugCluster.Surfels.Num() + Surfels.Num());

				for (FSurfelIndex SurfelIndex : Cluster.SurfelIndices)
				{
					FLumenCardBuildDebugData::FSurfel DebugSurfel;
					DebugSurfel.Position = ClusterBasis.TransformSurfel(Surfels[SurfelIndex].Coord);
					DebugSurfel.Normal = AxisAlignedDirectionIndexToNormal(AxisAlignedDirectionIndex);
					DebugSurfel.SourceSurfelIndex = SourceSurfelOffset + SurfelIndex;
					DebugSurfel.Type = FLumenCardBuildDebugData::ESurfelType::Cluster;
					DebugCluster.Surfels.Add(DebugSurfel);

					const int32 SurfelMinRayZ = Surfels[SurfelIndex].MinRayZ;
					if (SurfelMinRayZ > 0)
					{
						FIntVector MinRayZCoord = Surfels[SurfelIndex].Coord;
						MinRayZCoord.Z = SurfelMinRayZ;

						FLumenCardBuildDebugData::FRay DebugRay;
						DebugRay.RayStart = DebugSurfel.Position;
						DebugRay.RayEnd = ClusterBasis.TransformSurfel(MinRayZCoord);
						DebugRay.bHit = false;
						DebugCluster.Rays.Add(DebugRay);
					}

					DebugSurfelInAnyCluster[SurfelIndex] = true;
					DebugSurfelInCluster[SurfelIndex] = true;
				}

				for (FSurfelIndex SurfelIndex = 0; SurfelIndex < Surfels.Num(); ++SurfelIndex)
				{
					if (!DebugSurfelInCluster[SurfelIndex])
					{
						FLumenCardBuildDebugData::FSurfel DebugSurfel;
						DebugSurfel.Position = ClusterBasis.TransformSurfel(Surfels[SurfelIndex].Coord);
						DebugSurfel.Normal = AxisAlignedDirectionIndexToNormal(AxisAlignedDirectionIndex);
						DebugSurfel.SourceSurfelIndex = SourceSurfelOffset + SurfelIndex;
						DebugSurfel.Type = DebugSurfelInAnyCluster[SurfelIndex] ? FLumenCardBuildDebugData::ESurfelType::Used : FLumenCardBuildDebugData::ESurfelType::Idle;
						DebugCluster.Surfels.Add(DebugSurfel);
					}
				}
			}
		}

		SourceSurfelOffset += Surfels.Num();
	}

	if (ClusteringParams.bDebug)
	{
		UE_LOGF(LogMattekarMeshRep, Log, "CardGen Mesh:%ls Surfels:%d Clusters:%d WeightedSurfaceCoverage:%f ClusterArea:%f",
			*Context.MeshName,
			MeshCards.NumSurfels,
			MeshCards.NumClusters,
			MeshCards.WeightedSurfaceCoverage,
			MeshCards.SurfaceArea);
	}
}

void BuildMeshCards(const FBox& MeshBounds, const FGenerateCardMeshContext& Context, const FGenerateCardMeshContext* ReversedContext,
	int32 MaxLumenMeshCards, uint8 CardDirectionMask, FCardRepresentationData& OutData)
{
	// Make sure BBox isn't empty and we can generate card representation for it. This handles e.g. infinitely thin planes.
	const FVector MeshCardsBoundsCenter = MeshBounds.GetCenter();
	const FVector MeshCardsBoundsExtent = FVector::Max(MeshBounds.GetExtent() + 1.0f, FVector(1.0f));
	const FBox MeshCardsBounds(MeshCardsBoundsCenter - MeshCardsBoundsExtent, MeshCardsBoundsCenter + MeshCardsBoundsExtent);

	// Prepare a list of surfels for cluster fitting
	FSurfelScene SurfelScene;
	FClusteringParams ClusteringParams;
	InitSurfelScene(Context, ReversedContext, MeshCardsBounds, MaxLumenMeshCards, CardDirectionMask, SurfelScene, ClusteringParams);

	FMeshCards MeshCards;
	BuildSurfelClusters(MeshBounds, Context, SurfelScene, ClusteringParams, MeshCards);

	OutData.MeshCardsBuildData.Bounds = MeshCardsBounds;
	OutData.MeshCardsBuildData.bMostlyTwoSided = Context.EmbreeScene.bMostlyTwoSided;
	OutData.MeshCardsBuildData.CardBuildData.Reset();

	SerializeLOD(Context, ClusteringParams, SurfelScene, MeshCards, MeshCardsBounds, OutData.MeshCardsBuildData);

	OutData.MeshCardsBuildData.DebugData.NumSurfels = 0;
	for (const FSurfelScenePerDirection& SurfelScenePerDirection : SurfelScene.Directions)
	{
		 OutData.MeshCardsBuildData.DebugData.NumSurfels += SurfelScenePerDirection.Surfels.Num();
	}

	// Zero-card diagnosis (issue #1009 interior gap): say WHERE the pipeline died -- no surfels
	// at all (voxelization/projection) vs surfels present but every cluster rejected
	// (coverage/density thresholds). One line per zero-card build; only runs while the
	// default-off runtime card generation is on.
	if (OutData.MeshCardsBuildData.CardBuildData.Num() == 0
		&& !MattekarMeshRepresentation::AreRepresentationBuildsStoppedForExit())
	{
		const FVector3f BoundsSize = 2.0f * (FVector3f)MeshCardsBounds.GetExtent();
		UE_LOGF(LogMattekarMeshRep, Log,
			"card debug 0 cards: surfels/dir [%d %d %d %d %d %d] voxel=%.2f grid=%dx%dx%d "
			"minCov=%.1f minOuterCov=%.2f minDensity=%.3f bounds=%.1fx%.1fx%.1f twoSided=%d",
			SurfelScene.Directions[0].Surfels.Num(), SurfelScene.Directions[1].Surfels.Num(),
			SurfelScene.Directions[2].Surfels.Num(), SurfelScene.Directions[3].Surfels.Num(),
			SurfelScene.Directions[4].Surfels.Num(), SurfelScene.Directions[5].Surfels.Num(),
			ClusteringParams.VoxelSize,
			ClusteringParams.ClusterBasis[2].VolumeSize.X,
			ClusteringParams.ClusterBasis[2].VolumeSize.Y,
			ClusteringParams.ClusterBasis[2].VolumeSize.Z,
			ClusteringParams.MinClusterCoverage, ClusteringParams.MinOuterClusterCoverage,
			ClusteringParams.MinDensityPerCluster,
			BoundsSize.X, BoundsSize.Y, BoundsSize.Z,
			Context.EmbreeScene.bMostlyTwoSided ? 1 : 0);
	}
}

#endif // #if USE_EMBREE

// Builds and commits one embree scene from MeshData. False (scene released) on embree failure.
static bool BuildCardEmbreeScene(const FString& MeshName, const FMeshDataForDerivedDataTask& MeshData,
	bool bGenerateAsIfTwoSided, FEmbreeScene& OutEmbreeScene)
{
	// Include translucent triangles so translucent surfaces also get a card representation.
	const bool bIncludeTranslucentTriangles = true;

	SetupEmbreeScene(MeshName, bGenerateAsIfTwoSided, OutEmbreeScene);
	if (!OutEmbreeScene.Scene || !AddMeshDataToEmbreeScene(OutEmbreeScene, MeshData, bIncludeTranslucentTriangles))
	{
		DeleteEmbreeScene(OutEmbreeScene);
		return false;
	}
	OutEmbreeScene.Commit();
	return true;
}

// Vendored entry point (was FMeshUtilities::GenerateCardRepresentationData). Builds the embree
// scene from MeshData and generates the mesh cards into OutData. ReversedMeshData (nullable) is
// the same mesh wound the other way, traced in a scene of its own and clustered together with it
// (FRuntimeMeshGeometry::bCardsFromBothWindings); its surfels are kept only where seen, against
// RoomMeshData (nullable: the building's rooms). Returns the number of cards, or -1 on embree
// failure.
static int32 GenerateCardRepresentationDataImpl(
	const FString& MeshName,
	const FMeshDataForDerivedDataTask& MeshData,
	const FMeshDataForDerivedDataTask* ReversedMeshData,
	const FMeshDataForDerivedDataTask* RoomMeshData,
	bool bKeepOnlySeenRoomSide,
	int32 MaxLumenMeshCards,
	bool bGenerateAsIfTwoSided,
	uint8 CardDirectionMask,
	FCardRepresentationData& OutData)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MattekarMeshRep_GenerateCards);

	if (MaxLumenMeshCards <= 0 || (CardDirectionMask & MattekarMeshRepresentation::CardDirectionsAll) == 0)
	{
		return 0;
	}

	FEmbreeScene EmbreeScene;
	if (!BuildCardEmbreeScene(MeshName, MeshData, bGenerateAsIfTwoSided, EmbreeScene))
	{
		return -1;
	}
	FEmbreeScene ReversedEmbreeScene;
	if (ReversedMeshData && !BuildCardEmbreeScene(MeshName, *ReversedMeshData, bGenerateAsIfTwoSided, ReversedEmbreeScene))
	{
		DeleteEmbreeScene(EmbreeScene);
		return -1;
	}
	const bool bRooms = ReversedMeshData && RoomMeshData && bKeepOnlySeenRoomSide;
	FEmbreeScene RoomEmbreeScene;
	if (bRooms && !BuildCardEmbreeScene(MeshName, *RoomMeshData, /*bGenerateAsIfTwoSided*/ false, RoomEmbreeScene))
	{
		DeleteEmbreeScene(EmbreeScene);
		DeleteEmbreeScene(ReversedEmbreeScene);
		return -1;
	}

	FGenerateCardMeshContext Context(MeshName, EmbreeScene, OutData);
	FGenerateCardMeshContext ReversedContext(MeshName, ReversedEmbreeScene, OutData);
	ReversedContext.bKeepOnlySeenSurfels = bKeepOnlySeenRoomSide;
	ReversedContext.RoomScene = bRooms ? &RoomEmbreeScene : nullptr;
	// The runtime path does not carry the SDF volume here, so build cards from the mesh's own
	// bounds (the DF bounds are only an optional refinement when a volume is available).
	const FBox3f BuildCardsBounds = MeshData.Bounds.GetBox();
	BuildMeshCards(FBox(BuildCardsBounds), Context, ReversedMeshData ? &ReversedContext : nullptr,
		MaxLumenMeshCards, CardDirectionMask, OutData);

	DeleteEmbreeScene(EmbreeScene);
	if (ReversedMeshData)
	{
		DeleteEmbreeScene(ReversedEmbreeScene);
	}
	if (bRooms)
	{
		DeleteEmbreeScene(RoomEmbreeScene);
	}
	if (MattekarMeshRepresentation::AreRepresentationBuildsStoppedForExit())
	{
		return -1; // #7307: stopped part-way because the engine is exiting; never stored
	}
	return OutData.MeshCardsBuildData.CardBuildData.Num();
}

} // namespace MattekarMeshRep

namespace MattekarMeshRepresentation
{
	FMeshCardResult GenerateStaticMeshCards(
		const FRuntimeMeshGeometry& Geometry,
		FCardRepresentationData& OutData)
	{
		FMeshCardResult Result;

		if (!IsRuntimeLumenCardGenerationEnabled())
		{
			return Result;
		}
		if (Geometry.Positions.Num() == 0 || Geometry.Indices.Num() < 3)
		{
			return Result;
		}
		// Only the six direction bits are a build input; a mask that keeps none of them is a
		// caller bug and must read as "nothing generated", never as a successful empty build.
		const uint8 CardDirectionMask =
			static_cast<uint8>(Geometry.CardDirectionMask & CardDirectionsAll);
		if (CardDirectionMask == 0)
		{
			return Result;
		}

		// Same in-memory source the DF builder consumes: raw indices + positions + one opaque,
		// DF-lit section spanning every triangle.
		FSourceMeshDataForDerivedDataTask Source;
		Source.VertexPositions.Append(Geometry.Positions.GetData(), Geometry.Positions.Num());
		Source.TriangleIndices.Append(Geometry.Indices.GetData(), Geometry.Indices.Num());

		FStaticMeshSection Section;
		Section.FirstIndex = 0;
		Section.NumTriangles = Geometry.Indices.Num() / 3;
		Section.MaterialIndex = 0;
		Source.Sections.Add(Section);

		MattekarMeshRep::FSignedDistanceFieldBuildSectionData SectionInfo;
		TArray<MattekarMeshRep::FSignedDistanceFieldBuildSectionData> SectionData;
		SectionData.Add(SectionInfo);

		FBox3f LocalBounds = Geometry.LocalBounds;
		if (!LocalBounds.IsValid)
		{
			LocalBounds = FBox3f(Geometry.Positions.GetData(), Geometry.Positions.Num());
		}

		MattekarMeshRep::FMeshDataForDerivedDataTask MeshData;
		MeshData.SourceMeshData = &Source;
		MeshData.LODModel = nullptr;
		MeshData.SectionData = SectionData;
		MeshData.Bounds = FBoxSphereBounds3f(LocalBounds);

		// The other winding, as its own mesh (FRuntimeMeshGeometry::bCardsFromBothWindings). A
		// two-sided build already projects both sides, so it ignores the flag.
		const bool bBothWindings = Geometry.bCardsFromBothWindings && !Geometry.bGenerateAsIfTwoSided;
		FSourceMeshDataForDerivedDataTask ReversedSource;
		MattekarMeshRep::FMeshDataForDerivedDataTask ReversedMeshData;
		if (bBothWindings)
		{
			ReversedSource.VertexPositions = Source.VertexPositions;
			ReversedSource.TriangleIndices.Reserve(Geometry.Indices.Num());
			for (int32 Triangle = 0; Triangle + 2 < Geometry.Indices.Num(); Triangle += 3)
			{
				ReversedSource.TriangleIndices.Append({ Geometry.Indices[Triangle], Geometry.Indices[Triangle + 2], Geometry.Indices[Triangle + 1] });
			}
			ReversedSource.Sections = Source.Sections;
			ReversedMeshData = MeshData;
			ReversedMeshData.SourceMeshData = &ReversedSource;
		}
		// The building's rooms, for the reversed pass's seen test.
		const bool bRooms = bBothWindings && Geometry.RoomPositions.Num() > 0 && Geometry.RoomIndices.Num() >= 3;
		FSourceMeshDataForDerivedDataTask RoomSource;
		MattekarMeshRep::FMeshDataForDerivedDataTask RoomMeshData;
		if (bRooms)
		{
			RoomSource.VertexPositions.Append(Geometry.RoomPositions.GetData(), Geometry.RoomPositions.Num());
			RoomSource.TriangleIndices.Append(Geometry.RoomIndices.GetData(), Geometry.RoomIndices.Num());
			FStaticMeshSection RoomSection;
			RoomSection.FirstIndex = 0;
			RoomSection.NumTriangles = Geometry.RoomIndices.Num() / 3;
			RoomSection.MaterialIndex = 0;
			RoomSource.Sections.Add(RoomSection);
			RoomMeshData = MeshData;
			RoomMeshData.SourceMeshData = &RoomSource;
		}

		const double StartTime = FPlatformTime::Seconds();
		const int32 NumCards = MattekarMeshRep::GenerateCardRepresentationDataImpl(
			TEXT("AcRuntimeMesh"), MeshData, bBothWindings ? &ReversedMeshData : nullptr, bRooms ? &RoomMeshData : nullptr,
			!Geometry.bCardWholeRoomSide,
			MattekarMeshRep::MeshCardGen::MaxCardsPerMesh, Geometry.bGenerateAsIfTwoSided, CardDirectionMask, OutData);

		if (NumCards < 0)
		{
			return Result;
		}
		Result.BuildSeconds = FPlatformTime::Seconds() - StartTime;
		Result.NumCards = NumCards;
		Result.bGenerated = true;
		return Result;
	}
}
