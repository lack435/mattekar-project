#include "AcBridgeToolset.h"
#include "AcBridgeToolsetInternal.h"
#include "AcLightSlotEdit.h"

FString UAcBridgeToolset::ControlLightSlots(const FString& Action, const FString& ArgsJson)
{
	UWorld* World = AcBridgeToolsetPrivate::GetActiveWorld();
	return World ? AcControlLightSlotEdit(*World, Action, ArgsJson) : TEXT("{\"error\":\"No active world\"}");
}
