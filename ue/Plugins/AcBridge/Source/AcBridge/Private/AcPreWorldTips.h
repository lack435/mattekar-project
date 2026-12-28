#pragma once

// The tip card on the character list (UAcPreWorldScreen::RefreshTip): one short tip about a Mattekar
// system, chosen at random among those that apply to this player. A tip that names a key reads the
// player's own binding, and one whose system is off in this build (feedback) is left out.

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

struct FAcInputBindingSet;

namespace AcPreWorldTips
{
	enum class ETip : uint8
	{
		OriginalViewToggle,
		Feedback,
		EditHud,
		SplitSpellBar,
		Count,
	};

	/** What a tip may depend on. */
	struct FContext
	{
		/** The player's active bindings; null leaves out every tip that names a key. */
		const FAcInputBindingSet* Bindings = nullptr;
		bool bFeedbackAvailable = false;
		/** The character screens built around the character (#9476), whose tips only inform. */
		bool bOverScene = false;
		/** A gamepad was used last: its buttons are named, and what only a key does is left out. */
		bool bGamepad = false;
	};

	/** The keyboard and mouse keys bound to an action, as a player reads them ("G or F7"); empty when it has none. */
	FString DescribeKeys(const FAcInputBindingSet& Bindings, FName ActionId);
	/** A tip's words for this player; empty when it does not apply to them. */
	FText Describe(ETip Tip, const FContext& Context);
	/** What a player with no character yet is told instead: how to move, whom to talk to, where they begin, how to heal. */
	TArray<FText> DescribeFirstSteps(const FContext& Context);
	/** The tips that apply to this player, in the list's order. */
	TArray<ETip> Applicable(const FContext& Context);
}
