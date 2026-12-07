#pragma once

#include "HAL/Platform.h"

class FConfigFile;
struct FAcUiCombatHit;

/**
 * Chat Settings' combat options (#2114): which combat records on the character Chat leaves out, for every
 * chat window at once. Only Chat's log skips them; floating combat text and every other reader of the
 * model's combat events still gets them. Both off by default. Saved with the player's other UI settings,
 * as the chat colours are: MattekarUser.ini, [Mattekar.ChatCombat], `Version=1`,
 * `HideZeroDamageHitsOnYou=True` and `HideEvadesOnYou=True` while on (an option that is off has no key; a
 * missing or unreadable key is off).
 */
struct FAcChatCombatOptions
{
	static constexpr const TCHAR* ConfigSection = TEXT("Mattekar.ChatCombat");
	static constexpr const TCHAR* HideZeroDamageKey = TEXT("HideZeroDamageHitsOnYou");
	static constexpr const TCHAR* HideEvadesKey = TEXT("HideEvadesOnYou");
	static constexpr int32 Version = 1;

	/** Hide a hit on the character that removed no health. */
	bool bHideZeroDamageHitsOnYou = false;
	/** Hide an attack on the character that it evaded (a spell it resisted is one: the bridge records it so). */
	bool bHideEvadesOnYou = false;

	/** Replace the options with File's section; a missing key is off. */
	void Load(const FConfigFile& File);
	/** Write the options into File's section: Version, and a key for each option that is on. */
	void Save(FConfigFile& File) const;
	/**
	 * These options keep Hit out of Chat: an incoming structured record (never the character's own attack,
	 * never retail's composed prose) that is an evasion while evasions are hidden, or a hit for 0 while
	 * those are.
	 */
	bool Hides(const FAcUiCombatHit& Hit) const;

	bool operator==(const FAcChatCombatOptions& Other) const
	{
		return bHideZeroDamageHitsOnYou == Other.bHideZeroDamageHitsOnYou && bHideEvadesOnYou == Other.bHideEvadesOnYou;
	}
	bool operator!=(const FAcChatCombatOptions& Other) const { return !(*this == Other); }
};
