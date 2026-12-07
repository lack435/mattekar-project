#pragma once

#include "AcCore/AcCastingGameplay.h"
#include "HAL/Platform.h"

namespace AcCore { struct FInboundMessage; }

struct FAcNativeCastCommand
{
	uint32 SpellId = 0;
};

const TCHAR* AcNativeCastRefusal(AcCore::ESpellCastOutcome Outcome);
void AcLogNativeEnchantmentUpdate(const AcCore::FInboundMessage& Message);
