#pragma once

#include "Containers/UnrealString.h"

class UWorld;

/**
 * Drive the in-PIE light slot editor (#2928): open, close, status, tool, click, focus, add, select,
 * move, nudge, set, delete, minimum, new_room, add_cell, remove_cell, undo, save. ArgsJson is a JSON
 * object of the action's arguments (empty for none); returns the editor's status JSON, or an error JSON.
 */
ACBRIDGE_API FString AcControlLightSlotEdit(UWorld& World, const FString& Action, const FString& ArgsJson);
