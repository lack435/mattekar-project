#pragma once

#include "AcCore/AcCastingGameplay.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

namespace AcCore { struct FInboundMessage; }

struct FAcNativeCastCommand
{
	uint32 SpellId = 0;
};

// Why the cast is not sent, for the player; empty when it is. TargetName is the selected object's, for a refused target.
FString AcNativeCastRefusal(AcCore::ESpellCastOutcome Outcome, const FString& TargetName);
void AcLogNativeEnchantmentUpdate(const AcCore::FInboundMessage& Message);
