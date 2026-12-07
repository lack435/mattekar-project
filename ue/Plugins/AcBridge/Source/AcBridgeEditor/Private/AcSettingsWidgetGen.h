#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "AcSettingsWidgetGen.generated.h"

/** Generate the committed Blueprint presentation seam over the native settings widget. */
UCLASS()
class UAcSettingsWidgetGenCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
