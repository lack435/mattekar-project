#pragma once

#include "AcCore/AcSpellDat.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

struct FAcNativeKnownSpell
{
	uint32 Id = 0;
	AcCore::FSpellBase Definition;
	bool bLearned = true;
};

struct FAcNativeSpellFavorites
{
	TArray<FAcNativeKnownSpell> Bars[8];
	uint32 EndowmentItemId = 0;
	FAcNativeKnownSpell Endowment;
	bool bReady = false;
};

struct FAcNativeSpellbook
{
	uint32 PlayerId = 0;
	TArray<FAcNativeKnownSpell> Spells;
	TArray<AcMagicEffect> Effects;
};
