#pragma once

#include "CoreTypes.h"

class AActor;
class UAcBridgeSubsystem;
struct AcObject;
struct FAcActorMirrorState;

namespace AcDrudgeDoorHeader
{
inline constexpr uint32 DoubleDoorSetup = 0x0200024F;
void Reconcile(AActor& Actor, const AcObject& Object, UAcBridgeSubsystem& Bridge, FAcActorMirrorState& State);
}

