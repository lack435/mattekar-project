#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "MattekarPlayerSettings.h"
#include "AcWeatherUserSettings.generated.h"

/** ADR 0015 compatibility facade; durable values belong only to MattekarPlayerSettings. */
UCLASS()
class ACBRIDGE_API UAcWeatherUserSettings : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Mattekar|Weather")
	static UAcWeatherUserSettings* Get();

	UFUNCTION(BlueprintPure, Category = "Mattekar|Weather")
	EAcWeatherQuality GetQuality() const;

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Weather")
	void SetQuality(EAcWeatherQuality Value);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Weather")
	bool GetReduceLightningFlashes() const;

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Weather")
	void SetReduceLightningFlashes(bool bValue);
};
