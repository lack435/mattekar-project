#pragma once

#include "AcUiModLogic.h"
#include "Templates/Function.h"
#include "AcUiModTestLogic.generated.h"

/** A mod's logic for the #10577 automation tests: it records what it is called with. */
UCLASS(Transient, NotBlueprintable, NotBlueprintType)
class UAcUiModTestLogic : public UAcUiModLogic
{
	GENERATED_BODY()

public:
	/** "Toggle+" for a press, "Toggle-" for a release. */
	TArray<FString> HotkeyCalls;
	int32 EventCalls = 0;
	/** Done inside HandleHotkey, after it records the call. */
	TFunction<void()> DuringHotkey;

	UFUNCTION()
	void HandleHotkey(FString Hotkey, bool bPressed);

	UFUNCTION()
	void HandleEvent();
};
