#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "AcImportPathScrub.generated.h"

/**
 * Strips machine-specific paths from assets' import data and re-saves them.
 *
 * Unreal records where an asset was imported from: the source file path, and for Interchange
 * imports also a factory node id and a node graph that embed the absolute path. None of it is
 * used at runtime; it only drives Reimport. ScrubImportPaths clears the Interchange node id,
 * node graph and pipelines, and re-points each source file at a checkout-relative location
 * (ue/SourceArt/... when the source lives there, ue/Saved/GeneratedImport/<file> otherwise),
 * which Unreal stores relative to the package. With the pipelines cleared, a later Reimport
 * runs as a fresh import with the default pipelines.
 *
 * Callable from editor Python (unreal.AcImportPathScrub.scrub_import_paths) and from the
 * AcBridgeEditor.AcScrubImportPaths commandlet. Imports into committed content (/Game/Mattekar/)
 * are also scrubbed automatically as they complete (RegisterAutoScrub), before the importer
 * saves, so a re-import never writes the paths back.
 */
UCLASS()
class UAcImportPathScrub final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Packages are /Game/... names or repo paths (ue/Content/....uasset). Returns the number
	 * that failed (no asset, no import data, import data that records no source, or a failed
	 * save); OutReport has one line per package.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Import")
	static int32 ScrubImportPaths(const TArray<FString>& Packages, bool bDryRun, TArray<FString>& OutReport);

	/** True for packages that are committed content, whose import data must stay neutral. */
	static bool IsCommittedContentPackage(const FString& PackageName);

	/**
	 * Scrubs one freshly imported asset in memory (no save) when it lives in committed content
	 * and its import data is not already neutral. Returns true when it changed the asset;
	 * OutChange describes the source re-pointing.
	 */
	static bool ScrubImportedAsset(UObject* Asset, FString& OutChange);

	/** Hooks Interchange and legacy import/reimport completion; called by the editor module. */
	static void RegisterAutoScrub();
	static void UnregisterAutoScrub();
};
