#pragma once

#include "AcMapWindow.h"

#include "AcMapP5ProbeWindow.generated.h"

/** Intentionally incomplete configured map window used only by the P5 fallback proof. */
UCLASS()
class UAcMapP5ProbeWindow final : public UAcMapWindow
{
	GENERATED_BODY()

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
};
