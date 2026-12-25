#pragma once

#include "AcNativeSessionTypes.h"

#include <optional>

namespace AcCore
{
	struct FPlayerDescriptionQualities;
}

/**
 * The mark a server puts on a speaker's name, and what retail does with it (re/offsets/chat.md, "Speaker markers and
 * the Olthoi garble"): Olthoi and everyone else do not understand each other.
 */
namespace AcNativeSpeakerMarker
{
	inline constexpr uint32 GestureCount = 10;

	bool IsOlthoi(const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities);
	/** Takes the marker off the end of the name and returns it. */
	EAcNativeSpeakerMarker Take(FString& InOutName);
	/** The listener sees a gesture in place of the speaker's words. */
	bool IsGarbled(EAcNativeSpeakerMarker Marker, const std::optional<AcCore::FPlayerDescriptionQualities>& Listener);
	/** One of retail's ten gestures, by the speaker's kind. */
	const TCHAR* GetGesture(bool bOlthoiSpeaker, uint32 Choice);
	/** Turns speech or a custom emote into retail's line: the name and a gesture, with no words quoted. */
	void Garble(FAcNativeGameplayText& InOutText, uint32 Choice);
}
