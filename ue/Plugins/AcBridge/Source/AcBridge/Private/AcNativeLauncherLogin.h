#pragma once

#include "AcNativeSessionTypes.h"

/**
 * A launcher never substitutes another character for a missing or unavailable name. The server marks an
 * admin character's roster name with a leading '+', which a launcher's saved name usually omits; an exact
 * match wins over the marked one, and an exact match that is unavailable never falls back to it.
 */
inline uint32 AcFindLauncherCharacter(TConstArrayView<FAcNativeCharacter> Characters, const FString& Name)
{
	if (Name.IsEmpty())
	{
		return 0;
	}
	const FString AdminName = Name.StartsWith(TEXT("+")) ? FString() : TEXT("+") + Name;
	uint32 AdminMatch = 0;
	bool bExactNamed = false;
	for (const FAcNativeCharacter& Character : Characters)
	{
		const bool bAvailable = !Character.bDeleted && Character.GreyedSeconds == 0;
		if (Character.Name.Equals(Name, ESearchCase::IgnoreCase))
		{
			if (bAvailable)
			{
				return Character.Id;
			}
			bExactNamed = true;
		}
		else if (bAvailable && !AdminMatch && !AdminName.IsEmpty() && Character.Name.Equals(AdminName, ESearchCase::IgnoreCase))
		{
			AdminMatch = Character.Id;
		}
	}
	return bExactNamed ? 0 : AdminMatch;
}
