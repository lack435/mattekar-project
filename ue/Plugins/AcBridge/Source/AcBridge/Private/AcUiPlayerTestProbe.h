#pragma once

#include "AcUiPlayerTypes.h"
#include "UObject/Object.h"
#include "AcUiPlayerTestProbe.generated.h"

/**
 * #10576, automation tests only (AcUiPlayerTests.cpp): stands where a mod's handler would, so a test hears UAcUiPlayer's
 * events as a Blueprint does. A dynamic delegate binds only to a UFUNCTION, hence a UCLASS.
 */
UCLASS(Transient)
class UAcUiPlayerTestProbe final : public UObject
{
	GENERATED_BODY()

public:
	/** How many times it was told since the last Take. */
	int32 Take()
	{
		const int32 Count = Heard;
		Heard = 0;
		return Count;
	}

	UFUNCTION()
	void Hear() { ++Heard; }

	UFUNCTION()
	void HearCast(const FAcUiCastResult& Result) { Casts.Add(Result); }

	TArray<FAcUiCastResult> Casts;

private:
	int32 Heard = 0;
};
