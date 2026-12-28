#pragma once

#include "Containers/UnrealString.h"
#include "Templates/Function.h"

namespace MattekarContentBootstrapPrivate
{

// Whether a slot (its root folder) prepared from an earlier state of the session's overlay still serves it.
using FIsEarlierSlotUsable = TFunction<bool(const FString&)>;

// An empty DAT directory asks for the lobby default. A missing index is a legacy install. The slot prepared from
// the overlay as it is wins, then a usable one prepared from it earlier, then the base folder's.
bool HasLocalSourceIndex(const FString& LocalRoot);
bool ReadLocalSourceKey(const FString& LocalRoot, const FString& DatDirectory,
	const FString& OverlayDirectory, FString& OutKey, FString& OutError, const FIsEarlierSlotUsable& IsEarlierSlotUsable = {});

// The editor's custom-DAT index (editor-sources.json, written by tools/dev_custom_world.py) beside
// a legacy Local: slots only, no default. An empty key means the session keeps the legacy set.
bool HasEditorLocalSourceIndex(const FString& LocalRoot);
bool ReadEditorLocalSourceKey(const FString& LocalRoot, const FString& DatDirectory,
	const FString& OverlayDirectory, FString& OutKey, FString& OutError, const FIsEarlierSlotUsable& IsEarlierSlotUsable = {});

}
