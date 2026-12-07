#pragma once

#include "CoreMinimal.h"

// Footstep contact-burst systems (NS_AcContact*) and their lit procedural sprite material.
namespace AcContactNiagaraGenerator
{
	/** Build M_AcContactSprite and every contact system; 0 on success. */
	int32 Generate();
}
