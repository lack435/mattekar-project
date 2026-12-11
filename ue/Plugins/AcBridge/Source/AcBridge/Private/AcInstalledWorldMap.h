#pragma once

#include "AcMapPoi.h"

struct FMattekarLocalBootstrapSnapshot;

struct FAcInstalledWorldMap
{
	FString PackPath;
	FString PackDigest;
	FAcMapPoiSource PoiSource;
};

FAcInstalledWorldMap AcFindWorldMapForSession(const FString& GameDirectory, const FString& ExecutableDirectory,
	const FString& SourceIdentity, const FMattekarLocalBootstrapSnapshot& Local);
