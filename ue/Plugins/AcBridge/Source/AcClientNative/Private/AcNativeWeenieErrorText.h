#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/**
 * Retail's sentence and chat type, using the wire argument for every %s slot.
 * A known non-chat notice returns true with empty text. Unknown codes return false;
 * the caller uses retail's silent default. See re/wire/communication-events.md.
 */
bool AcFormatNativeWeenieError(uint32 Code, const FString& Argument, FString& OutText, uint32& OutChatType);

/**
 * #10364: the code tells of something that happened (a success, a change, someone else's doing), or is a spell that
 * fizzled, so its sentence is not a refusal of what the player just asked for.
 */
bool AcIsNativeWeenieErrorNews(uint32 Code);
