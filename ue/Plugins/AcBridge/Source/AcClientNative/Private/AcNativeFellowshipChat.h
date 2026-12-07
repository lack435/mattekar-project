#pragma once

#include "AcCore/AcSocialMessages.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"

/**
 * #6730: the chat lines retail's client writes itself when its fellowship changes (re/wire/fellowship-presentation.md,
 * "Chat lines"). Keeps the fellowship as the last event left it: the world state has already applied the event when
 * the session observes it, and has taken the event's names and members for its own.
 */
class FAcNativeFellowshipChat final
{
public:
	/**
	 * The lines PlayerId's client writes for Event, in order. Applied is the fellowship as the world state holds it
	 * after the event (none: no fellowship); only the event's type and ids are read, never its names or members.
	 */
	TArray<FString> Observe(const AcCore::FSocialEvent& Event, const AcCore::FFellowshipFullUpdate* Applied,
		uint32 PlayerId);

private:
	void Keep(const AcCore::FFellowshipFullUpdate& Fellowship);
	void Leave();
	FString FindName(uint32 CharacterId) const;

	bool bInFellowship = false;
	FString Name;
	uint32 LeaderId = 0;
	TMap<uint32, FString> Members;
};
