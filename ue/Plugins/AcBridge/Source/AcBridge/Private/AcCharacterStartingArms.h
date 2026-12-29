#pragma once

#include "Containers/Array.h"

struct FAcNativeHeldLook;

namespace AcCore
{
	struct FStartingArms;
}

/** What a new character's arms look like in hand (#9476). */
namespace AcCharacterStartingArms
{
	/** Arms as a look record holds them, the weapon first, then the shield or the ammunition; empty for empty hands. */
	TArray<FAcNativeHeldLook> MakeHeld(const AcCore::FStartingArms& Arms);
}
