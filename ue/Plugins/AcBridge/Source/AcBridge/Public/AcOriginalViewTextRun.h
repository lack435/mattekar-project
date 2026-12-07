#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"

// Retail text runs, apart from AcOriginalViewUiAppearance.h so a header that only keeps text (#7172) does not
// recompile with every change to the retail window interface.

/** The speaker name or the Decal click payload and ID. */
struct FAcOriginalViewTextTag
{
	FString Text;
	TOptional<uint32> PluginId;
};

/** One run of a retail text log line (re/wire/ui-chat.md). Tags take the log's tag color. */
struct FAcOriginalViewTextRun
{
	FString Text;
	/** A8R8G8B8. */
	uint32 Color = 0xFFFFFFFFu;
	bool bTag = false;
	FAcOriginalViewTextTag PluginTag{};
};

/** Foreground color for a UTF-16 range within a static label; the rest keeps the layout's color. */
struct FAcRetailTextColorRange
{
	int32 Start = 0;
	int32 Count = 0;
	uint32 Color = 0xFFFFFFFFu;
	bool operator==(const FAcRetailTextColorRange&) const = default;
};
