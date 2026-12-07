#include "AcLowerBodySplit.h"

#include "ReferenceSkeleton.h"

// A chain reaches the ground when its lowest part is within this share of the body's height above the lowest part.
static constexpr double GroundShare = 0.2;
// And its lowest part is at least this share of the body's height below the pelvis.
static constexpr double HangShare = 0.35;

bool FAcLowerBodySplit::Build(const FReferenceSkeleton& RefSkeleton, TConstArrayView<int32> PartParents,
	FAcLowerBodySplit& Out, FString& OutReason)
{
	Out = FAcLowerBodySplit();
	const int32 Parts = PartParents.Num();
	if (Parts < 4 || RefSkeleton.GetNum() != Parts + 1)
	{
		OutReason = FString::Printf(TEXT("%d parts for %d bones"), Parts, RefSkeleton.GetNum());
		return false;
	}
	// The rig is flat (every part under Root), so a part's reference pose is its place in the body.
	const TArray<FTransform>& Reference = RefSkeleton.GetRefBonePose();
	int32 Root = INDEX_NONE;
	double Lowest = TNumericLimits<double>::Max();
	double Highest = TNumericLimits<double>::Lowest();
	for (int32 Part = 0; Part < Parts; ++Part)
	{
		if (PartParents[Part] == INDEX_NONE)
		{
			if (Root != INDEX_NONE)
			{
				OutReason = TEXT("more than one root part");
				return false;
			}
			Root = Part;
		}
		else if (!PartParents.IsValidIndex(PartParents[Part]) || PartParents[Part] == Part)
		{
			OutReason = TEXT("a broken joint table");
			return false;
		}
		const double Z = Reference[Part + 1].GetLocation().Z;
		Lowest = FMath::Min(Lowest, Z);
		Highest = FMath::Max(Highest, Z);
	}
	if (Root == INDEX_NONE || Highest - Lowest < 1.0)
	{
		OutReason = TEXT("no root part, or a flat body");
		return false;
	}
	// Which child chain of the root each part is on, and how low each chain reaches.
	TArray<int32> Chain;
	Chain.Init(INDEX_NONE, Parts);
	TMap<int32, double> ChainLowest;
	TMap<int32, int32> ChainParts;
	for (int32 Part = 0; Part < Parts; ++Part)
	{
		int32 Walk = Part;
		for (int32 Guard = 0; Guard <= Parts && Walk != INDEX_NONE && PartParents[Walk] != Root; ++Guard)
		{
			Walk = PartParents[Walk];
		}
		if (Part == Root || Walk == INDEX_NONE || PartParents[Walk] != Root)
		{
			continue;
		}
		Chain[Part] = Walk;
		double& ChainZ = ChainLowest.FindOrAdd(Walk, TNumericLimits<double>::Max());
		ChainZ = FMath::Min(ChainZ, Reference[Part + 1].GetLocation().Z);
		++ChainParts.FindOrAdd(Walk);
	}
	// A leg is a chain of at least two parts (thigh and shin) that hangs well below the pelvis to the ground: a wing or
	// a tail level with the body is not one.
	const double Ground = Lowest + GroundShare * (Highest - Lowest);
	const double Hang = Reference[Root + 1].GetLocation().Z - HangShare * (Highest - Lowest);
	TSet<int32> Legs;
	for (const TPair<int32, double>& Entry : ChainLowest)
	{
		if (Entry.Value <= Ground && Entry.Value <= Hang && ChainParts.FindRef(Entry.Key) >= 2)
		{
			Legs.Add(Entry.Key);
		}
	}
	if (Legs.Num() != 2 || ChainLowest.Num() < 3)
	{
		OutReason = FString::Printf(TEXT("%d chains reach the ground of %d from the root (a biped has 2 and a torso)"),
			Legs.Num(), ChainLowest.Num());
		return false;
	}
	Out.Roles.Init(EAcLowerBodyRole::None, Parts + 1);
	for (int32 Part = 0; Part < Parts; ++Part)
	{
		Out.Roles[Part + 1] = Part == Root ? EAcLowerBodyRole::Pelvis
			: Legs.Contains(Chain[Part]) ? EAcLowerBodyRole::Lower : EAcLowerBodyRole::Upper;
	}
	Out.PelvisBone = Root + 1;
	return true;
}
