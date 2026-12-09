#pragma once

#include "AcMapPoi.h"

struct FAcInstalledWorldMap
{
	FString PackPath;
	FString PackDigest;
	FAcMapPoiSource PoiSource;
};

FAcInstalledWorldMap AcFindInstalledWorldMap(const FString& GameDirectory, const FString& SourceIdentity);
