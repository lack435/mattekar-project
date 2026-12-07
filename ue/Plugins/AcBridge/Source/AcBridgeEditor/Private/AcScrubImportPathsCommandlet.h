#pragma once

#include "Commandlets/Commandlet.h"

#include "AcScrubImportPathsCommandlet.generated.h"

/**
 * Strips machine-specific paths from the import data of the listed assets and re-saves them
 * (see UAcImportPathScrub).
 *
 *   -run=AcBridgeEditor.AcScrubImportPaths -List=<file> [-DryRun]
 *
 * <file> holds one package per line, as /Game/... or as a repo path (ue/Content/....uasset).
 */
UCLASS()
class UAcScrubImportPathsCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
