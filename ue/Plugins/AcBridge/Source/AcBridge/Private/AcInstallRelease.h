#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

/**
 * The release this process runs from, when it runs from a player's install (ADR 0047): setup installs a verified
 * release under versions/<version>/ and writes the install's channel beside it (current.json). The character-select
 * build stamp shows this version and channel.
 */
struct FAcInstallRelease
{
	/** The running payload's version (its versions/ directory). */
	FString Version;
	/** test, beta or stable; empty when the install's state does not name one for this version. */
	FString Channel;
};

namespace AcInstallRelease
{
	/** The release ExecutablePath belongs to; unset for the editor and for a build not run from an install. */
	TOptional<FAcInstallRelease> Find(const FString& ExecutablePath, bool bIsEditor);
}
