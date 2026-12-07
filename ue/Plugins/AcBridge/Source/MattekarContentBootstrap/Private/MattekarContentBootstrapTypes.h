#pragma once

// Shared record-model structs for the pre-mount content bootstrap, split out of
// MattekarContentBootstrap.cpp so the stateless parse/hash toolkit
// (MattekarContentBootstrapRecords) and the stateful validation/mount core share one
// definition. They live in namespace MattekarContentBootstrapPrivate (external linkage)
// rather than a per-TU anonymous namespace: the module uses unity builds and amalgamates
// the MattekarRendition parser clone, so a named namespace keeps these names from
// colliding across the merged translation units or a monolithic Shipping link. Pure code
// motion -- the shapes are unchanged.

#include "CoreMinimal.h"

namespace MattekarContentBootstrapPrivate
{
	struct FArtifactRow
	{
		FString Name;
		uint64 Bytes = 0;
		FString Sha256;
	};

	struct FInstall
	{
		FString PackId;
		FString ContentId;
		FString BuiltAgainstBaseContentId;
		FString ProducerId;
		FString ProducerVersion;
		uint32 ContractMinimum = 0;
		uint32 ContractMaximum = 0;
		uint64 Generation = 0;
		FArtifactRow Envelope;
		FArtifactRow Catalog;
		TArray<FArtifactRow> Containers;
		TArray<FArtifactRow> Loose;
	};

	struct FActive
	{
		FString PackId;
		FString ContentId;
		FString SetRelativePath;
		FString InstallRecordPath;
		FString InstallRecordSha256;
		uint64 Generation = 0;
		FString PreviousContentId;
		uint64 PreviousGeneration = 0;
		bool bHasPrevious = false;
	};
}
