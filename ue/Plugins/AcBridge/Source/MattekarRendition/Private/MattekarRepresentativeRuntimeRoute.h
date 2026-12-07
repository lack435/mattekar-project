#pragma once

// Representative runtime-route builders lifted verbatim from the top anonymous namespace of
// MattekarRenditionSubsystem.cpp. These build the self-contained runtime(archive)+cooked candidate
// pairs the subsystem's Resolve*/ApplyRepresentationPlan methods attach. The module uses unity
// builds, so callers qualify these explicitly (MattekarRenditionSubsystemInternal::Foo(...)) rather
// than a file-scope using-directive, matching the convention in MattekarRenditionSubsystemInternal.h.

#include "CoreMinimal.h"
#include "MattekarRenditionSubsystem.h"

namespace MattekarRenditionSubsystemInternal
{
	bool DecodeHexDigest(const FString& Text, TArray<uint8>& Out);
	bool AttachRepresentativeRuntimeRoute(FMattekarRenditionAssetResolution& Resolution);
	bool BuildRepresentativeSkeletalRoute(
		FMattekarRenditionAssetResolution& Resolution,
		uint32 SetupDid,
		const FMattekarExactArchiveArtifactV1& Artifact);
	bool BuildRepresentativeSetupMeshRoute(
		FMattekarRenditionAssetResolution& Resolution,
		uint32 SetupDid,
		const FMattekarExactArchiveArtifactV1& Artifact,
		TOptional<uint32> PlacementVariant = TOptional<uint32>());
	bool BuildRepresentativeWaveRoute(
		FMattekarRenditionAssetResolution& Resolution,
		uint32 WaveDid,
		const FMattekarExactArchiveArtifactV1& Artifact,
		EMattekarRenditionChoiceV1 Requested);
}
