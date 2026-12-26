#pragma once

#include "AcChatTabs.h"
#include "AcCore/AcClientRuleProfile.h"

class UAcBridgeSubsystem;
class UObject;

/**
 * What the server the player is on supports (AcCore::FClientRuleProfile::Supports). The interface leaves out the tabs,
 * buttons, menu entries and settings of a feature it does not. Ask again whenever a window opens: another server may
 * follow in the same run.
 */
namespace AcServerFeatures
{
	const AcCore::FClientRuleProfile& GetRules(const UAcBridgeSubsystem* Subsystem);
	bool IsSupported(const UAcBridgeSubsystem* Subsystem, AcCore::EServerFeature Feature);
	/** The same, from a widget or anything else in a world. */
	bool IsSupportedIn(const UObject& Context, AcCore::EServerFeature Feature);
	/** Whether the chat settings and filters list a kind of line. */
	bool IsChatKindOffered(const UObject& Context, EAcChatKind Kind);
	/** Whether the character can wear anything at a paper doll place (the item location bits it equips to). */
	bool IsEquipLocationSupported(const UObject& Context, uint32 Location);
	/** The player options (a bit for each native option id) that only serve features the server does not support. */
	uint64 GetUnsupportedPlayerOptions(const UAcBridgeSubsystem* Subsystem);
	/** Whether the server has spells of a school (5 is Void) and of a level. */
	bool IsSpellSchoolSupported(const UAcBridgeSubsystem* Subsystem, int32 School);
	bool IsSpellLevelSupported(const UAcBridgeSubsystem* Subsystem, int32 Level);
	/**
	 * The DATs' words about a profession, without their last paragraph where that lists skills the server does not have.
	 */
	FString GetProfessionText(const UObject& Context, const FString& Lore);
}
