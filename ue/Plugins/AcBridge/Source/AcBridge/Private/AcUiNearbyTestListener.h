#pragma once

#include "AcUiNearbyTypes.h"
#include "Containers/Array.h"
#include "UObject/Object.h"
#include "AcUiNearbyTestListener.generated.h"

/** Minimal UObject receiver for UAcUiNearby dynamic multicast delegate automation tests (#10580). */
UCLASS(Transient, NotBlueprintType)
class UAcUiNearbyTestListener final : public UObject
{
	GENERATED_BODY()

public:
	struct FEventRecord
	{
		FString Kind;
		FAcUiNearbyObject Object;
		bool bLoaded = false;
		bool bLoadedAtCallback = false;
		bool bFoundAtCallback = false;
	};

	UPROPERTY(Transient)
	TObjectPtr<class UAcUiNearby> ObservedNearby = nullptr;

	TArray<FEventRecord> Events;

	UFUNCTION()
	void HandleAppeared(const FAcUiNearbyObject& Object);

	UFUNCTION()
	void HandleLeft(const FAcUiNearbyObject& Object);

	UFUNCTION()
	void HandleChanged(const FAcUiNearbyObject& Object);

	UFUNCTION()
	void HandleLoaded(bool bLoaded);
};
