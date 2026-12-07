#pragma once

#include "HAL/Platform.h"

class UStaticMeshComponent;

namespace AcTownWallTorches
{
bool Supports(uint32 Shape);
void Attach(UStaticMeshComponent& Source, uint32 Shape);
/** After a slot table edit: attach the torch to a room the slots no longer own, remove it from one they now do. */
void Refresh(UStaticMeshComponent& Source, uint32 Shape);
}
