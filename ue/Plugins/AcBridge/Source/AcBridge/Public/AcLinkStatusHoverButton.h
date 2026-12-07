#pragma once

#include "CoreMinimal.h"
#include "Components/Button.h"
#include "AcLinkStatusHoverButton.generated.h"

/** Mouse-only hit target for the quiet link-status tooltip. */
UCLASS()
class ACBRIDGE_API UAcLinkStatusHoverButton final : public UButton
{
	GENERATED_BODY()
public:
	UAcLinkStatusHoverButton(const FObjectInitializer& ObjectInitializer);
};
