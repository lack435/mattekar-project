#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/MathFwd.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UWorld;

/** What the player sees when a gamepad button looks for something (#9506): asked once a press, never every frame. */
namespace AcGamepadSight
{
	/** Those of Actors near Player that a wall or a floor hides from them. */
	TArray<uint32> FindBehindWalls(const UWorld& World, const AActor& Player, const TMap<uint32, TWeakObjectPtr<AActor>>& Actors);
	/** Those of Actors within radar range that are on screen with no wall between them and Player. In a crowd
	 *  only the nearest are looked at for walls: farther ones count as seen. */
	TArray<uint32> FindInSight(const UWorld& World, const AActor& Player, const TMap<uint32, TWeakObjectPtr<AActor>>& Actors,
		TFunctionRef<bool(const FVector&)> IsOnScreen);
}
