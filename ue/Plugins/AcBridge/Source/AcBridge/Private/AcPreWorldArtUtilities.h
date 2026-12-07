#pragma once

// File-local helpers extracted from AcPreWorldArt.cpp so the subsystem, its rendition participant
// (AcPreWorldArtParticipants.*), and the automation tests (AcPreWorldArtTests.cpp) share one
// definition across translation units. Everything lives in namespace AcPreWorldArtPrivate; the
// module uses unity builds, so callers qualify these explicitly instead of a file-scope
// using-directive. Constants are defined here (Texture2DClass once in the .cpp); the bodies live
// in AcPreWorldArtUtilities.cpp.

#include "AcPreWorldArt.h"          // FAcPreWorldArtAsset, FAcPreWorldArtOption, FAcPreWorldArtAppearance
#include "Containers/ArrayView.h"   // TConstArrayView
#include "UObject/SoftObjectPath.h" // FSoftObjectPath

class FJsonObject;

namespace AcPreWorldArtPrivate
{
	// The retail cooked pre-world texture object is exactly a Texture2D; every load plan validates
	// the resolved class against this path before adopting the object.
	extern const TCHAR* const Texture2DClass;

	// D5 member bound: an over-count option list (per heritages / professions) is a malformed
	// manifest. Enforced during ReadOptions; the byte/depth ceilings live with Load() in the .cpp.
	constexpr int32 MaxPreWorldOptions = 64;

	enum class EOptionJoin : uint8
	{
		HeritageKey,
		TemplateIndex,
	};

	FString PreWorldPointerHash(const FString& Pointer);
	FString PreWorldOptionPointer(
		const TCHAR* Collection, const FString& OptionKey, const TCHAR* AssetField);
	uint64 CountFailedCandidateIdentities(const TMap<FString, TSet<FString>>& Failures);
	FAcPreWorldArtAsset AssetPath(
		const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, const FString& Pointer);
	FString StringField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field);
	int32 IntField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, int32 Fallback);
	bool ReadOptions(
		const TSharedPtr<FJsonObject>& Root, const TCHAR* Field,
		EOptionJoin Join, TArray<FAcPreWorldArtOption>& Out);
	/**
	 * Read the manifest's v2 appearance block (#2156) into Out. False, with Out empty, when the block is absent
	 * or malformed (a bad key or colour, a reference to a set or palette the block does not carry, a list over
	 * its D5 bound); the caller then drops only the appearance data.
	 */
	bool ReadAppearance(const TSharedPtr<FJsonObject>& Root, FAcPreWorldArtAppearance& Out);
	bool IsBundleComplete(
		TConstArrayView<FSoftObjectPath> Paths,
		TConstArrayView<FString> ExpectedClasses,
		TConstArrayView<bool> Required);
}
