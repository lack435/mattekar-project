#pragma once

#include "Containers/UnrealString.h"

namespace MattekarContentBootstrapPrivate
{

// An empty DAT directory asks for the lobby default. A missing index is a legacy install.
bool HasLocalSourceIndex(const FString& LocalRoot);
bool ReadLocalSourceKey(const FString& LocalRoot, const FString& DatDirectory,
	const FString& OverlayDirectory, FString& OutKey, FString& OutError);

}
