#pragma once

#include "AcUiChatTypes.h"
#include "Containers/Array.h"
#include "UObject/Object.h"
#include "AcUiChatTestListener.generated.h"

/** Minimal UObject receiver for UAcUiChat dynamic delegate automation tests (#10581). */
UCLASS(Transient, NotBlueprintType)
class UAcUiChatTestListener final : public UObject
{
	GENERATED_BODY()

public:
	TArray<FAcUiChatCommandInvocation> Invocations;
	int32 CommandsChangedCount = 0;

	/** Optional word to unregister from inside HandleCommand (re-entrancy test). */
	UPROPERTY(Transient)
	TObjectPtr<class UAcUiChat> ReentrantChat = nullptr;
	FString ReentrantUnregisterWord;

	UFUNCTION()
	void HandleCommand(FAcUiChatCommandInvocation Invocation);

	UFUNCTION()
	void HandleCommandsChanged();
};
