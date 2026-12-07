#pragma once

#include "CoreMinimal.h"
#include "Components/Button.h"
#include "AcPreWorldRosterButton.generated.h"

class UAcPreWorldScreen;

UCLASS()
class ACBRIDGE_API UAcPreWorldRosterButton : public UButton
{
	GENERATED_BODY()

public:
	void Configure(UAcPreWorldScreen* InOwner, int64 InGid);
	int64 GetCharacterGid() const { return Gid; }

private:
	UFUNCTION()
	void HandleClicked();

	TWeakObjectPtr<UAcPreWorldScreen> OwnerScreen;
	int64 Gid = 0;
};
