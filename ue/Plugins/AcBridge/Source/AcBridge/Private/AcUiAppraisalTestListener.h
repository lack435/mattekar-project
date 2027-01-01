#pragma once

#include "AcUiAppraisalTypes.h"
#include "Containers/Array.h"
#include "UObject/Object.h"
#include "AcUiAppraisalTestListener.generated.h"

/** Minimal UObject receiver for UAcUiAppraisals dynamic multicast delegate automation tests (#10582). */
UCLASS(Transient, NotBlueprintType)
class UAcUiAppraisalTestListener final : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(Transient)
	TObjectPtr<class UAcUiAppraisals> ObservedAppraisal = nullptr;

	TArray<FAcUiAppraisalResult> Results;
	TArray<bool> WasPendingAtCallback;
	TArray<bool> WasCachedAtCallback;

	UFUNCTION()
	void HandleAppraisalFinished(const FAcUiAppraisalResult& Result);
};
