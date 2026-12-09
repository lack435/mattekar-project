#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

FString AcResolveNativeDatDirectory();
TArray<FString> AcFindMissingNativeDats(const FString& Directory);
