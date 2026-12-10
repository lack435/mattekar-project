#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

class UAcBridgeSubsystem;

struct FAcNativeDatFolder
{
	FString Id;
	FString Name;
	FString Directory;
};

FString AcResolveNativeDatDirectory(const FString& FolderId = {});
FString AcResolveSessionDatDirectory(const UAcBridgeSubsystem* Subsystem);
FString AcResolveDatOverlaySourceKey(const FString& DatDirectory, const FString& FolderId);
TArray<FAcNativeDatFolder> AcConfiguredDatFolders();
TArray<FString> AcFindMissingNativeDats(const FString& Directory);
