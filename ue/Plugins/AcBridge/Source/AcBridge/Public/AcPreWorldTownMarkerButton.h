#pragma once

#include "CoreMinimal.h"
#include "Components/Button.h"
#include "AcPreWorldTownMarkerButton.generated.h"

class UAcPreWorldScreen;

/** One clickable start-town marker over the retail map of Dereth. */
UCLASS()
class ACBRIDGE_API UAcPreWorldTownMarkerButton : public UButton
{
	GENERATED_BODY()

public:
	void Configure(UAcPreWorldScreen* InOwner, int32 InStartArea);
	int32 GetStartArea() const { return StartArea; }

private:
	UFUNCTION()
	void HandleClicked();

	TWeakObjectPtr<UAcPreWorldScreen> OwnerScreen;
	int32 StartArea = INDEX_NONE;
};
