#pragma once

#include "CoreMinimal.h"

/**
 * The Settings Gameplay page's section an option shows under (#2534). The page's order is its own
 * (UAcSettingsWidget::RebuildGameplayRows); a value names its heading widget, so a new section goes last.
 */
enum class EAcPlayerOptionSection : uint8
{
	Social,
	Fellowship,
	RadarAndTargeting,
	Crafting,
	Chat,
	Movement,
	CombatPanel,
	OriginalViewCharacter,
	Appearance,
};

/** One reviewed client-owned gameplay option exposed by ADR 0021 P4. */
struct ACBRIDGE_API FAcPlayerOptionDefinition
{
	FName Id;
	uint32 NativeOptionId = 0u;
	FText DisplayName;
	FText Description;
	bool bInvertNativeValue = false;
	EAcPlayerOptionSection Section = EAcPlayerOptionSection::Social;
	/** Other words players use for it, for Settings' search. */
	FText SearchWords;
};

namespace AcPlayerOptionCatalog
{
	inline const FName DisplayChatTimestamps(TEXT("gameplay.display_chat_timestamps"));
	inline constexpr uint32 SideBySideVitalsOptionId = 19u;
	inline constexpr uint32 DisplayWorldTooltipsOptionId = 8u;
	inline constexpr uint32 DisplaySpellDurationsOptionId = 21u;
	inline constexpr uint32 DisableDistanceFogOptionId = 48u;

	/** Every option, in the order Apply submits them (the Gameplay page shows them by section). */
	ACBRIDGE_API const TArray<FAcPlayerOptionDefinition>& Entries();
	/** A section's heading on the Gameplay page. */
	ACBRIDGE_API FText SectionTitle(EAcPlayerOptionSection Section);
	ACBRIDGE_API const FAcPlayerOptionDefinition* Find(FName Id);
	ACBRIDGE_API const FAcPlayerOptionDefinition* FindNative(uint32 NativeOptionId);
	ACBRIDGE_API bool ToPlayerValue(
		const FAcPlayerOptionDefinition& Definition, bool bNativeValue);
	ACBRIDGE_API bool ToNativeValue(
		const FAcPlayerOptionDefinition& Definition, bool bPlayerValue);
}
