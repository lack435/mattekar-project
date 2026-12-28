#include "AcGamepadSight.h"

#include "AcWorldOverlayAnchor.h"

#include "Algo/AnyOf.h"
#include "Algo/Sort.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

/** Between the eyes and the chest. */
static constexpr double SightShare = 0.8;
/** Over a step or a low table something is still in sight. */
static constexpr double LowHeightsCm[] = {20.0, 90.0};

static bool HasClearLine(const UWorld& World, const AActor& Player, const AActor& Target, const FVector& To)
{
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AcGamepadSight), /*bTraceComplex*/ true);
	Params.AddIgnoredActor(&Player);
	Params.AddIgnoredActor(&Target);
	const FVector Eyes = Player.GetActorLocation() + AcWorldOverlayAnchor::HeadOffset(Player) * SightShare;
	return !World.LineTraceTestByChannel(Eyes, To, ECC_Camera, Params);
}

bool AcGamepadSight::IsBehindWall(const UWorld& World, const AActor& Player, const AActor& Target)
{
	return !Algo::AnyOf(LowHeightsCm, [&](double HeightCm)
	{
		return HasClearLine(World, Player, Target, Target.GetActorLocation() + FVector(0.0, 0.0, HeightCm));
	});
}

TArray<uint32> AcGamepadSight::FindBehindWalls(const UWorld& World, const AActor& Player,
	const TMap<uint32, TWeakObjectPtr<AActor>>& Actors)
{
	// As far as the use button looks (AcCore::FindUseTarget), and a little for what moved since.
	constexpr double ReachCm = 1600.0;
	TArray<uint32> Hidden;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Each : Actors)
	{
		const AActor* Target = Each.Value.Get();
		if (!Target || Target == &Player ||
			FVector::DistSquared(Player.GetActorLocation(), Target->GetActorLocation()) > FMath::Square(ReachCm))
		{
			continue;
		}
		if (IsBehindWall(World, Player, *Target))
		{
			Hidden.Add(Each.Key);
		}
	}
	return Hidden;
}

TArray<uint32> AcGamepadSight::FindInSight(const UWorld& World, const AActor& Player,
	const TMap<uint32, TWeakObjectPtr<AActor>>& Actors, TFunctionRef<bool(const FVector&)> IsOnScreen)
{
	// The radar's reach outdoors, the farthest the target buttons look, and a little for what moved since.
	constexpr double ReachCm = 7800.0;
	constexpr int32 MostTraced = 64;
	struct FCandidate
	{
		uint32 Id = 0;
		const AActor* Actor = nullptr;
		double DistanceSquared = 0.0;
		TArray<FVector, TInlineAllocator<3>> OnScreen;
	};
	TArray<FCandidate> Candidates;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Each : Actors)
	{
		const AActor* Target = Each.Value.Get();
		if (!Target || Target == &Player || Target->IsHidden())
		{
			continue;
		}
		const FVector At = Target->GetActorLocation();
		FCandidate Candidate{Each.Key, Target, FVector::DistSquared(Player.GetActorLocation(), At), {}};
		if (Candidate.DistanceSquared > FMath::Square(ReachCm))
		{
			continue;
		}
		const auto Look = [&Candidate, &IsOnScreen](const FVector& Point)
		{
			if (IsOnScreen(Point))
			{
				Candidate.OnScreen.Add(Point);
			}
		};
		Look(At + AcWorldOverlayAnchor::HeadOffset(*Target) * SightShare);
		for (const double HeightCm : LowHeightsCm)
		{
			Look(At + FVector(0.0, 0.0, HeightCm));
		}
		if (!Candidate.OnScreen.IsEmpty())
		{
			Candidates.Add(MoveTemp(Candidate));
		}
	}
	Algo::SortBy(Candidates, &FCandidate::DistanceSquared);
	TArray<uint32> Seen;
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		const FCandidate& Candidate = Candidates[Index];
		// Left out, the ones past the traces could never be stepped to in a crowd.
		if (Index >= MostTraced || Candidate.OnScreen.ContainsByPredicate([&](const FVector& Point)
			{
				return HasClearLine(World, Player, *Candidate.Actor, Point);
			}))
		{
			Seen.Add(Candidate.Id);
		}
	}
	return Seen;
}
