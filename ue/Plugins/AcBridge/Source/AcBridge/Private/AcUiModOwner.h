#pragma once

#include "Containers/UnrealString.h"

class UObject;

/** Which installed mod an object the mod API was called with belongs to (#10577). */
namespace AcUiModOwner
{
	/**
	 * The plugin whose content defines Owner's class, by the class package's mount point; the mount point itself when no
	 * plugin has that name, and empty for a class of the game's own.
	 */
	FString FindModName(const UObject* Owner);

	/** FindModName as one folder name, else the class's name: ASCII letters, digits, '_' and '-', at most 64. */
	FString MakeFolderName(const UObject* Owner);
}
