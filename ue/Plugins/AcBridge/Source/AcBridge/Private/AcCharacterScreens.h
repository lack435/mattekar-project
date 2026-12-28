#pragma once

#include "Containers/UnrealString.h"

class IConsoleVariable;

/**
 * The switch for the character select and create screens built around the character (#9476): ac.CharacterScreens.
 * Off by default; on for an install on the test channel (docs/release-runbook.md "Risky features behind a switch").
 * An editor, PIE or loose build has no channel, so it stays off there: set ac.CharacterScreens 1 to use it. A value
 * set in an ini, on the command line or in the console always wins over the channel's default.
 */
namespace AcCharacterScreens
{
	/** Whether the new screens are on now. The look records they draw from are kept either way (UAcCharacterLookDomain). */
	bool IsEnabled();

	/** Gives the switch Channel's default (empty: no install) unless something has set it; whether that turned it on. */
	bool ApplyChannelDefault(IConsoleVariable& Variable, const FString& Channel);

	/** Applies this install's default, once at module startup. */
	void ApplyStartupDefault();
}
