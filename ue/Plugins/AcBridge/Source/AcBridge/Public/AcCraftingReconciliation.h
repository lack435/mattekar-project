#pragma once

#include "CoreMinimal.h"
#include "AcUiInventoryModel.h"
#include "ac_bridge_protocol.h"

namespace AcCraftingReconciliation
{
	struct FBagObservation
	{
		uint32 Iid = 0;
		uint32 Material = 0;
		double Workmanship = 0.0;
		uint32 Units = 0;
	};

	struct FDeliveryRow
	{
		uint32 Material = 0;
		double Workmanship = 0.0;
		uint32 ExpectedUnits = 0;
		uint32 ObservedUnits = 0;
	};

	struct FResult
	{
		bool bCompleteEvidence = true;
		TArray<FDeliveryRow> Rows;

		bool HasPotentiallyUndelivered() const;
		uint32 GetExpectedUnits() const;
		uint32 GetObservedUnits() const;
	};

	bool TryParseSalvageUnits(const FString& Name, uint32& OutUnits);
	bool ShouldInspectGeneration(int64 SubmitGeneration,
		int64 ObservedGeneration, int64 CandidateGeneration);
	TArray<FBagObservation> CaptureBags(
		const TArray<FAcUiInventoryItem>& Items,
		bool& bOutCompleteEvidence);
	FResult Reconcile(
		const TArray<AcCraftingResultRow>& Expected,
		const TArray<FBagObservation>& Baseline,
		bool bBaselineComplete,
		const TArray<FBagObservation>& Current,
		bool bCurrentComplete);
	void MergeBest(FResult& Best, const FResult& Candidate);
}
