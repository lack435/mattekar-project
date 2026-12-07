#pragma once

#include "CoreMinimal.h"

class UWorld;
class UAcBridgeSubsystem;

// Shared helpers for the UAcBridgeToolset implementation, split across cohesive TUs.
namespace AcBridgeToolsetPrivate
{
	void RaiseError(const FString& Message);
	UWorld* GetActiveWorld();
	UAcBridgeSubsystem* GetMirrorSubsystem();
}
