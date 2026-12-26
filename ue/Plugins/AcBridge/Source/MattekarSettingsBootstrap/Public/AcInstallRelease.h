#pragma once

#include "Containers/UnrealString.h"
#include "Misc/CommandLine.h"
#include "Misc/Optional.h"

/**
 * The release this process runs from, when it runs from a player's install (ADR 0047): setup installs a verified
 * release under versions/<version>/ and writes the install's channel beside it (current.json). The character-select
 * build stamp shows this version and channel, and the settings bootstrap keys test-only defaults on the channel; it
 * runs before ICU is up, so this reads no regular expression.
 */
struct FAcInstallRelease
{
	/** The running payload's version (its versions/ directory). */
	FString Version;
	/**
	 * The channel whose defaults this run takes: test, beta or stable. It is the install's own unless the host passed on
	 * a -flavor switch (bridge/tools/flavor.h); empty when neither names one.
	 */
	FString Channel;
	/** The install's own channel; empty when the install's state does not name one for this version. */
	FString InstalledChannel;
};

namespace AcInstallRelease
{
	/** The release ExecutablePath belongs to; unset for the editor and for a build not run from an install. */
	MATTEKARSETTINGSBOOTSTRAP_API TOptional<FAcInstallRelease> Find(const FString& ExecutablePath, bool bIsEditor,
		const TCHAR* CommandLine = FCommandLine::Get());

	/** The channel CommandLine asks to play as (-MattekarFlavor=); empty without one, or when it names no channel. */
	MATTEKARSETTINGSBOOTSTRAP_API FString ReadFlavor(const TCHAR* CommandLine);
}
