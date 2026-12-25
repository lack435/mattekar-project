#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "AcEscapeDismissable.generated.h"

UINTERFACE(MinimalAPI)
class UAcEscapeDismissable : public UInterface
{
	GENERATED_BODY()
};

/** A native surface that can consume the shell's ordered Back action. */
class ACBRIDGE_API IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	virtual bool DismissForEscape() = 0;
	/** The gamepad's Start, which works as Escape elsewhere, opens the System Menu over this surface instead. */
	virtual bool LeavesStartToSystemMenu() const { return false; }
};
