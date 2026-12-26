#include "AcCharacterLod.h"
#include "MattekarPlayerSettings.h"
#include "Algo/StableSort.h"
#include "Animation/Skeleton.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

/** The comfort threshold below which a creature drops to coarser level Index + 1: the table, then for a level past
 *  it the last threshold halved again for each step. */
static double AcLodComfortThreshold(int32 Index)
{
	constexpr int32 Thresholds = UE_ARRAY_COUNT(AcCharacterLod::ScreenSizes);
	double ScreenSize = AcCharacterLod::ScreenSizes[FMath::Min(Index, Thresholds - 1)];
	for (int32 Extra = Thresholds; Extra <= Index; ++Extra) { ScreenSize *= 0.5; }
	return ScreenSize;
}

USkeletalMesh* AcCharacterLod::BuildMesh(const FAcRuntimeSkeletalMeshData& Detail, TConstArrayView<FAcRuntimeSkeletalMeshData> Coarser,
	const FAcCharacterLodRule& Rule, TConstArrayView<UMaterialInterface*> Materials, USkeleton* Skeleton, FString& OutError)
{
	const TSharedPtr<FAcRuntimeSkeletalPrepared> Prepared = PrepareMesh(Detail, Coarser, Rule, OutError);
	return Prepared ? BuildPreparedMesh(Detail, *Prepared, Materials, Skeleton, OutError) : nullptr;
}

TSharedPtr<FAcRuntimeSkeletalPrepared> AcCharacterLod::PrepareMesh(const FAcRuntimeSkeletalMeshData& Detail,
	TConstArrayView<FAcRuntimeSkeletalMeshData> Coarser, const FAcCharacterLodRule& Rule, FString& OutError, bool bKeepGeometry)
{
	// The engine's own pick (outside a world the crowd budget runs in) uses the same thresholds, each the finer of the
	// comfort table and the level's measured floor, and each below the last as the builder requires.
	TArray<FAcRuntimeSkeletalMeshLod> Levels;
	double Previous = 1.0;
	for (int32 Level = 0; Level < Coarser.Num(); ++Level)
	{
		double ScreenSize = AcLodComfortThreshold(Level);
		if (Rule.MinScreenSizes.IsValidIndex(Level)) { ScreenSize = FMath::Min(ScreenSize, Rule.MinScreenSizes[Level]); }
		ScreenSize = FMath::Min(ScreenSize, Previous * 0.9);
		Previous = ScreenSize;
		Levels.Add({&Coarser[Level], static_cast<float>(ScreenSize)});
	}
	return FAcRuntimeSkeletalMesh::Prepare(Detail, Levels, OutError, bKeepGeometry);
}

USkeletalMesh* AcCharacterLod::BuildPreparedMesh(const FAcRuntimeSkeletalMeshData& Detail, FAcRuntimeSkeletalPrepared& Prepared,
	TConstArrayView<UMaterialInterface*> Materials, USkeleton* Skeleton, FString& OutError)
{
	USkeleton* Drawn = Skeleton ? Skeleton : NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient);
	USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::BuildPrepared(Detail, Prepared, Materials, *Drawn, OutError);
	if (Mesh)
	{
		Mesh->SetRayTracingMinLOD(FMath::Min(RayTracingMinLevel, Mesh->GetLODNum() - 1));
	}
	return Mesh;
}

bool AcCharacterLod::ReadRule(const FString& Json, int32 Levels, FAcCharacterLodRule& OutRule, FString& OutError)
{
	OutRule = {};
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	const TArray<TSharedPtr<FJsonValue>>* Sizes = nullptr;
	FString Format;
	double Radius = 0;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() || Root->Values.Num() != 3 ||
		!Root->TryGetStringField(TEXT("format"), Format) || Format != TEXT("mattekar-authored-creature-lods-1") ||
		!Root->TryGetNumberField(TEXT("radius_cm"), Radius) || !(Radius > 0) || !FMath::IsFinite(Radius) ||
		!Root->TryGetArrayField(TEXT("min_screen_sizes"), Sizes) || Sizes->Num() != Levels)
	{
		OutError = FString::Printf(TEXT("lods.json needs the lods-1 format, a positive radius and %d minimum screen sizes"), Levels);
		return false;
	}
	double Previous = TNumericLimits<double>::Max();
	for (const TSharedPtr<FJsonValue>& Value : *Sizes)
	{
		double Size = 0;
		if (!Value.IsValid() || !Value->TryGetNumber(Size) || !(Size > 0) || !FMath::IsFinite(Size) || Size > Previous)
		{
			OutError = TEXT("lods.json minimum screen sizes must be positive and non-increasing");
			OutRule = {};
			return false;
		}
		OutRule.MinScreenSizes.Add(Size);
		Previous = Size;
	}
	OutRule.RadiusCm = Radius;
	return true;
}

FAcCharacterLodTier AcCharacterLod::TierFor(EAcCharacterDetail Detail)
{
	// Starting values (#4534), to be measured: Ultra and High on the maintainer's PC, Medium on the RTX 5050 Laptop. A
	// Near payload is about 45 MB (#4776), so High holds about 22 of them Near.
	switch (Detail)
	{
		case EAcCharacterDetail::Low: return {300000, 0.4, 3.0, 256ll << 20};
		case EAcCharacterDetail::Medium: return {600000, 0.6, 2.0, 512ll << 20};
		case EAcCharacterDetail::Ultra: return {1500000, 1.0, 1.0, 2048ll << 20};
		default: return {1000000, 1.0, 1.0, 1024ll << 20};
	}
}

int32 AcCharacterLod::ComfortLevel(double ScreenSize)
{
	int32 Level = 0;
	for (const double Threshold : ScreenSizes)
	{
		if (ScreenSize < Threshold) { ++Level; }
	}
	return Level;
}

int32 AcCharacterLod::PoseInterval(int32 Level, bool bDrawnLately)
{
	// The levels the pose rate steps at follow the creatures' (#4527): where a level steps down, the eye has stopped
	// telling a frame of the body's motion from the next.
	// Level 2 poses every frame: a walk posed every other frame there read as stepped ("on 2s", #7283).
	return !bDrawnLately || Level >= 3 ? 4 : 1;
}

bool AcCharacterLod::IsPoseDue(uint64 Frame, uint32 ObjectId, int32 Interval)
{
	return Interval <= 1 || (Frame + ObjectId) % static_cast<uint64>(Interval) == 0;
}

double AcCharacterLod::CoarsestScreenSize(const FAcCharacterLodRule& Rule, const FAcCharacterLodTier& Tier)
{
	const int32 Coarser = Rule.MinScreenSizes.Num();
	const int32 Index = Coarser > 0 ? Coarser - 1 : UE_ARRAY_COUNT(ScreenSizes) - 1;
	const double Comfort = AcLodComfortThreshold(Index) / FMath::Max(Tier.DistanceScale, 0.01);
	return Coarser > 0 ? FMath::Min(Comfort, Rule.MinScreenSizes[Index] * Tier.FloorScale) : Comfort;
}

TArray<int32> AcCharacterLod::Choose(TConstArrayView<FAcCharacterLodCandidate> Candidates, int64 TriangleBudget)
{
	FAcCharacterLodTier Tier;
	Tier.TriangleBudget = TriangleBudget;
	return Choose(Candidates, Tier);
}

TArray<int32> AcCharacterLod::Choose(TConstArrayView<FAcCharacterLodCandidate> Candidates, const FAcCharacterLodTier& Tier)
{
	const int64 TriangleBudget = Tier.TriangleBudget;
	const double DistanceScale = FMath::Max(Tier.DistanceScale, 0.01);
	TArray<int32> Levels, Allowed;
	Levels.Reserve(Candidates.Num());
	Allowed.Reserve(Candidates.Num());
	int64 Total = 0;
	for (const FAcCharacterLodCandidate& Candidate : Candidates)
	{
		const int32 Coarsest = FMath::Max(Candidate.Triangles.Num() - 1, 0);
		// The coarsest level its floors allow at this size: a level may draw only below its floor. Off screen, any.
		int32 Limit = Coarsest;
		if (Candidate.ScreenSize > 0)
		{
			for (int32 Level = 1; Level <= Coarsest; ++Level)
			{
				if (Candidate.Floors.IsValidIndex(Level - 1) && Candidate.ScreenSize >= Candidate.Floors[Level - 1] * Tier.FloorScale)
				{
					Limit = Level - 1;
					break;
				}
			}
		}
		int32 Level = Limit;
		if (Candidate.ScreenSize > 0)
		{
			// The level each way of the hysteresis band: leaving a level for a coarser one waits until the size is 15%
			// below its threshold, and for a finer one until it is 15% above.
			int32 Coarser = 0, Finer = 0;
			for (int32 Index = 0; Index < Coarsest; ++Index)
			{
				const double Comfort = AcLodComfortThreshold(Index) / DistanceScale;
				const double Threshold = Candidate.Floors.IsValidIndex(Index)
					? FMath::Min(Comfort, Candidate.Floors[Index] * Tier.FloorScale) : Comfort;
				Coarser += Candidate.ScreenSize < Threshold * 0.85 ? 1 : 0;
				Finer += Candidate.ScreenSize < Threshold * 1.15 ? 1 : 0;
			}
			Level = Candidate.Previous >= Coarser && Candidate.Previous <= Finer ? Candidate.Previous
				: Candidate.Previous < Coarser ? Coarser : Finer;
			Level = FMath::Clamp(Level, 0, Limit);
		}
		Levels.Add(Level);
		Allowed.Add(Limit);
		Total += Candidate.Triangles.IsEmpty() ? 0 : Candidate.Triangles[Level];
	}
	if (TriangleBudget <= 0 || Total <= TriangleBudget)
	{
		return Levels;
	}
	TArray<int32> Order;
	for (int32 Index = 0; Index < Candidates.Num(); ++Index) { Order.Add(Index); }
	// Least prominent first; a stable sort keeps equal sizes in a fixed order frame to frame.
	Algo::StableSortBy(Order, [&Candidates](int32 Index) { return Candidates[Index].ScreenSize; });
	for (const int32 Index : Order)
	{
		const TConstArrayView<int32> Triangles = Candidates[Index].Triangles;
		while (Total > TriangleBudget && Levels[Index] < Allowed[Index])
		{
			Total += Triangles[Levels[Index] + 1] - Triangles[Levels[Index]];
			++Levels[Index];
		}
		if (Total <= TriangleBudget) { break; }
	}
	return Levels;
}
