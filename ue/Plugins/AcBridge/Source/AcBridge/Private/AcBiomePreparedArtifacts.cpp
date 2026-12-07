#include "AcBiomeDressingArtifact.h"
#include "AcBiomeArtifactBinary.h"

bool FAcBiomeArtifactIdentities::MatchesExceptExclusion(
	const FAcBiomeArtifactIdentities& Other) const
{
	return Source == Other.Source && Input == Other.Input && Registry == Other.Registry &&
		Bounds == Other.Bounds && Water == Other.Water && Classifier == Other.Classifier &&
		Recipe == Other.Recipe && Producer == Other.Producer;
}

TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe>
FAcBiomePreparedArtifacts::Parse(
	TConstArrayView<uint8> AcbxBytes, TConstArrayView<uint8> AcbdBytes, FString& OutError)
{
	using namespace AcBiomeDressingArtifactPrivate;
	OutError.Reset();
	if (static_cast<uint64>(AcbxBytes.Num()) + static_cast<uint64>(AcbdBytes.Num()) >
		MaximumArtifactBytes)
	{
		Fail(OutError, TEXT("paired ACBX/ACBD bytes exceed the aggregate resident cap"));
		return nullptr;
	}
	TSharedPtr<const FAcBiomeExclusionArtifact, ESPMode::ThreadSafe> ExclusionArtifact =
		FAcBiomeExclusionArtifact::Parse(AcbxBytes, OutError);
	if (!ExclusionArtifact)
	{
		return nullptr;
	}
	TSharedPtr<const FAcBiomeDressingArtifact, ESPMode::ThreadSafe> DressingArtifact =
		FAcBiomeDressingArtifact::Parse(AcbdBytes, OutError);
	if (!DressingArtifact)
	{
		return nullptr;
	}
	const FAcBiomeArtifactIdentities& Acbx = ExclusionArtifact->GetIdentities();
	const FAcBiomeArtifactIdentities& Acbd = DressingArtifact->GetIdentities();
	if (!Acbd.MatchesExceptExclusion(Acbx) ||
		!(Acbd.Exclusion == ExclusionArtifact->GetArtifactIdentity()))
	{
		Fail(OutError, TEXT("ACBD does not bind the exact compatible ACBX artifact"));
		return nullptr;
	}
	TArray<uint32> DressingLandblocks;
	DressingArtifact->GetLandblocks(DressingLandblocks);
	for (uint32 Landblock : DressingLandblocks)
	{
		const FAcBiomeDressingBlock* DressingBlock = DressingArtifact->FindBlock(Landblock);
		const FAcBiomeExclusionBlock* ExclusionBlock = ExclusionArtifact->FindBlock(Landblock);
		if (!DressingBlock || !ExclusionBlock)
		{
			Fail(OutError, TEXT("ACBD block is absent from bound ACBX semantics"));
			return nullptr;
		}
		for (const FAcBiomeDressingPlacement& Placement : DressingBlock->Placements)
		{
			const FAcBiomeExclusionCell* Candidate = ExclusionBlock->Cells.FindByPredicate(
				[&Placement](const FAcBiomeExclusionCell& Cell)
				{
					return Cell.X == Placement.CandidateCellX && Cell.Y == Placement.CandidateCellY;
				});
			const bool bAllowedFineOverride = Candidate != nullptr &&
				AcBiomePlacementContract::AllowsExcludedParent(
					Placement.Flags, Candidate->ExclusionBits);
			if (!Candidate || !(Candidate->ZoneId == Placement.ZoneId) ||
				(Candidate->ExclusionBits != 0 && !bAllowedFineOverride))
			{
				Fail(OutError, TEXT("ACBD placement is absent, cross-zoned, or excluded in bound ACBX"));
				return nullptr;
			}
		}
	}
	TSharedRef<FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> Result =
		MakeShareable(new FAcBiomePreparedArtifacts());
	Result->Exclusion = MoveTemp(ExclusionArtifact);
	Result->Dressing = MoveTemp(DressingArtifact);
	return Result;
}
