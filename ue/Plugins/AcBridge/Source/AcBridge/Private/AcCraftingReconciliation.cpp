#include "AcCraftingReconciliation.h"

#include "Math/UnrealMathUtility.h"

namespace
{
	constexpr int64 SalvageBagItemType = 0x40000000ll;
	constexpr double WorkmanshipTolerance = 0.011;

	bool SameOutput(uint32 MaterialA, double WorkmanshipA,
		uint32 MaterialB, double WorkmanshipB)
	{
		return MaterialA == MaterialB &&
			FMath::Abs(WorkmanshipA - WorkmanshipB) <= WorkmanshipTolerance;
	}
}

namespace AcCraftingReconciliation
{
	bool FResult::HasPotentiallyUndelivered() const
	{
		if (!bCompleteEvidence) return true;
		for (const FDeliveryRow& Row : Rows)
		{
			if (Row.ObservedUnits < Row.ExpectedUnits) return true;
		}
		return false;
	}

	uint32 FResult::GetExpectedUnits() const
	{
		uint64 Total = 0;
		for (const FDeliveryRow& Row : Rows) Total += Row.ExpectedUnits;
		return static_cast<uint32>(FMath::Min<uint64>(Total, MAX_uint32));
	}

	uint32 FResult::GetObservedUnits() const
	{
		uint64 Total = 0;
		for (const FDeliveryRow& Row : Rows)
			Total += FMath::Min(Row.ObservedUnits, Row.ExpectedUnits);
		return static_cast<uint32>(FMath::Min<uint64>(Total, MAX_uint32));
	}

	bool TryParseSalvageUnits(const FString& Name, uint32& OutUnits)
	{
		OutUnits = 0;
		if (!Name.EndsWith(TEXT(")"))) return false;
		int32 OpenIndex = INDEX_NONE;
		if (!Name.FindLastChar(TEXT('('), OpenIndex) || OpenIndex >= Name.Len() - 2)
			return false;
		const FString Digits = Name.Mid(OpenIndex + 1, Name.Len() - OpenIndex - 2);
		if (Digits.IsEmpty()) return false;
		for (TCHAR Character : Digits)
		{
			if (!FChar::IsDigit(Character)) return false;
		}
		const uint64 Parsed = FCString::Strtoui64(*Digits, nullptr, 10);
		if (Parsed == 0u || Parsed > MAX_uint32) return false;
		OutUnits = static_cast<uint32>(Parsed);
		return true;
	}

	bool ShouldInspectGeneration(int64 SubmitGeneration,
		int64 ObservedGeneration, int64 CandidateGeneration)
	{
		return CandidateGeneration > SubmitGeneration &&
			CandidateGeneration >= ObservedGeneration;
	}

	TArray<FBagObservation> CaptureBags(
		const TArray<FAcUiInventoryItem>& Items,
		bool& bOutCompleteEvidence)
	{
		bOutCompleteEvidence = true;
		TArray<FBagObservation> Result;
		for (const FAcUiInventoryItem& Item : Items)
		{
			if ((Item.ItemType & SalvageBagItemType) == 0) continue;
			// A bag's units are its structure (v104), the game's own count: a bag named without a "(N)"
			// suffix (an empty "Ceramic Salvaged" bag, review S2) is still a complete observation. The
			// name's suffix is the fallback while the structure isn't known.
			const bool bStructureKnown = (Item.MetadataFlags & AC_INVENTORY_META_STRUCTURE) != 0 &&
				Item.Structure >= 0 && Item.MaxStructure > 0;
			uint32 Units = bStructureKnown ? static_cast<uint32>(Item.Structure) : 0u;
			const bool bUnitsKnown = bStructureKnown ||
				((Item.MetadataFlags & AC_INVENTORY_META_NAME) != 0 && TryParseSalvageUnits(Item.Name, Units));
			if (!bUnitsKnown || (Item.MetadataFlags & AC_INVENTORY_META_MATERIAL_WORKMANSHIP) == 0 ||
				Item.Iid <= 0 || Item.Iid > MAX_uint32 || Item.Material <= 0)
			{
				bOutCompleteEvidence = false;
				continue;
			}
			FBagObservation& Observation = Result.AddDefaulted_GetRef();
			Observation.Iid = static_cast<uint32>(Item.Iid);
			Observation.Material = static_cast<uint32>(Item.Material);
			Observation.Workmanship = Item.Workmanship;
			Observation.Units = Units;
		}
		return Result;
	}

	FResult Reconcile(
		const TArray<AcCraftingResultRow>& Expected,
		const TArray<FBagObservation>& Baseline,
		bool bBaselineComplete,
		const TArray<FBagObservation>& Current,
		bool bCurrentComplete)
	{
		FResult Result;
		Result.bCompleteEvidence = bBaselineComplete && bCurrentComplete;
		for (const AcCraftingResultRow& ExpectedRow : Expected)
		{
			FDeliveryRow* Row = Result.Rows.FindByPredicate(
				[&](const FDeliveryRow& Candidate)
				{
					return SameOutput(Candidate.Material, Candidate.Workmanship,
						ExpectedRow.material, ExpectedRow.workmanship);
				});
			if (Row == nullptr)
			{
				Row = &Result.Rows.AddDefaulted_GetRef();
				Row->Material = ExpectedRow.material;
				Row->Workmanship = ExpectedRow.workmanship;
			}
			Row->ExpectedUnits = static_cast<uint32>(FMath::Min<uint64>(
				static_cast<uint64>(Row->ExpectedUnits) + ExpectedRow.units,
				MAX_uint32));
		}

		for (const FBagObservation& CurrentBag : Current)
		{
			uint32 DeliveredUnits = CurrentBag.Units;
			const FBagObservation* Before = Baseline.FindByPredicate(
				[&](const FBagObservation& Candidate) { return Candidate.Iid == CurrentBag.Iid; });
			if (Before == nullptr && CurrentBag.Units == 0u)
			{
				// A bag that came in empty has no count yet (a salvage bag holds at least one unit): the
				// delivery is unknown until it has one, not missing. An empty bag already in the pack is a
				// real zero.
				Result.bCompleteEvidence = false;
			}
			if (Before != nullptr)
			{
				if (SameOutput(Before->Material, Before->Workmanship,
					CurrentBag.Material, CurrentBag.Workmanship))
				{
					DeliveredUnits = CurrentBag.Units > Before->Units
						? CurrentBag.Units - Before->Units : 0u;
				}
			}
			if (DeliveredUnits == 0u) continue;
			if (FDeliveryRow* Row = Result.Rows.FindByPredicate(
				[&](const FDeliveryRow& Candidate)
				{
					return SameOutput(Candidate.Material, Candidate.Workmanship,
						CurrentBag.Material, CurrentBag.Workmanship);
				}))
			{
				Row->ObservedUnits = static_cast<uint32>(FMath::Min<uint64>(
					static_cast<uint64>(Row->ObservedUnits) + DeliveredUnits,
					MAX_uint32));
			}
		}
		return Result;
	}

	void MergeBest(FResult& Best, const FResult& Candidate)
	{
		if (Best.Rows.IsEmpty())
		{
			Best = Candidate;
			return;
		}
		// The latest snapshot says whether the pack could be read in full: a bag whose details arrived late (an
		// earlier snapshot incomplete) was still seen, and a new bag not yet readable (a later snapshot
		// incomplete) leaves the delivery unknown rather than missing. The observed units keep their best.
		Best.bCompleteEvidence = Candidate.bCompleteEvidence;
		for (const FDeliveryRow& CandidateRow : Candidate.Rows)
		{
			FDeliveryRow* BestRow = Best.Rows.FindByPredicate(
				[&](const FDeliveryRow& Row)
				{
					return SameOutput(Row.Material, Row.Workmanship,
						CandidateRow.Material, CandidateRow.Workmanship);
				});
			if (BestRow == nullptr)
			{
				Best.Rows.Add(CandidateRow);
			}
			else
			{
				BestRow->ExpectedUnits = FMath::Max(
					BestRow->ExpectedUnits, CandidateRow.ExpectedUnits);
				BestRow->ObservedUnits = FMath::Max(
					BestRow->ObservedUnits, CandidateRow.ObservedUnits);
			}
		}
	}
}
