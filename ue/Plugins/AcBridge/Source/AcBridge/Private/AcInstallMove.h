#pragma once

#include "Containers/UnrealString.h"

/**
 * A moved install (ADR 0047 "Moving an install") keeps the copy it was moved from until a game started from the new
 * folder has closed normally. The front door cannot tell that from the exit code on every PC, so the game notes it.
 */
namespace AcInstallMove
{
	/** The game is usable: when the player closes it, the install gets the note. Once per run; no install, no note. */
	void RecordAtNormalClose();

	/** Write the note at the root of a moved install whose earlier copy is still there. Returns whether it was written. */
	bool RecordPlayed(const FString& InstallRoot);
}
