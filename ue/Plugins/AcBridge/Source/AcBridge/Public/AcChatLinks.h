#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/**
 * A link in a chat line (#5489): retail's <Tell:IIDString:id:text>label<\Tell> markup, which Decal
 * plugins write. The line shows the label; a click hands the id and text to the plugins, as the
 * retail client's TextTag_IIDString click does.
 */
struct FAcChatLink
{
	/** The label's first character and length in the line as shown. */
	int32 Start = 0;
	int32 Length = 0;
	uint32 Id = 0;
	/** What the plugin reads on a click: the tag's string after the id (it may hold more colons). */
	FString Text;
};

namespace AcChatLinks
{
	/**
	 * The line as shown, its links' labels in place of their markup, into OutShown, and each link into OutLinks.
	 * False (both left empty) when Raw holds no well-formed link; markup that is not well formed is left as written.
	 * The id is decimal or 0x-prefixed hex, as retail writes it.
	 * The closing tag accepts one or two literal backslashes, as used by Decal plugins.
	 */
	ACBRIDGE_API bool Parse(const FString& Raw, FString& OutShown, TArray<FAcChatLink>& OutLinks);
}
