#pragma once

#include "AcBridgeReaderTypes.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcDerivedQualities.h"
#include "AcCore/AcSpellDat.h"

namespace AcCore
{
	class FShadowState;
}
struct FAcNativeCharacterData;

struct FAcCoreCharacterTables
{
	AcCore::FQualityTables Qualities;
	std::map<uint32_t, AcCore::FSpellBase> Spells;
};

bool AcLoadCoreCharacterTables(FAcCoreCharacterTables& OutTables);
bool AcLoadCoreCharacterTables(FAcCoreCharacterTables& OutTables, const FString& Directory);

// The retail snapshot supplies the identity and quotes for the existing advancement mailbox.
// Character values are read from the wire model using the installed game's formula tables.
bool AcProjectCoreCharacter(const AcCore::FShadowState& State, const FAcCoreCharacterTables& Tables,
	const FAcCharacterSnapshotState& Retail, FAcCharacterSnapshotState& OutCharacter,
	FAcCharacterBuffSplitState& OutSplit);

bool AcProjectNativeCharacter(const FAcNativeCharacterData& Source, const FAcCoreCharacterTables& Tables,
	uint32 SessionEpoch, uint32 Revision, FAcCharacterSnapshotState& OutCharacter, FAcCharacterBuffSplitState& OutSplit,
	const AcCore::FClientVitaeCurve& VitaeCurve = AcCore::RetailClientRules.Vitae);
