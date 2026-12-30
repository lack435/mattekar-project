// Runtime distance-field prototype (issue #1009).
//
// Vendored + un-gated from engine/Engine/Source/Developer/MeshUtilities/Private/
// MeshDistanceFieldUtilities.cpp (the FMeshUtilities::GenerateSignedDistanceFieldVolumeData
// path). Adapted to a Runtime module: namespaced/static to avoid colliding with the stock
// editor builder, COOK_STAT instrumentation removed (ENABLE_COOK_STATS=1 in editor builds would
// reference the editor module's cook-stat globals), the debug-break block removed (unused-var
// under bWarningsAsErrors), and the renderer cvars null-guarded. The DDC round-trip and the
// Nanite source-mesh path are not carried; the runtime corpus feeds an in-memory
// FSourceMeshDataForDerivedDataTask.

#include "MattekarMeshRepresentation.h"
#include "MkBrickTriangles.h"
#include "MkEmbreeScene.h"

#include "Async/ParallelFor.h"
#include "DistanceFieldAtlas.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "PixelFormat.h"
#include "StaticMeshResources.h"

namespace MattekarMeshRep
{

// Both ways give the same field but for rounding, so the switch is no part of the cache key.
static TAutoConsoleVariable<int32> CVarDirectTriangles(
	TEXT("ac.MeshRepDirectTriangles"),
	1024,
	TEXT("#10415. The distance-field builder tests the triangles near a brick of voxels directly when there are at most\n")
	TEXT("this many, and asks Embree otherwise. 0 = always Embree."),
	ECVF_Default);

class FEmbreePointQueryContext : public RTCPointQueryContext
{
public:
	const FEmbreeScene* Scene = nullptr;
};

static bool EmbreePointQueryFunction(RTCPointQueryFunctionArguments* args)
{
	const FEmbreePointQueryContext* Context = (const FEmbreePointQueryContext*)args->context;

	check(args->userPtr);
	float& ClosestDistanceSq = *(float*)(args->userPtr);

	int32 GeometryIndex = args->geomID;

	if (Context->instID[0] != RTC_INVALID_GEOMETRY_ID)
	{
		GeometryIndex = Context->instID[0];
	}

	const FEmbreeGeometryAsset* GeometryAsset = Context->Scene->Geometries[GeometryIndex].Asset;
	const int32 NumTriangles = GeometryAsset->NumTriangles;

	const int32 TriangleIndex = args->primID;
	check(TriangleIndex < NumTriangles);

	const FVector3f* VertexBuffer = (const FVector3f*)GeometryAsset->VertexArray.GetData();
	const uint32* IndexBuffer = (const uint32*)GeometryAsset->IndexArray.GetData();

	const uint32 I0 = IndexBuffer[TriangleIndex * 3 + 0];
	const uint32 I1 = IndexBuffer[TriangleIndex * 3 + 1];
	const uint32 I2 = IndexBuffer[TriangleIndex * 3 + 2];

	FVector3f V0 = VertexBuffer[I0];
	FVector3f V1 = VertexBuffer[I1];
	FVector3f V2 = VertexBuffer[I2];

	if (Context->instID[0] != RTC_INVALID_GEOMETRY_ID)
	{
		FMatrix44f* InstToWorld = (FMatrix44f*)Context->inst2world[0];

		V0 = InstToWorld->TransformPosition(V0);
		V1 = InstToWorld->TransformPosition(V1);
		V2 = InstToWorld->TransformPosition(V2);
	}

	const FVector3f QueryPosition(args->query->x, args->query->y, args->query->z);

	const FVector3f ClosestPoint = (FVector3f)FMath::ClosestPointOnTriangleToPoint((FVector)QueryPosition, (FVector)V0, (FVector)V1, (FVector)V2);
	const float QueryDistanceSq = (ClosestPoint - QueryPosition).SizeSquared();

	if (QueryDistanceSq < ClosestDistanceSq)
	{
		ClosestDistanceSq = QueryDistanceSq;

		args->query->radius = FMath::Sqrt(ClosestDistanceSq);
		// Return true to indicate that the query radius has shrunk
		return true;
	}

	return false;
}

static int32 ComputeLinearVoxelIndex(FIntVector VoxelCoordinate, FIntVector VolumeDimensions)
{
	return (VoxelCoordinate.Z * VolumeDimensions.Y + VoxelCoordinate.Y) * VolumeDimensions.X + VoxelCoordinate.X;
}

class FSparseMeshDistanceFieldAsyncTask
{
public:
	FSparseMeshDistanceFieldAsyncTask(
		const FEmbreeScene& InEmbreeScene,
		const TArray<FVector3f>* InSampleDirections,
		float InLocalSpaceTraceDistance,
		FBox3f InVolumeBounds,
		float InLocalToVolumeScale,
		FVector2f InDistanceFieldToVolumeScaleBias,
		FInt32Vector InBrickCoordinate,
		FInt32Vector InIndirectionSize,
		const FVoteTriangles* InVoteTriangles,
		TConstArrayView<MattekarMeshRepresentation::FCarveBox> InCarveBoxes)
		: EmbreeScene(InEmbreeScene)
		, SampleDirections(InSampleDirections)
		, LocalSpaceTraceDistance(InLocalSpaceTraceDistance)
		, VolumeBounds(InVolumeBounds)
		, LocalToVolumeScale(InLocalToVolumeScale)
		, DistanceFieldToVolumeScaleBias(InDistanceFieldToVolumeScaleBias)
		, BrickCoordinate(InBrickCoordinate)
		, IndirectionSize(InIndirectionSize)
		, VoteTriangles(InVoteTriangles)
		, CarveBoxes(InCarveBoxes)
		, BrickMaxDistance(MIN_uint8)
		, BrickMinDistance(MAX_uint8)
	{}

	void DoWork();

	const FEmbreeScene& EmbreeScene;
	const TArray<FVector3f>* SampleDirections;
	float LocalSpaceTraceDistance;
	FBox VolumeBounds;
	float LocalToVolumeScale;
	FVector2D DistanceFieldToVolumeScaleBias;
	FIntVector BrickCoordinate;
	FIntVector IndirectionSize;
	// Null when the mesh has too many triangles to look through for every brick.
	const FVoteTriangles* VoteTriangles;
	TConstArrayView<MattekarMeshRepresentation::FCarveBox> CarveBoxes;

	uint8 BrickMaxDistance;
	uint8 BrickMinDistance;
	TArray<uint8> DistanceFieldVolume;

private:
	float FindClosestDistance(const FVector& VoxelPosition) const;
	bool IsInside(const FVector& VoxelPosition, const FBrickTriangles* Direct) const;
};

// Rays start this fraction of the trace distance behind the voxel.
static constexpr float PullbackEpsilon = 1.e-4f;
// A voxel is inside an object when more than this share of its rays first hit a back face.
static constexpr float InsideVoteShare = .25f;

float FSparseMeshDistanceFieldAsyncTask::FindClosestDistance(const FVector& VoxelPosition) const
{
	RTCPointQuery PointQuery;
	PointQuery.x = VoxelPosition.X;
	PointQuery.y = VoxelPosition.Y;
	PointQuery.z = VoxelPosition.Z;
	PointQuery.time = 0;
	PointQuery.radius = LocalSpaceTraceDistance;

	FEmbreePointQueryContext QueryContext;
	rtcInitPointQueryContext(&QueryContext);
	QueryContext.Scene = &EmbreeScene;
	float ClosestUnsignedDistanceSq = (LocalSpaceTraceDistance * 2.0f) * (LocalSpaceTraceDistance * 2.0f);
	rtcPointQuery(EmbreeScene.Scene, &PointQuery, &QueryContext, EmbreePointQueryFunction, &ClosestUnsignedDistanceSq);
	return FMath::Sqrt(ClosestUnsignedDistanceSq);
}

bool FSparseMeshDistanceFieldAsyncTask::IsInside(const FVector& VoxelPosition, const FBrickTriangles* Direct) const
{
	const float VotesNeeded = InsideVoteShare * SampleDirections->Num();
	if (Direct)
	{
		if (const TOptional<bool> bInside = Direct->IsInside(VotesNeeded, PullbackEpsilon))
		{
			return bInside.GetValue();
		}
	}
	int32 HitBack = 0;
	for (int32 SampleIndex = 0; SampleIndex < SampleDirections->Num(); SampleIndex++)
	{
		const FVector UnitRayDirection = (FVector)(*SampleDirections)[SampleIndex];
		const FVector StartPosition = VoxelPosition - PullbackEpsilon * LocalSpaceTraceDistance * UnitRayDirection;
		const FVector EndPosition = VoxelPosition + UnitRayDirection * LocalSpaceTraceDistance;

		if (FMath::LineBoxIntersection(VolumeBounds, VoxelPosition, EndPosition, UnitRayDirection))
		{
			FEmbreeRay EmbreeRay;

			FVector RayDirection = EndPosition - VoxelPosition;
			EmbreeRay.ray.org_x = StartPosition.X;
			EmbreeRay.ray.org_y = StartPosition.Y;
			EmbreeRay.ray.org_z = StartPosition.Z;
			EmbreeRay.ray.dir_x = RayDirection.X;
			EmbreeRay.ray.dir_y = RayDirection.Y;
			EmbreeRay.ray.dir_z = RayDirection.Z;
			EmbreeRay.ray.tnear = 0;
			EmbreeRay.ray.tfar = 1.0f;
			EmbreeRay.ray.mask = 0xFFFFFFFF;

#if USE_EMBREE_MAJOR_VERSION >= 4
			FEmbreeRayQueryContext EmbreeContext;
			rtcInitRayQueryContext(&EmbreeContext);
			RTCIntersectArguments args;
			rtcInitIntersectArguments(&args);
			args.context = &EmbreeContext;
			rtcIntersect1(EmbreeScene.Scene, &EmbreeRay, &args);
#else
			FEmbreeIntersectionContext EmbreeContext;
			rtcInitIntersectContext(&EmbreeContext);
			rtcIntersect1(EmbreeScene.Scene, &EmbreeContext, &EmbreeRay);
#endif

			if (EmbreeRay.hit.geomID != RTC_INVALID_GEOMETRY_ID && EmbreeRay.hit.primID != RTC_INVALID_GEOMETRY_ID)
			{
				check(EmbreeContext.ElementIndex != -1);

				const FVector HitNormal = (FVector)EmbreeRay.GetHitNormal();
				if (FVector::DotProduct(UnitRayDirection, HitNormal) > 0 && !EmbreeContext.IsHitTwoSided())
				{
					HitBack++;
				}
			}
		}
	}
	return HitBack > VotesNeeded;
}

void FSparseMeshDistanceFieldAsyncTask::DoWork()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MattekarMeshRep_SparseDistanceFieldTask);

	const FVector IndirectionVoxelSize = VolumeBounds.GetSize() / FVector(IndirectionSize);
	const FVector DistanceFieldVoxelSize = IndirectionVoxelSize / FVector(DistanceField::UniqueDataBrickSize);
	const FVector BrickMinPosition = VolumeBounds.Min + FVector(BrickCoordinate) * IndirectionVoxelSize;

	// The carve boxes that can reach this brick's voxels within the encoded band.
	TArray<const MattekarMeshRepresentation::FCarveBox*, TInlineAllocator<8>> BrickCarves;
	const FBox3f BrickReach = FBox3f(FVector3f(BrickMinPosition),
		FVector3f(BrickMinPosition + IndirectionVoxelSize)).ExpandBy(LocalSpaceTraceDistance);
	for (const MattekarMeshRepresentation::FCarveBox& Box : CarveBoxes)
	{
		const FVector3f Reach = Box.Rotation.GetAxisX().GetAbs() * Box.HalfExtent.X +
			Box.Rotation.GetAxisY().GetAbs() * Box.HalfExtent.Y + Box.Rotation.GetAxisZ().GetAbs() * Box.HalfExtent.Z;
		if (BrickReach.Intersect(FBox3f(Box.Center - Reach, Box.Center + Reach)))
		{
			BrickCarves.Add(&Box);
		}
	}

	TOptional<FBrickTriangles> Direct;
	if (VoteTriangles)
	{
		Direct.Emplace(*VoteTriangles, FBox3f(FVector3f(BrickMinPosition), FVector3f(BrickMinPosition + IndirectionVoxelSize)),
			LocalSpaceTraceDistance);
		if (Direct->Num() == 0)
		{
			return; // every voxel is out of reach, which BrickMinDistance says already: the brick is not stored
		}
		if (Direct->Num() > CVarDirectTriangles.GetValueOnAnyThread())
		{
			Direct.Reset();
		}
	}

	DistanceFieldVolume.Empty(DistanceField::BrickSize * DistanceField::BrickSize * DistanceField::BrickSize);
	DistanceFieldVolume.AddZeroed(DistanceField::BrickSize * DistanceField::BrickSize * DistanceField::BrickSize);

	for (int32 ZIndex = 0; ZIndex < DistanceField::BrickSize; ZIndex++)
	{
		for (int32 YIndex = 0; YIndex < DistanceField::BrickSize; YIndex++)
		{
			for (int32 XIndex = 0; XIndex < DistanceField::BrickSize; XIndex++)
			{
				const FVector VoxelPosition = FVector(XIndex, YIndex, ZIndex) * DistanceFieldVoxelSize + BrickMinPosition;
				const int32 Index = (ZIndex * DistanceField::BrickSize * DistanceField::BrickSize + YIndex * DistanceField::BrickSize + XIndex);

				float MinLocalSpaceDistance = LocalSpaceTraceDistance;

				// Carved space is open whatever the mesh says: max(distance, -distance to the box).
				float CarvedDistance = -LocalSpaceTraceDistance;
				for (const MattekarMeshRepresentation::FCarveBox* Box : BrickCarves)
				{
					CarvedDistance = FMath::Max(CarvedDistance,
						-MattekarMeshRepresentation::CarveBoxSignedDistance(*Box, FVector3f(VoxelPosition)));
				}

				if (CarvedDistance < LocalSpaceTraceDistance)
				{
					if (Direct)
					{
						Direct->MoveTo(FVector3f(VoxelPosition));
					}
					const float ClosestDistance = Direct ? Direct->FindClosestDistance() : FindClosestDistance(VoxelPosition);
					MinLocalSpaceDistance = FMath::Min(MinLocalSpaceDistance, ClosestDistance);
					// A two-sided face never votes, and the sign is lost where the carved distance wins either way.
					if (ClosestDistance <= LocalSpaceTraceDistance && !EmbreeScene.bGenerateAsIfTwoSided
						&& MinLocalSpaceDistance > CarvedDistance
						&& IsInside(VoxelPosition, Direct.GetPtrOrNull()))
					{
						MinLocalSpaceDistance *= -1;
					}
					MinLocalSpaceDistance = FMath::Min(FMath::Max(MinLocalSpaceDistance, CarvedDistance), LocalSpaceTraceDistance);
				}

				const float VolumeSpaceDistance = MinLocalSpaceDistance * LocalToVolumeScale;
				const float RescaledDistance = (VolumeSpaceDistance - DistanceFieldToVolumeScaleBias.Y) / DistanceFieldToVolumeScaleBias.X;
				check(DistanceField::DistanceFieldFormat == PF_G8);
				const uint8 QuantizedDistance = FMath::Clamp<int32>(FMath::FloorToInt(RescaledDistance * 255.0f + .5f), 0, 255);
				DistanceFieldVolume[Index] = QuantizedDistance;
				BrickMaxDistance = FMath::Max(BrickMaxDistance, QuantizedDistance);
				BrickMinDistance = FMath::Min(BrickMinDistance, QuantizedDistance);
			}
		}
	}
}

// False when the engine began exiting mid-build (#7307): OutData is then incomplete and must be
// discarded. A cold first visit queues multi-second builds, and the pool's shutdown waits for every
// running one, so a build stops at its next brick instead of holding the process open.
static bool BuildSignedDistanceField(
	FString MeshName,
	const FEmbreeScene& EmbreeScene,
	const FBoxSphereBounds3f& Bounds,
	float DistanceFieldResolutionScale,
	TConstArrayView<MattekarMeshRepresentation::FCarveBox> CarveBoxes,
	FDistanceFieldVolumeData& OutData)
{
	TArray<FVector3f> SampleDirections;
	{
		const int32 NumVoxelDistanceSamples = 49;
		FRandomStream RandomStream(0);
		GenerateStratifiedUniformHemisphereSamples(NumVoxelDistanceSamples, RandomStream, SampleDirections);
		TArray<FVector3f> OtherHemisphereSamples;
		GenerateStratifiedUniformHemisphereSamples(NumVoxelDistanceSamples, RandomStream, OtherHemisphereSamples);

		for (int32 i = 0; i < OtherHemisphereSamples.Num(); i++)
		{
			FVector3f Sample = OtherHemisphereSamples[i];
			Sample.Z *= -1.0f;
			SampleDirections.Add(Sample);
		}
	}

	const FVoteDirections VoteDirections(SampleDirections);
	TOptional<FVoteTriangles> VoteTriangles;
	// Every brick looks through all of a mesh's triangles once, so a large mesh stays with Embree. So would one with
	// some two-sided faces, which the direct vote does not know; no caller makes one.
	constexpr int32 MaxVoteTriangles = 4096;
	if (CVarDirectTriangles.GetValueOnAnyThread() > 0 && EmbreeScene.Geometries.Num() == 1
		&& EmbreeScene.NumTrianglesTotal <= MaxVoteTriangles
		&& (EmbreeScene.bGenerateAsIfTwoSided || EmbreeScene.Geometries[0].Asset->SectionNumTwoSidedTriangles == 0))
	{
		VoteTriangles.Emplace(*EmbreeScene.Geometries[0].Asset, VoteDirections);
	}

	static const auto CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.DistanceFields.MaxPerMeshResolution"));
	const int32 PerMeshMax = CVar ? CVar->GetValueOnAnyThread() : 256;

	// Meshes with explicit artist-specified scale can go higher
	const int32 MaxNumBlocksOneDim = FMath::Min<int32>(FMath::DivideAndRoundNearest(DistanceFieldResolutionScale <= 1 ? PerMeshMax / 2 : PerMeshMax, DistanceField::UniqueDataBrickSize), DistanceField::MaxIndirectionDimension - 1);

	static const auto CVarDensity = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.DistanceFields.DefaultVoxelDensity"));
	const float VoxelDensity = CVarDensity ? CVarDensity->GetValueOnAnyThread() : 0.2f;

	const float NumVoxelsPerLocalSpaceUnit = VoxelDensity * DistanceFieldResolutionScale;
	FBox3f LocalSpaceMeshBounds(Bounds.GetBox());

	// Make sure the mesh bounding box has positive extents to handle planes
	{
		FVector3f MeshBoundsCenter = LocalSpaceMeshBounds.GetCenter();
		FVector3f MeshBoundsExtent = FVector3f::Max(LocalSpaceMeshBounds.GetExtent(), FVector3f::OneVector);
		LocalSpaceMeshBounds.Min = MeshBoundsCenter - MeshBoundsExtent;
		LocalSpaceMeshBounds.Max = MeshBoundsCenter + MeshBoundsExtent;
	}

	// Expand two-sided meshes by a fraction of a voxel so central differencing has room.
	if (EmbreeScene.bMostlyTwoSided)
	{
		const FVector3f DesiredDimensions = LocalSpaceMeshBounds.GetSize() * FVector3f(NumVoxelsPerLocalSpaceUnit / (float)DistanceField::UniqueDataBrickSize);
		const FInt32Vector Mip0IndirectionDimensions = FInt32Vector(
			FMath::Clamp(FMath::RoundToInt(DesiredDimensions.X), 1, MaxNumBlocksOneDim),
			FMath::Clamp(FMath::RoundToInt(DesiredDimensions.Y), 1, MaxNumBlocksOneDim),
			FMath::Clamp(FMath::RoundToInt(DesiredDimensions.Z), 1, MaxNumBlocksOneDim));

		const float CentralDifferencingExpandInVoxels = .25f;
		const FVector3f TexelObjectSpaceSize = LocalSpaceMeshBounds.GetSize() / FVector3f(Mip0IndirectionDimensions * DistanceField::UniqueDataBrickSize - FInt32Vector(2 * CentralDifferencingExpandInVoxels));
		LocalSpaceMeshBounds = LocalSpaceMeshBounds.ExpandBy(TexelObjectSpaceSize);
	}

	// Normalize by the maximum extent to keep Volume space within [-1, 1].
	const float LocalToVolumeScale = 1.0f / LocalSpaceMeshBounds.GetExtent().GetMax();

	const FVector3f DesiredDimensions = FVector3f(LocalSpaceMeshBounds.GetSize() * NumVoxelsPerLocalSpaceUnit / (float)DistanceField::UniqueDataBrickSize);
	const FInt32Vector Mip0IndirectionDimensions = FInt32Vector(
		FMath::Clamp(FMath::RoundToInt(DesiredDimensions.X), 1, MaxNumBlocksOneDim),
		FMath::Clamp(FMath::RoundToInt(DesiredDimensions.Y), 1, MaxNumBlocksOneDim),
		FMath::Clamp(FMath::RoundToInt(DesiredDimensions.Z), 1, MaxNumBlocksOneDim));

	TArray<uint8> StreamableMipData;

	for (int32 MipIndex = 0; MipIndex < DistanceField::NumMips; MipIndex++)
	{
		const FInt32Vector IndirectionDimensions = FInt32Vector(
			FMath::DivideAndRoundUp(Mip0IndirectionDimensions.X, 1 << MipIndex),
			FMath::DivideAndRoundUp(Mip0IndirectionDimensions.Y, 1 << MipIndex),
			FMath::DivideAndRoundUp(Mip0IndirectionDimensions.Z, 1 << MipIndex));

		// Expand to guarantee one voxel border for gradient reconstruction using bilinear filtering
		const FVector3f TexelObjectSpaceSize = LocalSpaceMeshBounds.GetSize() / FVector3f(IndirectionDimensions * DistanceField::UniqueDataBrickSize - FIntVector(2 * DistanceField::MeshDistanceFieldObjectBorder));
		const FBox3f DistanceFieldVolumeBounds = LocalSpaceMeshBounds.ExpandBy(TexelObjectSpaceSize);

		const FVector3f IndirectionVoxelSize = DistanceFieldVolumeBounds.GetSize() / FVector3f(IndirectionDimensions);

		const FVector3f VolumeSpaceDistanceFieldVoxelSize = IndirectionVoxelSize * LocalToVolumeScale / FVector3f(DistanceField::UniqueDataBrickSize);
		const float MaxDistanceForEncoding = VolumeSpaceDistanceFieldVoxelSize.Size() * DistanceField::BandSizeInVoxels;
		const float LocalSpaceTraceDistance = MaxDistanceForEncoding / LocalToVolumeScale;
		const FVector2f DistanceFieldToVolumeScaleBias(2.0f * MaxDistanceForEncoding, -MaxDistanceForEncoding);

		TArray<FSparseMeshDistanceFieldAsyncTask> AsyncTasks;
		AsyncTasks.Reserve(IndirectionDimensions.X * IndirectionDimensions.Y * IndirectionDimensions.Z);

		for (int32 ZIndex = 0; ZIndex < IndirectionDimensions.Z; ZIndex++)
		{
			for (int32 YIndex = 0; YIndex < IndirectionDimensions.Y; YIndex++)
			{
				for (int32 XIndex = 0; XIndex < IndirectionDimensions.X; XIndex++)
				{
					AsyncTasks.Emplace(
						EmbreeScene,
						&SampleDirections,
						LocalSpaceTraceDistance,
						DistanceFieldVolumeBounds,
						LocalToVolumeScale,
						DistanceFieldToVolumeScaleBias,
						FInt32Vector(XIndex, YIndex, ZIndex),
						IndirectionDimensions,
						VoteTriangles.GetPtrOrNull(),
						CarveBoxes);
				}
			}
		}

		// Bricks run on the CALLING thread. Every runtime build already runs on the bounded,
		// lowest-priority representation pool (GetRepresentationBuildPool), and the precompute
		// walker fans items out itself; letting each brick set fan out again onto the engine
		// task graph put cores/4 builds x every task-graph worker on the machine at once, which
		// dragged a developer's machine to a crawl during a cold first visit. One build, one core.
		constexpr EParallelForFlags Flags = EParallelForFlags::ForceSingleThread;
		ParallelForTemplate(
			TEXT("MattekarMeshRep.DistanceField"),
			AsyncTasks.Num(), 1, [&AsyncTasks](int32 TaskIndex)
			{
				if (!MattekarMeshRepresentation::AreRepresentationBuildsStoppedForExit())
				{
					AsyncTasks[TaskIndex].DoWork();
				}
			}, Flags);
		if (MattekarMeshRepresentation::AreRepresentationBuildsStoppedForExit())
		{
			return false;
		}

		FSparseDistanceFieldMip& OutMip = OutData.Mips[MipIndex];
		TArray<uint32> IndirectionTable;
		IndirectionTable.Empty(IndirectionDimensions.X * IndirectionDimensions.Y * IndirectionDimensions.Z);
		IndirectionTable.AddUninitialized(IndirectionDimensions.X * IndirectionDimensions.Y * IndirectionDimensions.Z);

		for (int32 i = 0; i < IndirectionTable.Num(); i++)
		{
			IndirectionTable[i] = DistanceField::InvalidBrickIndex;
		}

		TArray<FSparseMeshDistanceFieldAsyncTask*> ValidBricks;
		ValidBricks.Empty(AsyncTasks.Num());

		for (int32 TaskIndex = 0; TaskIndex < AsyncTasks.Num(); TaskIndex++)
		{
			if (AsyncTasks[TaskIndex].BrickMinDistance < MAX_uint8 && AsyncTasks[TaskIndex].BrickMaxDistance > MIN_uint8)
			{
				ValidBricks.Add(&AsyncTasks[TaskIndex]);
			}
		}

		const uint32 NumBricks = ValidBricks.Num();

		const uint32 BrickSizeBytes = DistanceField::BrickSize * DistanceField::BrickSize * DistanceField::BrickSize * GPixelFormats[DistanceField::DistanceFieldFormat].BlockBytes;

		TArray<uint8> DistanceFieldBrickData;
		DistanceFieldBrickData.Empty(BrickSizeBytes * NumBricks);
		DistanceFieldBrickData.AddUninitialized(BrickSizeBytes * NumBricks);

		for (int32 BrickIndex = 0; BrickIndex < ValidBricks.Num(); BrickIndex++)
		{
			const FSparseMeshDistanceFieldAsyncTask& Brick = *ValidBricks[BrickIndex];
			const int32 IndirectionIndex = ComputeLinearVoxelIndex(Brick.BrickCoordinate, IndirectionDimensions);
			IndirectionTable[IndirectionIndex] = BrickIndex;

			check(BrickSizeBytes == Brick.DistanceFieldVolume.Num() * Brick.DistanceFieldVolume.GetTypeSize());
			FPlatformMemory::Memcpy(&DistanceFieldBrickData[BrickIndex * BrickSizeBytes], Brick.DistanceFieldVolume.GetData(), Brick.DistanceFieldVolume.Num() * Brick.DistanceFieldVolume.GetTypeSize());
		}

		const int32 IndirectionTableBytes = IndirectionTable.Num() * IndirectionTable.GetTypeSize();
		const int32 MipDataBytes = IndirectionTableBytes + DistanceFieldBrickData.Num();

		if (MipIndex == DistanceField::NumMips - 1)
		{
			OutData.AlwaysLoadedMip.Empty(MipDataBytes);
			OutData.AlwaysLoadedMip.AddUninitialized(MipDataBytes);

			FPlatformMemory::Memcpy(&OutData.AlwaysLoadedMip[0], IndirectionTable.GetData(), IndirectionTableBytes);

			if (DistanceFieldBrickData.Num() > 0)
			{
				FPlatformMemory::Memcpy(&OutData.AlwaysLoadedMip[IndirectionTableBytes], DistanceFieldBrickData.GetData(), DistanceFieldBrickData.Num());
			}
		}
		else
		{
			OutMip.BulkOffset = StreamableMipData.Num();
			StreamableMipData.AddUninitialized(MipDataBytes);
			OutMip.BulkSize = StreamableMipData.Num() - OutMip.BulkOffset;
			checkf(OutMip.BulkSize > 0, TEXT("BulkSize was 0 for %s with %ux%ux%u indirection"), *MeshName, IndirectionDimensions.X, IndirectionDimensions.Y, IndirectionDimensions.Z);

			FPlatformMemory::Memcpy(&StreamableMipData[OutMip.BulkOffset], IndirectionTable.GetData(), IndirectionTableBytes);

			if (DistanceFieldBrickData.Num() > 0)
			{
				FPlatformMemory::Memcpy(&StreamableMipData[OutMip.BulkOffset + IndirectionTableBytes], DistanceFieldBrickData.GetData(), DistanceFieldBrickData.Num());
			}
		}

		OutMip.IndirectionDimensions = IndirectionDimensions;
		OutMip.DistanceFieldToVolumeScaleBias = DistanceFieldToVolumeScaleBias;
		OutMip.NumDistanceFieldBricks = NumBricks;

		const FVector3f VirtualUVMin = FVector3f(DistanceField::MeshDistanceFieldObjectBorder) / FVector3f(IndirectionDimensions * DistanceField::UniqueDataBrickSize);
		const FVector3f VirtualUVSize = FVector3f(IndirectionDimensions * DistanceField::UniqueDataBrickSize - FInt32Vector(2 * DistanceField::MeshDistanceFieldObjectBorder)) / FVector3f(IndirectionDimensions * DistanceField::UniqueDataBrickSize);

		const FVector3f VolumePositionExtent = LocalSpaceMeshBounds.GetExtent() * LocalToVolumeScale;

		OutMip.VolumeToVirtualUVScale = VirtualUVSize / (2 * VolumePositionExtent);
		OutMip.VolumeToVirtualUVAdd = VolumePositionExtent * OutMip.VolumeToVirtualUVScale + VirtualUVMin;
	}

	OutData.bMostlyTwoSided = EmbreeScene.bMostlyTwoSided;
	OutData.LocalSpaceMeshBounds = LocalSpaceMeshBounds;

	OutData.StreamableMips.Lock(LOCK_READ_WRITE);
	uint8* Ptr = (uint8*)OutData.StreamableMips.Realloc(StreamableMipData.Num());
	FMemory::Memcpy(Ptr, StreamableMipData.GetData(), StreamableMipData.Num());
	OutData.StreamableMips.Unlock();
	OutData.StreamableMips.SetBulkDataFlags(BULKDATA_Force_NOT_InlinePayload);
	return true;
}

} // namespace MattekarMeshRep

namespace MattekarMeshRepresentation
{
	float CarveBoxSignedDistance(const FCarveBox& Box, const FVector3f& Point)
	{
		const FVector3f Outside = Box.Rotation.UnrotateVector(Point - Box.Center).GetAbs() - Box.HalfExtent;
		return FVector3f::Max(Outside, FVector3f::ZeroVector).Size() + FMath::Min(Outside.GetMax(), 0.0f);
	}

	void BuildSolidShellArrays(
		TConstArrayView<FVector3f> Positions,
		TConstArrayView<uint32> Indices,
		float ThicknessCm,
		bool bCentred,
		TArray<FVector3f>& OutPositions,
		TArray<uint32>& OutIndices)
	{
		OutPositions.Reset();
		OutIndices.Reset();
		const int32 TriangleCount = Indices.Num() / 3;
		OutPositions.Reserve(TriangleCount * 6);
		OutIndices.Reserve(TriangleCount * 24);
		const float Thickness = FMath::Max(ThicknessCm, 0.0f);
		// The engine face normal (MkEmbreeScene AddGeometryAsset, FEmbreeRay::GetHitNormal).
		auto FaceNormal = [](const FVector3f& V0, const FVector3f& V1, const FVector3f& V2)
		{
			return FVector3f::CrossProduct(V1 - V2, V0 - V2);
		};
		auto Emit = [&](uint32 A, uint32 B, uint32 C, const FVector3f& Outward)
		{
			const FVector3f N = FaceNormal(OutPositions[A], OutPositions[B], OutPositions[C]);
			if (FVector3f::DotProduct(N, Outward) >= 0.0f)
			{
				OutIndices.Append({ A, B, C });
			}
			else
			{
				OutIndices.Append({ A, C, B });
			}
		};
		for (int32 Triangle = 0; Triangle < TriangleCount; ++Triangle)
		{
			const uint32 I0 = Indices[Triangle * 3 + 0];
			const uint32 I1 = Indices[Triangle * 3 + 1];
			const uint32 I2 = Indices[Triangle * 3 + 2];
			if (!Positions.IsValidIndex(I0) || !Positions.IsValidIndex(I1) || !Positions.IsValidIndex(I2))
			{
				continue;
			}
			const FVector3f V0 = Positions[I0], V1 = Positions[I1], V2 = Positions[I2];
			FVector3f N = FaceNormal(V0, V1, V2);
			if (N.SizeSquared() < SMALL_NUMBER)
			{
				continue; // degenerate: no slab
			}
			N.Normalize();
			// The sheet stays exactly where it is, so a trace that stops on it lands where the
			// Lumen cards captured the surface (a card sample needs the depths to agree); the
			// thickness goes BEHIND the face. ACSM's corrected corner order puts the front
			// face toward the room, so the solid lies outside the occupied space.
			// A centred slab (both sides seen) splits the thickness across the face instead.
			const FVector3f Front = bCentred ? N * (Thickness * 0.5f) : FVector3f::ZeroVector;
			const FVector3f Back = -N * (bCentred ? Thickness * 0.5f : Thickness);
			const uint32 Base = static_cast<uint32>(OutPositions.Num());
			OutPositions.Append({ V0 + Front, V1 + Front, V2 + Front, V0 + Back, V1 + Back, V2 + Back });
			Emit(Base + 0, Base + 1, Base + 2, N);
			Emit(Base + 3, Base + 4, Base + 5, -N);
			const FVector3f Centroid = (V0 + V1 + V2) / 3.0f;
			const FVector3f Corners[3] = { V0, V1, V2 };
			for (uint32 Edge = 0; Edge < 3; ++Edge)
			{
				const uint32 A = Edge, B = (Edge + 1) % 3;
				const FVector3f Middle = (Corners[A] + Corners[B]) * 0.5f;
				const FVector3f Toward = Middle - Centroid;
				const FVector3f Outward = Toward - N * FVector3f::DotProduct(Toward, N);
				Emit(Base + A, Base + B, Base + 3 + B, Outward);
				Emit(Base + A, Base + 3 + B, Base + 3 + A, Outward);
			}
		}
	}

	FDistanceFieldResult GenerateStaticMeshDistanceField(
		const FRuntimeMeshGeometry& Geometry,
		float DistanceFieldResolutionScale,
		FDistanceFieldVolumeData& OutData)
	{
		FDistanceFieldResult Result;

		if (!IsRuntimeDistanceFieldGenerationEnabled())
		{
			return Result;
		}
		if (Geometry.Positions.Num() == 0 || Geometry.Indices.Num() < 3 || DistanceFieldResolutionScale <= 0.0f)
		{
			return Result;
		}

		// Assemble the in-memory source the vendored builder consumes (raw indices + positions +
		// one opaque, DF-lit section spanning every triangle).
		// Solid-shell input (FRuntimeMeshGeometry::SolidShellCm): trace the sheet as closed slabs
		// with a normal signed field instead of the thin as-if-two-sided band.
		const bool bSolidShell = Geometry.SolidShellCm > 0.0f;
		TArray<FVector3f> ShellPositions;
		TArray<uint32> ShellIndices;
		if (bSolidShell)
		{
			BuildSolidShellArrays(Geometry.Positions, Geometry.Indices, Geometry.SolidShellCm,
				Geometry.bSolidShellCentred, ShellPositions, ShellIndices);
			if (ShellPositions.Num() == 0 || ShellIndices.Num() < 3)
			{
				return Result;
			}
		}
		const TConstArrayView<FVector3f> InputPositions =
			bSolidShell ? TConstArrayView<FVector3f>(ShellPositions) : Geometry.Positions;
		const TConstArrayView<uint32> InputIndices =
			bSolidShell ? TConstArrayView<uint32>(ShellIndices) : Geometry.Indices;
		const bool bAsIfTwoSided = Geometry.bGenerateAsIfTwoSided && !bSolidShell;

		FSourceMeshDataForDerivedDataTask Source;
		Source.VertexPositions.Append(InputPositions.GetData(), InputPositions.Num());
		Source.TriangleIndices.Append(InputIndices.GetData(), InputIndices.Num());

		FStaticMeshSection Section;
		Section.FirstIndex = 0;
		Section.NumTriangles = InputIndices.Num() / 3; // the slab set when SolidShellCm is on
		Section.MaterialIndex = 0;
		Source.Sections.Add(Section);

		MattekarMeshRep::FSignedDistanceFieldBuildSectionData SectionInfo; // opaque, one-sided, DF-lit
		TArray<MattekarMeshRep::FSignedDistanceFieldBuildSectionData> SectionData;
		SectionData.Add(SectionInfo);

		FBox3f LocalBounds = Geometry.LocalBounds;
		if (!LocalBounds.IsValid || bSolidShell)
		{
			// The slab grows the sheet by half a thickness on each side; bounds follow the input.
			LocalBounds = FBox3f(InputPositions.GetData(), InputPositions.Num());
		}

		MattekarMeshRep::FMeshDataForDerivedDataTask MeshData;
		MeshData.SourceMeshData = &Source;
		MeshData.LODModel = nullptr;
		MeshData.SectionData = SectionData;
		MeshData.Bounds = FBoxSphereBounds3f(LocalBounds);

		const double StartTime = FPlatformTime::Seconds();

		MattekarMeshRep::FEmbreeScene EmbreeScene;
		MattekarMeshRep::SetupEmbreeScene(TEXT("AcRuntimeMesh"), bAsIfTwoSided, EmbreeScene);
		if (EmbreeScene.Scene == nullptr)
		{
			MattekarMeshRep::DeleteEmbreeScene(EmbreeScene);
			return Result;
		}

		if (!MattekarMeshRep::AddMeshDataToEmbreeScene(EmbreeScene, MeshData, /*bIncludeTranslucentTriangles*/ false))
		{
			MattekarMeshRep::DeleteEmbreeScene(EmbreeScene);
			return Result;
		}

		EmbreeScene.Commit();
		const bool bCompleted = MattekarMeshRep::BuildSignedDistanceField(TEXT("AcRuntimeMesh"), EmbreeScene,
			MeshData.Bounds, DistanceFieldResolutionScale, Geometry.CarveBoxes, OutData);
		MattekarMeshRep::DeleteEmbreeScene(EmbreeScene);
		if (!bCompleted)
		{
			return Result; // the engine is exiting; nothing generated, so nothing is stored
		}

		Result.BuildSeconds = FPlatformTime::Seconds() - StartTime;
		Result.ResourceBytes = OutData.GetResourceSizeBytes();
		Result.bGenerated = true;
		return Result;
	}
}
