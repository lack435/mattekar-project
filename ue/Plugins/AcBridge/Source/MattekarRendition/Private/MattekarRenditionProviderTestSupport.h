#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarRenditionCatalog.h"
#include "MattekarRenditionSubsystem.h"

// Shared fixtures for the MattekarRendition provider-plan and discovery
// automation tests. These build synthetic provider records / catalog authority
// summaries and are exercised by both MattekarRenditionProviderPlanTests.cpp and
// MattekarRenditionProviderDiscoveryTests.cpp, so they live here rather than as
// file-local helpers. Definitions in MattekarRenditionProviderTestSupport.cpp.
namespace MattekarRenditionProviderTestSupport
{
	TArray<uint8> MakeTestSpellIconKey(uint32 IconDid);

	FMattekarRenditionProviderRecord MakeTestIconProvider(
		uint32 IconDid,
		EMattekarRenditionPackRole Role,
		EMattekarRenditionChoiceV1 Rendition,
		const TCHAR* PackId,
		const TCHAR* CandidateId,
		const TCHAR* Path);

	FMattekarRenditionProviderRecord MakeTestWaveProvider(
		uint32 WaveDid,
		EMattekarRenditionChoiceV1 Rendition,
		const TCHAR* CandidateId,
		const TCHAR* Path);

	FMattekarRenditionProviderRecord MakeTestParticleTextureProvider(
		uint32 GfxDid,
		EMattekarRenditionChoiceV1 Rendition,
		const TCHAR* CandidateId,
		const TCHAR* Path);

	/** The Environment celestial texture owner (#1832): the particle layout with the
	 *  "celestial-tex" usage role. */
	FMattekarRenditionProviderRecord MakeTestCelestialTextureProvider(
		uint32 GfxDid,
		EMattekarRenditionChoiceV1 Rendition,
		const TCHAR* CandidateId,
		const TCHAR* Path);

	TArray<uint8> MakeTestSetupMeshKey(
		uint32 SetupDid,
		TOptional<uint32> PlacementVariant = {});

	FMattekarRenditionProviderRecord MakeTestSetupMeshProvider(
		uint32 SetupDid,
		TOptional<uint32> PlacementVariant,
		EMattekarRenditionPackRole Role,
		EMattekarRenditionChoiceV1 Rendition,
		const TCHAR* PackId,
		const TCHAR* CandidateId,
		const TCHAR* Path);

	void AppendTestContextU16(TArray<uint8>& Out, uint16 Value);

	void AppendTestContextU32(TArray<uint8>& Out, uint32 Value);

	TArray<uint8> MakeTestContextualMeshPreimage(
		const ANSICHAR* Recipe,
		const ANSICHAR* Source);

	FMattekarRenditionProviderRecord MakeTestContextualMeshProvider(
		EMattekarRenditionContextualMeshKind Kind,
		uint32 Source,
		EMattekarRenditionPackRole Role,
		const TCHAR* PackId,
		const TCHAR* CandidateId,
		const TCHAR* Path);

	TArray<uint8> MakeTestPreWorldArtPreimage(const ANSICHAR* PointerHash);

	FMattekarRenditionProviderRecord MakeTestPreWorldArtProvider(
		const ANSICHAR* PointerHash,
		EMattekarRenditionChoiceV1 Rendition,
		EMattekarRenditionPackRole Role,
		const TCHAR* PackId,
		const TCHAR* CandidateId,
		const TCHAR* Path);

	FMattekarRenditionAuthorityPolicySummary MakeTestAuthority(
		TConstArrayView<FMattekarRenditionCatalogSummary> Catalogs,
		EMattekarRenditionAuthorityMode Mode);
}

#endif
