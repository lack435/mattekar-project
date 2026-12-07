#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/Platform.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"

class UAcAuthoredPropComponent;
class UAcFireplaceFireComponent;
class UWorld;

// The kits and fires the fire tests place, shared by more than one of them (AcFireplaceFireTests.cpp defines
// them; AcCoalBrazierGameFireTests.cpp uses them too).
struct FAcFireKitTestFixture
{
	static UAcAuthoredPropComponent* SpawnKit(UWorld& World, uint32 Identity, const FVector& Where, const FRotator& Turn);
	static UAcFireplaceFireComponent* SpawnGameFire(UWorld& World, const FVector& Where, uint32 Setup = 0x02000485);
};

#endif
