#pragma once

#include "CoreMinimal.h"
#include "Components/Button.h"
#include "AcPreWorldTownMarkerButton.generated.h"

class UAcPreWorldScreen;
class UAcPreWorldTownMarker;

/** One clickable start-town marker over the map of Dereth. */
UCLASS()
class ACBRIDGE_API UAcPreWorldTownMarkerButton : public UButton
{
	GENERATED_BODY()

public:
	void Configure(UAcPreWorldScreen* InOwner, int32 InStartArea);
	int32 GetStartArea() const { return StartArea; }
	/** What it shows; its content, drawn from the button's own state. */
	void SetMarker(UAcPreWorldTownMarker& InMarker);
	UAcPreWorldTownMarker* GetMarker() const { return Marker; }

protected:
	TSharedRef<SWidget> RebuildWidget() override;

private:
	UFUNCTION()
	void HandleClicked();

	TWeakObjectPtr<UAcPreWorldScreen> OwnerScreen;
	UPROPERTY(Transient) TObjectPtr<UAcPreWorldTownMarker> Marker = nullptr;
	int32 StartArea = INDEX_NONE;
};
