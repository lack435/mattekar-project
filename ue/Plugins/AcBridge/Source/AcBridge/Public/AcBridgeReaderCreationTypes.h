#pragma once

#include "AcCore/AcCreateObject.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// Copied-out creator and Barber catalog and preview state.
struct FAcPreWorldCreationOptionState
{
	uint32 Kind = 0;
	uint32 NativeIndex = 0;
	uint32 HeritageKey = 0;
	uint32 GenderKey = 0;
	uint32 Flags = 0;
	uint32 DataId0 = 0;
	uint32 DataId1 = 0;
	int32 Value0 = 0;
	int32 Value1 = 0;
	FString Label;
};

struct FAcPreWorldCreationCatalogState
{
	bool bValid = false;
	bool bComplete = false;
	/** v139 (#2903): published for retail's barber page, in world (AC_PREWORLD_CREATION_CATALOG_BARBER). */
	bool bBarber = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint64 Generation = 0;
	uint64 ContentHash = 0;
	uint32 StartAreaCount = 0;
	uint32 HeritageCount = 0;
	uint32 GenderCount = 0;
	uint32 SkillCount = 0;
	uint32 InvalidReason = 0;
	TArray<FAcPreWorldCreationOptionState> Options;
};

struct FAcPreWorldCreationStateState
{
	bool bValid = false;
	bool bComplete = false;
	bool bPreviewValid = false;
	/** v139 (#2903): retail's barber page, in world (AC_PREWORLD_CREATION_STATE_BARBER). */
	bool bBarber = false;
	uint32 Flags = 0;
	uint32 BridgeEpoch = 0;
	uint64 CatalogGeneration = 0;
	uint64 StateGeneration = 0;
	uint64 ContentHash = 0;
	uint32 TotalAttributeCredits = 0;
	uint32 RemainingAttributeCredits = 0;
	uint32 TotalSkillCredits = 0;
	uint32 RemainingSkillCredits = 0;
	uint32 VerificationState = 0;
	uint32 NameEntered = 0;
	uint32 PreviewSetupId = 0;
	uint32 PreviewPartCount = 0;
	uint32 InvalidReason = 0;
	AcPreWorldCreationProposal Echo{};
	TArray<AcPartSwap> PartSwaps;
	TArray<AcTextureOverride> TextureOverrides;
	TArray<AcCore::FTextureMapChange> PartTextureChanges;
	TArray<AcPalShift> PaletteShifts;
	TArray<AcPalette> Palettes;
};
